#!/usr/bin/env python3

import argparse
import csv
import os
import subprocess
import sys
from pathlib import Path


REPO_ROOT = Path(__file__).resolve().parents[3]
PCAP_TO_PACKET_SCRIPT = REPO_ROOT / "examples/hybrid-buffer/tools/pcap_to_packet_csv.py"
PACKET_TO_BACKBONE_SCRIPT = REPO_ROOT / "examples/hybrid-buffer/tools/packet_csv_to_single_node_backbone.py"
DEFAULT_TRACE_DIR = REPO_ROOT / "examples/hybrid-buffer/star-sim-backbone-tests/traces"
DEFAULT_INPUT_DIR = DEFAULT_TRACE_DIR
DEFAULT_PACKET_CSV_DIR = DEFAULT_TRACE_DIR
DEFAULT_OUTPUT_DIR = DEFAULT_TRACE_DIR
DEFAULT_PORT_COUNT = 32
DEFAULT_BIN_SIZE_US = 10
DEFAULT_DESTINATION_KEY = "prefix"
DEFAULT_ECMP_WIDTH = 8
DEFAULT_HASH_TIME_SLICE_US = 0
DEFAULT_WORKERS = 1
DESTINATION_KEY_CHOICES = ("prefix", "ip", "ip-port", "pure-ecmp", "prefix-ecmp")
LEGACY_PACKET_CSV_FIELDS = ["packet_size", "time", "sip", "dip", "sport", "dport"]
PACKET_CSV_FIELDS = [*LEGACY_PACKET_CSV_FIELDS, "protocol", "next_header"]


def default_packet_csv_path(pcap: Path, packet_csv_dir: Path) -> Path:
    return packet_csv_dir / f"{pcap.stem}.packet.csv"


def default_backbone_csv_path(
    pcap: Path,
    output_dir: Path,
    bin_size_us: int,
    port_count: int,
    destination_key: str = DEFAULT_DESTINATION_KEY,
    ecmp_width: int = DEFAULT_ECMP_WIDTH,
    hash_time_slice_us: int = DEFAULT_HASH_TIME_SLICE_US,
) -> Path:
    suffix = f"single-node-backbone-{bin_size_us}us"
    if port_count != DEFAULT_PORT_COUNT:
        suffix += f"-{port_count}port"
    suffix += f"-{destination_key}"
    if destination_key == "prefix-ecmp":
        suffix += f"-{ecmp_width}way"
    if hash_time_slice_us:
        suffix += f"-timeslice-{hash_time_slice_us}us"
    return output_dir / f"{pcap.stem}.{suffix}.csv"


def discover_pcaps(input_dir: Path, recursive: bool) -> list[Path]:
    pattern = "**/*.pcap" if recursive else "*.pcap"
    return sorted(path for path in input_dir.glob(pattern) if path.is_file())


def build_pcap_to_packet_command(pcap: Path, packet_csv: Path) -> list[str]:
    return [sys.executable, str(PCAP_TO_PACKET_SCRIPT), str(pcap), "--output", str(packet_csv)]


def temporary_packet_csv_path(packet_csv: Path) -> Path:
    return packet_csv.with_name(f"{packet_csv.stem}.unsorted{packet_csv.suffix}")


def sort_packet_csv(input_path: Path, output_path: Path, dry_run: bool) -> None:
    command = ["sort", "--stable", "-t,", "-k2,2n", str(input_path)]
    print("[sort] " + " ".join(command) + f" > {output_path}")
    if dry_run:
        return

    temporary_output = output_path.with_name(f"{output_path.name}.sorting")
    environment = {**os.environ, "LC_ALL": "C"}
    try:
        with temporary_output.open("w", encoding="ascii") as handle:
            subprocess.run(command, check=True, stdout=handle, env=environment)
        with temporary_output.open(newline="", encoding="ascii") as handle:
            header = next(csv.reader(handle), [])
        if header not in (LEGACY_PACKET_CSV_FIELDS, PACKET_CSV_FIELDS):
            raise RuntimeError(f"Timestamp sort did not preserve the packet CSV header: {input_path}")
        temporary_output.replace(output_path)
    finally:
        temporary_output.unlink(missing_ok=True)


