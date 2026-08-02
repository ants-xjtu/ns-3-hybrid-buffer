#!/usr/bin/env python3
"""Plot switch-level incast timeline for backbone relative-port traces.

The trace files define per-source bytes to relative destination ports every time
bin. This tool aggregates them by destination port and time to show how incast
changes across the whole switch:

  * max fan-in to any destination in the bin
  * number of destinations with fan-in >= 2 or >= 4
  * share of bytes delivered to destinations with fan-in >= 2 or >= 4
  * byte-weighted fan-in
  * optional global VOQ occupancy from voq-stats
"""

from __future__ import annotations

import argparse
import csv
import math
import re
from collections import defaultdict
from pathlib import Path

import matplotlib

matplotlib.use("Agg")
import matplotlib.pyplot as plt


REPO_ROOT = Path(__file__).resolve().parents[3]
DEFAULT_TRACE_ROOT = REPO_ROOT / "examples" / "hybrid-buffer" / "star-sim-backbone-tests" / "traces"
DEFAULT_TEST_NAME = "star-sim-backbone-trace"


def parse_args() -> argparse.Namespace:
    parser = argparse.ArgumentParser(description="Plot switch-level incast timeline for a backbone trace run.")
    parser.add_argument("--run-dir", type=Path, default=None, help="Run directory, e.g. .../dt-sram/90g-1ms")
    parser.add_argument("--trace-dir", type=Path, default=None, help="Trace directory. Inferred from --run-dir when omitted.")
    parser.add_argument("--output-dir", type=Path, default=None, help="Output directory. Default: RUN_DIR/plots/switch-incast")
    parser.add_argument("--test-name", default=DEFAULT_TEST_NAME, help=f"Simulation test name. Default: {DEFAULT_TEST_NAME}")
    parser.add_argument("--port-count", type=int, default=32, help="Number of star ports. Default: 32")
    parser.add_argument("--bin-us", type=int, default=10, help="Aggregation bin in microseconds. Default: 10")
    parser.add_argument("--end-us", type=int, default=None, help="Limit analysis to bins before this time in microseconds")
    parser.add_argument("--summary-window-us", type=int, default=100, help="Window for phase summary printing. Default: 100")
    parser.add_argument("--no-plot", action="store_true", help="Write CSV only")
    return parser.parse_args()


def infer_trace_dir(run_dir: Path) -> Path:
    direct = DEFAULT_TRACE_ROOT / run_dir.name
    if direct.is_dir():
        return direct

    match = re.search(r"([0-9]+(?:\.[0-9]+)?)g-([0-9]+)ms", run_dir.name, re.IGNORECASE)
    if not match:
        raise ValueError(f"Unable to infer trace directory from run directory name: {run_dir}")
    target_gbps = float(match.group(1))
    ms = int(match.group(2))
    pattern = re.compile(
        rf"^([0-9]+(?:\.[0-9]+)?)G-([0-9]+(?:\.[0-9]+)?)%-"
        rf"(?:(?:[0-9]+(?:\.[0-9]+)?)(?:us|ms)-)?{ms}ms$",
        re.IGNORECASE,
    )
    candidates = []
    for path in DEFAULT_TRACE_ROOT.iterdir() if DEFAULT_TRACE_ROOT.is_dir() else []:
        dir_match = pattern.match(path.name)
        if not dir_match or not path.is_dir():
            continue
        link_gbps = float(dir_match.group(1))
        load_percent = float(dir_match.group(2))
        if abs(link_gbps * load_percent / 100.0 - target_gbps) <= 1e-6:
            candidates.append(path)
    if candidates:
        return sorted(candidates)[0]
    return DEFAULT_TRACE_ROOT / f"random-segment-traces-{match.group(1)}g-{match.group(2)}ms"


def gbps(bytes_per_bin: float, bin_us: int) -> float:
    return bytes_per_bin * 8.0 / (bin_us * 1e-6) / 1e9


def resolve_source_files(trace_dir: Path, port_count: int) -> list[Path]:
    files = sorted(trace_dir.glob("*.csv"))
    if not files:
        raise ValueError(f"Trace directory contains no CSV files: {trace_dir}")

    explicit: dict[int, Path] = {}
    for file in files:
        match = re.search(r"(?:trace|port|src)-?([0-9]+)", file.stem, re.IGNORECASE)
        if match:
            src = int(match.group(1))
            if src < port_count:
                explicit[src] = file
    if len(explicit) == port_count:
        return [explicit[src] for src in range(port_count)]
    if len(files) != port_count:
        raise ValueError(f"Expected {port_count} trace files in {trace_dir}, found {len(files)}")
    return files


