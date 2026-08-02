#!/usr/bin/env python3

import argparse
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


def default_packet_csv_path(pcap: Path, packet_csv_dir: Path) -> Path:
    return packet_csv_dir / f"{pcap.stem}.packet.csv"


def default_backbone_csv_path(pcap: Path, output_dir: Path, bin_size_us: int, port_count: int) -> Path:
    suffix = f"single-node-backbone-{bin_size_us}us"
    if port_count != DEFAULT_PORT_COUNT:
        suffix += f"-{port_count}port"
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
        with temporary_output.open(encoding="ascii") as handle:
            header = handle.readline().rstrip("\n")
        if header != "packet_size,time,sip,dip,sport,dport":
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
    ]
    if zero_base_time:
        cmd.append("--zero-base-time")
    cmd.append("--assume-time-sorted")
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
        help="Switch port count. Output has port-count - 1 relative destination columns.",
    )
    parser.add_argument(
        "--bin-size-us",
        type=int,
        default=DEFAULT_BIN_SIZE_US,
        help=f"Backbone CSV time bin size in microseconds. Default: {DEFAULT_BIN_SIZE_US}",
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
            ),
            args.dry_run,
        )

    print(f"[done] converted {len(pcaps)} pcap file(s)")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