def build_packet_to_backbone_command(
    packet_csv: Path,
    backbone_csv: Path,
    port_count: int,
    bin_size_us: int,
    zero_base_time: bool,
    destination_key: str = DEFAULT_DESTINATION_KEY,
    ecmp_width: int = DEFAULT_ECMP_WIDTH,
    hash_time_slice_us: int = DEFAULT_HASH_TIME_SLICE_US,
    workers: int = DEFAULT_WORKERS,
) -> list[str]:
    cmd = [
        sys.executable,
        str(PACKET_TO_BACKBONE_SCRIPT),
        str(packet_csv),
        "--output",
        str(backbone_csv),
        "--port-count",
        str(port_count),
        "--bin-size-us",
        str(bin_size_us),
        "--destination-key",
        destination_key,
        "--ecmp-width",
        str(ecmp_width),
        "--hash-time-slice-us",
        str(hash_time_slice_us),
        "--workers",
        str(workers),
    ]
    if zero_base_time:
        cmd.append("--zero-base-time")
    return cmd


def run_command(cmd: list[str], dry_run: bool) -> None:
    print("[run] " + " ".join(str(part) for part in cmd))
    if dry_run:
        return
    subprocess.run(cmd, check=True)


def parse_args() -> argparse.Namespace:
    parser = argparse.ArgumentParser(
        description=(
            "Convert pcap files into wide single-node backbone CSV files by running "
            "pcap_to_packet_csv.py and packet_csv_to_single_node_backbone.py."
        )
    )
    parser.add_argument(
        "pcaps",
        nargs="*",
        type=Path,
        help="Input pcap file(s). If omitted, scan --input-dir for .pcap files.",
    )
    parser.add_argument(
        "--input-dir",
        type=Path,
        default=DEFAULT_INPUT_DIR,
        help=f"Directory scanned for pcap files when no positional pcap is given. Default: {DEFAULT_INPUT_DIR}",
    )
    parser.add_argument(
        "--packet-csv-dir",
        type=Path,
        default=DEFAULT_PACKET_CSV_DIR,
        help=f"Directory for intermediate packet CSV files. Default: {DEFAULT_PACKET_CSV_DIR}",
    )
    parser.add_argument(
        "--output-dir",
        type=Path,
        default=DEFAULT_OUTPUT_DIR,
        help=f"Directory for output backbone CSV files. Default: {DEFAULT_OUTPUT_DIR}",
    )
    parser.add_argument(
        "--output",
        type=Path,
        default=None,
        help="Exact output backbone CSV path. Only valid when converting one pcap.",
    )
    parser.add_argument(
        "--port-count",
        type=int,
        default=DEFAULT_PORT_COUNT,
        help="Switch port count. Output has one absolute destination column per port.",
    )
    parser.add_argument(
        "--bin-size-us",
        type=int,
        default=DEFAULT_BIN_SIZE_US,
        help=f"Backbone CSV time bin size in microseconds. Default: {DEFAULT_BIN_SIZE_US}",
    )
    parser.add_argument(
        "--destination-key",
        choices=DESTINATION_KEY_CHOICES,
        default=DEFAULT_DESTINATION_KEY,
        help=(
            "Destination identity used for stable port hashing. Automatically generated "
            "backbone CSV names end in -prefix.csv, -ip.csv, -ip-port.csv, or "
            "-pure-ecmp.csv, or -prefix-ecmp-Nway.csv. "
            f"Default: {DEFAULT_DESTINATION_KEY}"
        ),
    )
    parser.add_argument(
        "--ecmp-width",
        type=int,
        default=DEFAULT_ECMP_WIDTH,
        help=(
            "Number of Top-K candidate ports used by prefix-ecmp. "
            f"Default: {DEFAULT_ECMP_WIDTH}"
        ),
    )
    parser.add_argument(
        "--hash-time-slice-us",
        type=int,
        default=DEFAULT_HASH_TIME_SLICE_US,
        help=(
            "Hash time-slice duration in microseconds; 0 disables time slicing. "
            f"Default: {DEFAULT_HASH_TIME_SLICE_US}"
        ),
    )
    parser.add_argument(
        "--workers",
        type=int,
        default=DEFAULT_WORKERS,
        help=f"Worker processes for packet CSV conversion. Default: {DEFAULT_WORKERS}",
    )
    parser.add_argument(
        "--no-zero-base-time",
        action="store_true",
        help="Do not shift output time_us so the first emitted bin starts at 0.",
    )
    parser.add_argument(
        "--recursive",
        action="store_true",
        help="Recursively scan --input-dir when positional pcaps are omitted.",
    )
    parser.add_argument("--dry-run", action="store_true", help="Print commands without running them.")
    return parser.parse_args()