def load_trace_incast(trace_dir: Path, port_count: int, bin_us: int):
    per_bin_dst = defaultdict(lambda: defaultdict(lambda: {"bytes": 0, "srcs": set()}))
    source_files = resolve_source_files(trace_dir, port_count)
    for src, path in enumerate(source_files):
        with path.open(newline="", encoding="ascii") as handle:
            reader = csv.DictReader(handle)
            expected = ["time_us"] + [f"port{i}_bytes" for i in range(port_count - 1)]
            missing = [name for name in expected if name not in (reader.fieldnames or [])]
            if missing:
                raise ValueError(f"{path} missing expected columns: {missing}")
            for row in reader:
                time_us = int(row["time_us"])
                bin_start = (time_us // bin_us) * bin_us
                for offset in range(port_count - 1):
                    bytes_value = int(row[f"port{offset}_bytes"])
                    if bytes_value == 0:
                        continue
                    dst = (src + offset + 1) % port_count
                    per_bin_dst[bin_start][dst]["bytes"] += bytes_value
                    per_bin_dst[bin_start][dst]["srcs"].add(src)
    return per_bin_dst


def load_global_voq_occupancy(run_dir: Path | None, test_name: str, bin_us: int) -> dict[int, int]:
    if run_dir is None:
        return {}
    stats_path = run_dir / "stats" / f"voq-stats-{test_name}.csv"
    if not stats_path.exists():
        return {}

    samples_by_bin = defaultdict(dict)
    with stats_path.open(newline="", encoding="ascii") as handle:
        reader = csv.DictReader(handle)
        for row in reader:
            time_us = int(math.floor(float(row["time"]) * 1_000_000.0 + 1e-9))
            bin_start = (time_us // bin_us) * bin_us
            key = (int(row["port"]), int(row["priority"]))
            sample = (time_us, int(row["total_buffered_bytes"]))
            if key not in samples_by_bin[bin_start] or time_us >= samples_by_bin[bin_start][key][0]:
                samples_by_bin[bin_start][key] = sample

    keys = {key for samples in samples_by_bin.values() for key in samples}
    if not keys:
        return {}
    last = {key: 0 for key in keys}
    occupancy = {}
    for bin_start in range(0, max(samples_by_bin) + bin_us, bin_us):
        for key, (_, bytes_value) in samples_by_bin.get(bin_start, {}).items():
            last[key] = bytes_value
        occupancy[bin_start] = sum(last.values())
    return occupancy


def build_rows(per_bin_dst, occupancy: dict[int, int], bin_us: int, end_us: int | None) -> list[dict]:
    max_bin = max(list(per_bin_dst.keys()) + list(occupancy.keys()) + [0])
    if end_us is not None:
        max_bin = min(max_bin, end_us - bin_us)
    rows = []
    for bin_start in range(0, max_bin + bin_us, bin_us):
        dsts = per_bin_dst.get(bin_start, {})
        total_bytes = sum(item["bytes"] for item in dsts.values())
        incast_bytes_ge2 = sum(item["bytes"] for item in dsts.values() if len(item["srcs"]) >= 2)
        incast_bytes_ge4 = sum(item["bytes"] for item in dsts.values() if len(item["srcs"]) >= 4)
        top = sorted(
            ((len(item["srcs"]), item["bytes"], dst) for dst, item in dsts.items()),
            reverse=True,
        )[:3]
        top_dst = ";".join(f"dst{dst}:fan{fanin}:{bytes_value}" for fanin, bytes_value, dst in top)
        weighted_fanin = (
            sum(item["bytes"] * len(item["srcs"]) for item in dsts.values()) / total_bytes
            if total_bytes
            else 0.0
        )
        rows.append(
            {
                "time_us": bin_start,
                "offered_bytes": total_bytes,
                "offered_gbps": gbps(total_bytes, bin_us),
                "max_fanin": max((len(item["srcs"]) for item in dsts.values()), default=0),
                "weighted_fanin": weighted_fanin,
                "incast_ports_ge2": sum(1 for item in dsts.values() if len(item["srcs"]) >= 2),
                "incast_ports_ge4": sum(1 for item in dsts.values() if len(item["srcs"]) >= 4),
                "incast_bytes_ge2": incast_bytes_ge2,
                "incast_bytes_ge4": incast_bytes_ge4,
                "incast_share_ge2": incast_bytes_ge2 / total_bytes if total_bytes else 0.0,
                "incast_share_ge4": incast_bytes_ge4 / total_bytes if total_bytes else 0.0,
                "global_voq_occupancy_bytes": occupancy.get(bin_start, 0),
                "top_destinations": top_dst,
            }
        )
    return rows


def write_csv(output_dir: Path, rows: list[dict]) -> Path:
    path = output_dir / "switch-incast-timeline.csv"
    fieldnames = [
        "time_us",
        "offered_bytes",
        "offered_gbps",
        "max_fanin",
        "weighted_fanin",
        "incast_ports_ge2",
        "incast_ports_ge4",
        "incast_bytes_ge2",
        "incast_bytes_ge4",
        "incast_share_ge2",
        "incast_share_ge4",
        "global_voq_occupancy_bytes",
        "top_destinations",
    ]
    with path.open("w", newline="", encoding="ascii") as handle:
        writer = csv.DictWriter(handle, fieldnames=fieldnames)
        writer.writeheader()
        for row in rows:
            out = dict(row)
            for field in ["offered_gbps", "weighted_fanin", "incast_share_ge2", "incast_share_ge4"]:
                out[field] = f"{out[field]:.6g}"
            writer.writerow(out)
    return path


def plot_timeline(output_dir: Path, rows: list[dict]) -> Path:
    x_ms = [row["time_us"] / 1000.0 for row in rows]
    offered = [row["offered_gbps"] for row in rows]
    max_fanin = [row["max_fanin"] for row in rows]
    weighted_fanin = [row["weighted_fanin"] for row in rows]
    incast_share = [row["incast_share_ge2"] for row in rows]
    fan4_share = [row["incast_share_ge4"] for row in rows]
    occupancy_mb = [row["global_voq_occupancy_bytes"] / 1e6 for row in rows]

    fig, axes = plt.subplots(4, 1, figsize=(11, 8), sharex=True)
    axes[0].plot(x_ms, offered, color="#303030", linewidth=1.5)
    axes[0].set_ylabel("offered rate\n(Gbps)")
    axes[0].grid(True, alpha=0.25)

    axes[1].plot(x_ms, max_fanin, label="max fan-in\n(sources)", color="#c03030", linewidth=1.4)
    axes[1].plot(x_ms, weighted_fanin, label="byte-weighted fan-in\n(sources)", color="#3050b0", linewidth=1.2)
    axes[1].set_ylabel("fan-in\n(sources)")
    axes[1].legend(loc="upper right", fontsize=8)
    axes[1].grid(True, alpha=0.25)

    axes[2].plot(x_ms, incast_share, label="fanin >= 2 byte byte share\n(fraction)", color="#c07000", linewidth=1.4)
    axes[2].plot(x_ms, fan4_share, label="fanin >= 4 byte byte share\n(fraction)", color="#008060", linewidth=1.2)
    axes[2].set_ylim(0, 1.05)
    axes[2].set_ylabel("byte share\n(fraction)")
    axes[2].legend(loc="upper right", fontsize=8)
    axes[2].grid(True, alpha=0.25)

    if any(occupancy_mb):
        axes[3].plot(x_ms, occupancy_mb, color="#6060a0", linewidth=1.5)
    axes[3].set_ylabel("global VOQ\noccupancy (MB)")
    axes[3].set_xlabel("time (ms)")
    axes[3].grid(True, alpha=0.25)

    fig.suptitle("PCAP Trace - Switch-Level Incast Timeline")
    fig.tight_layout()
    path = output_dir / "switch-incast-timeline.png"
    fig.savefig(path, dpi=150)
    plt.close(fig)
    return path


def print_phase_summary(rows: list[dict], window_us: int) -> None:
    if not rows or window_us <= 0:
        return
    print("phase_us,avg_offered_gbps,avg_incast_share_ge2,avg_incast_share_ge4,avg_max_fanin,avg_weighted_fanin,avg_incast_ports_ge2,avg_incast_ports_ge4,occ_start_MB,occ_end_MB,occ_delta_MB")
    first = rows[0]["time_us"]
    last = rows[-1]["time_us"]
    for start in range(first, last + 1, window_us):
        segment = [row for row in rows if start <= row["time_us"] < start + window_us]
        if not segment:
            continue
        avg = lambda field: sum(row[field] for row in segment) / len(segment)
        occ_start = segment[0]["global_voq_occupancy_bytes"] / 1e6
        occ_end = segment[-1]["global_voq_occupancy_bytes"] / 1e6
        print(
            f"{start}-{segment[-1]['time_us']},"
            f"{avg('offered_gbps'):.1f},"
            f"{avg('incast_share_ge2'):.3f},"
            f"{avg('incast_share_ge4'):.3f},"
            f"{avg('max_fanin'):.2f},"
            f"{avg('weighted_fanin'):.2f},"
            f"{avg('incast_ports_ge2'):.2f},"
            f"{avg('incast_ports_ge4'):.2f},"
            f"{occ_start:.3f},{occ_end:.3f},{occ_end - occ_start:.3f}"
        )


def main() -> int:
    args = parse_args()
    if args.run_dir is None and args.trace_dir is None:
        raise ValueError("Specify --run-dir or --trace-dir")
    if args.run_dir is not None and not args.run_dir.is_dir():
        raise ValueError(f"Run directory does not exist: {args.run_dir}")
    trace_dir = args.trace_dir or infer_trace_dir(args.run_dir)
    if not trace_dir.is_dir():
        raise ValueError(f"Trace directory does not exist: {trace_dir}")
    output_dir = args.output_dir or ((args.run_dir / "plots" / "switch-incast") if args.run_dir else (trace_dir / "plots" / "switch-incast"))
    output_dir.mkdir(parents=True, exist_ok=True)

    per_bin_dst = load_trace_incast(trace_dir, args.port_count, args.bin_us)
    occupancy = load_global_voq_occupancy(args.run_dir, args.test_name, args.bin_us)
    rows = build_rows(per_bin_dst, occupancy, args.bin_us, args.end_us)
    csv_path = write_csv(output_dir, rows)
    print(f"Wrote timeline: {csv_path}")
    if not args.no_plot:
        plot_path = plot_timeline(output_dir, rows)
        print(f"Wrote plot: {plot_path}")
    print_phase_summary(rows, args.summary_window_us)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