def validate_args(args: argparse.Namespace) -> None:
    if args.port_count < 2:
        raise ValueError("--port-count must be at least 2")
    if args.bin_size_us <= 0:
        raise ValueError("--bin-size-us must be positive")
    if args.hash_time_slice_us < 0:
        raise ValueError("--hash-time-slice-us must be non-negative")
    if args.workers <= 0:
        raise ValueError("--workers must be positive")
    if args.destination_key == "prefix-ecmp":
        if args.ecmp_width <= 0:
            raise ValueError("--ecmp-width must be positive")
        if args.ecmp_width > args.port_count:
            raise ValueError("--ecmp-width must not exceed --port-count")
    if args.output is not None and len(args.pcaps) != 1:
        raise ValueError("--output can only be used with exactly one positional pcap")


def main() -> int:
    args = parse_args()
    validate_args(args)

    pcaps = [path.resolve() for path in args.pcaps]
    if not pcaps:
        if not args.input_dir.is_dir():
            raise ValueError(f"input directory does not exist: {args.input_dir}")
        pcaps = [path.resolve() for path in discover_pcaps(args.input_dir, args.recursive)]

    if not pcaps:
        raise ValueError(f"no pcap files found under {args.input_dir}")

    if not args.dry_run:
        for pcap in pcaps:
            if not pcap.is_file():
                raise ValueError(f"pcap file does not exist: {pcap}")

    if not args.dry_run:
        args.packet_csv_dir.mkdir(parents=True, exist_ok=True)
        args.output_dir.mkdir(parents=True, exist_ok=True)
        if args.output is not None:
            args.output.parent.mkdir(parents=True, exist_ok=True)

    zero_base_time = not args.no_zero_base_time
    for pcap in pcaps:
        packet_csv = default_packet_csv_path(pcap, args.packet_csv_dir)
        unsorted_packet_csv = temporary_packet_csv_path(packet_csv)
        backbone_csv = args.output or default_backbone_csv_path(
            pcap,
            args.output_dir,
            args.bin_size_us,
            args.port_count,
            args.destination_key,
            args.ecmp_width,
            args.hash_time_slice_us,
        )
        print(f"[convert] pcap={pcap}")
        print(f"          packet-csv={packet_csv}")
        print(f"          backbone-csv={backbone_csv}")
        run_command(build_pcap_to_packet_command(pcap, unsorted_packet_csv), args.dry_run)
        sort_packet_csv(unsorted_packet_csv, packet_csv, args.dry_run)
        if not args.dry_run:
            unsorted_packet_csv.unlink(missing_ok=True)
        run_command(
            build_packet_to_backbone_command(
                packet_csv,
                backbone_csv,
                args.port_count,
                args.bin_size_us,
                zero_base_time,
                args.destination_key,
                args.ecmp_width,
                args.hash_time_slice_us,
                args.workers,
            ),
            args.dry_run,
        )

    print(f"[done] converted {len(pcaps)} pcap file(s)")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
