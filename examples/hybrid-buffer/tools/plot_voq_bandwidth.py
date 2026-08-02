#!/usr/bin/env python3
"""Plot per-VOQ enqueue/dequeue bandwidth from backbone trace runs.

The backbone VOQ trace records post-event occupancy counters. This tool estimates
actual VOQ enqueue/dequeue bytes from consecutive occupancy samples:

    positive occupancy delta -> enqueue estimate
    negative occupancy delta -> dequeue/drop-removal estimate

The relative-port CSV trace is still used to reconstruct offered load and fan-in,
so the plots can mark incast bins. In the default profile all UDP traffic maps to
one traffic class, normally TC7. For --enable-8qos the tool mirrors the helper's
per-destination listen-port assignment and maps UDP destination port modulo 8.
"""

from __future__ import annotations

import argparse
import csv
import math
import re
from collections import defaultdict
from pathlib import Path
from typing import Iterable

import matplotlib

matplotlib.use("Agg")
import matplotlib.pyplot as plt


REPO_ROOT = Path(__file__).resolve().parents[3]
DEFAULT_TRACE_ROOT = REPO_ROOT / "examples" / "hybrid-buffer" / "star-sim-backbone-tests" / "traces"
DEFAULT_TEST_NAME = "star-sim-backbone-trace"


def parse_args() -> argparse.Namespace:
    parser = argparse.ArgumentParser(
        description="Estimate and plot per-VOQ enqueue/dequeue bandwidth for a backbone trace run."
    )
    parser.add_argument("--run-dir", type=Path, required=True, help="Run directory, e.g. .../dt-sram/90g-1ms")
    parser.add_argument("--trace-dir", type=Path, default=None, help="CsvDir used by this run. Inferred from run-dir name when omitted.")
    parser.add_argument("--output-dir", type=Path, default=None, help="Output directory. Default: RUN_DIR/plots/voq-bandwidth")
    parser.add_argument("--test-name", default=DEFAULT_TEST_NAME, help=f"Simulation test name. Default: {DEFAULT_TEST_NAME}")
    parser.add_argument("--port-count", type=int, default=32, help="Number of star ports. Default: 32")
    parser.add_argument("--bin-us", type=int, default=10, help="Bandwidth aggregation bin in microseconds. Default: 10")
    parser.add_argument("--port-rate-gbps", type=float, default=None, help="Per-port line rate. Inferred from run-dir name when omitted.")
    parser.add_argument("--default-traffic-class", type=int, default=7, help="Traffic class when --enable-8qos is not set. Default: 7")
    parser.add_argument("--enable-8qos", action="store_true", help="Map reconstructed UDP destination ports to TC=dport % 8")
    parser.add_argument("--top-n", type=int, default=0, help="Plot only top N VOQs by peak occupancy. 0 means all active VOQs.")
    parser.add_argument("--summary-only", action="store_true", help="Write CSV summary but skip PNG plots")
    return parser.parse_args()


def infer_rate_gbps(run_dir: Path) -> float:
    match = re.search(r"([0-9]+(?:\.[0-9]+)?)g", run_dir.name, re.IGNORECASE)
    if not match:
        raise ValueError(f"Unable to infer rate from run directory name: {run_dir}")
    return float(match.group(1))


def infer_trace_dir(run_dir: Path, segment_ms: int | None = None) -> Path:
    direct = DEFAULT_TRACE_ROOT / run_dir.name
    if direct.is_dir() and (segment_ms is None or run_dir.name.endswith(f"-{segment_ms}ms")):
        return direct

    match = re.search(r"([0-9]+(?:\.[0-9]+)?)g-([0-9]+)ms", run_dir.name, re.IGNORECASE)
    if not match:
        raise ValueError(f"Unable to infer trace directory from run directory name: {run_dir}")
    target_gbps = float(match.group(1))
    rate = match.group(1)
    ms = segment_ms if segment_ms is not None else int(match.group(2))
    candidates = []
    pattern = re.compile(
        rf"^([0-9]+(?:\.[0-9]+)?)G-([0-9]+(?:\.[0-9]+)?)%-"
        rf"(?:(?:[0-9]+(?:\.[0-9]+)?)(?:us|ms)-)?{ms}ms$",
        re.IGNORECASE,
    )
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
    return DEFAULT_TRACE_ROOT / f"random-segment-traces-{rate}g-{ms}ms"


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


def load_relative_trace(trace_dir: Path, port_count: int, bin_us: int):
    """Return flow events and source fan-in sets keyed by (dst, tc later)."""
    source_files = resolve_source_files(trace_dir, port_count)
    flow_events: dict[tuple[int, int], list[tuple[int, int]]] = defaultdict(list)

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
                    flow_events[(src, dst)].append((bin_start, bytes_value))
    return flow_events


def assign_flow_tcs(flow_events: dict[tuple[int, int], list[tuple[int, int]]], port_count: int, default_tc: int, enable_8qos: bool):
    listen_ports = [10001] * port_count
    flow_tc: dict[tuple[int, int], int] = {}
    for src in range(port_count):
        for dst in range(port_count):
            if src == dst or not flow_events.get((src, dst)):
                continue
            listen_port = listen_ports[dst]
            listen_ports[dst] += 1
            flow_tc[(src, dst)] = listen_port % 8 if enable_8qos else default_tc
    return flow_tc


def build_enqueue_series(flow_events, flow_tc, bin_us: int):
    enqueue: dict[tuple[int, int], dict[int, int]] = defaultdict(lambda: defaultdict(int))
    fanin: dict[tuple[int, int], dict[int, set[int]]] = defaultdict(lambda: defaultdict(set))
    for (src, dst), events in flow_events.items():
        tc = flow_tc[(src, dst)]
        key = (dst, tc)
        for bin_start, bytes_value in events:
            enqueue[key][bin_start] += bytes_value
            fanin[key][bin_start].add(src)
    return enqueue, fanin


def load_voq_stats(run_dir: Path, test_name: str, bin_us: int):
    stats_path = run_dir / "stats" / f"voq-stats-{test_name}.csv"
    if not stats_path.exists():
        raise ValueError(f"VOQ stats file not found: {stats_path}")

    by_key: dict[tuple[int, int], dict] = {}
    with stats_path.open(newline="", encoding="ascii") as handle:
        reader = csv.DictReader(handle)
        for row in reader:
            port = int(row["port"])
            tc = int(row["priority"])
            key = (port, tc)
            time_us = int(math.floor(float(row["time"]) * 1_000_000.0 + 1e-9))
            bin_start = (time_us // bin_us) * bin_us
            state = by_key.setdefault(
                key,
                {
                    "vod_id": int(row.get("vod_id", port * 8 + tc)),
                    "bins": {},
                    "samples": [],
                    "peak_bytes": 0,
                    "peak_packets": 0,
                    "peak_time_us": 0,
                    "peak_sram_bytes": 0,
                    "peak_dram_bytes": 0,
                    "final_drop_bytes": 0,
                    "final_drop_packets": 0,
                },
            )
            total_bytes = int(row["total_buffered_bytes"])
            total_packets = int(row["total_buffered_pkts"])
            drop_bytes = int(row["total_dropped_bytes"])
            drop_packets = int(row["total_dropped_pkts"])
            sample = {
                "time_us": time_us,
                "total_bytes": total_bytes,
                "total_packets": total_packets,
                "sram_bytes": int(row["sram_buffered_bytes"]),
                "dram_bytes": int(row["dram_buffered_bytes"]),
                "drop_bytes": drop_bytes,
                "drop_packets": drop_packets,
            }
            state["samples"].append(sample)
            # Keep the last sample in each bin for occupancy plotting.
            if bin_start not in state["bins"] or sample["time_us"] >= state["bins"][bin_start]["time_us"]:
                state["bins"][bin_start] = sample
            if total_bytes > state["peak_bytes"]:
                state["peak_bytes"] = total_bytes
                state["peak_packets"] = total_packets
                state["peak_time_us"] = time_us
                state["peak_sram_bytes"] = sample["sram_bytes"]
                state["peak_dram_bytes"] = sample["dram_bytes"]
            state["final_drop_bytes"] = max(state["final_drop_bytes"], drop_bytes)
            state["final_drop_packets"] = max(state["final_drop_packets"], drop_packets)
    return by_key


def iter_time_bins(enqueue, voq_stats, bin_us: int) -> list[int]:
    max_bin = 0
    for series in enqueue.values():
        if series:
            max_bin = max(max_bin, max(series))
    for state in voq_stats.values():
        if state["bins"]:
            max_bin = max(max_bin, max(state["bins"]))
    return list(range(0, max_bin + bin_us, bin_us))


def build_voq_timeseries(key, time_bins, enqueue, fanin, voq_stats, bin_us: int):
    offered_series = enqueue.get(key, {})
    fanin_series = fanin.get(key, {})
    state = voq_stats.get(key, {"bins": {}, "samples": [], "vod_id": key[0] * 8 + key[1]})

    by_bin = {
        bin_start: {
            "time_us": bin_start,
            "offered_enqueue_bytes": offered_series.get(bin_start, 0),
            "enqueue_bytes_est": 0,
            "dequeue_bytes_est": 0,
            "occupancy_bytes": 0,
            "drop_delta_bytes": 0,
            "fanin": len(fanin_series.get(bin_start, set())),
        }
        for bin_start in time_bins
    }

    prev_occ = 0
    prev_drop = 0
    samples = sorted(state.get("samples", []), key=lambda item: item["time_us"])
    for sample in samples:
        bin_start = (sample["time_us"] // bin_us) * bin_us
        if bin_start not in by_bin:
            by_bin[bin_start] = {
                "time_us": bin_start,
                "offered_enqueue_bytes": offered_series.get(bin_start, 0),
                "enqueue_bytes_est": 0,
                "dequeue_bytes_est": 0,
                "occupancy_bytes": 0,
                "drop_delta_bytes": 0,
                "fanin": len(fanin_series.get(bin_start, set())),
            }
        occ = sample["total_bytes"]
        drop = sample["drop_bytes"]
        delta_occ = occ - prev_occ
        delta_drop = max(0, drop - prev_drop)
        if delta_occ > 0:
            by_bin[bin_start]["enqueue_bytes_est"] += delta_occ
        elif delta_occ < 0:
            removed = -delta_occ
            # If a drop removed bytes from this VOQ, do not count those bytes as dequeue.
            drop_removed = min(removed, delta_drop)
            by_bin[bin_start]["dequeue_bytes_est"] += max(0, removed - drop_removed)
        by_bin[bin_start]["drop_delta_bytes"] += delta_drop
        by_bin[bin_start]["occupancy_bytes"] = occ
        prev_occ = occ
        prev_drop = drop

    carry_occ = 0
    rows = []
    for bin_start in sorted(by_bin):
        row = by_bin[bin_start]
        if row["occupancy_bytes"] == 0 and bin_start not in state.get("bins", {}):
            row["occupancy_bytes"] = carry_occ
        else:
            carry_occ = row["occupancy_bytes"]
        rows.append(row)
    return rows


def write_summary(output_dir: Path, summaries: list[dict]) -> Path:
    path = output_dir / "voq-bandwidth-summary.csv"
    fieldnames = [
        "port",
        "traffic_class",
        "voq_id",
        "total_offered_enqueue_bytes",
        "total_enqueue_bytes_est",
        "total_dequeue_bytes_est",
        "peak_offered_enqueue_gbps",
        "peak_enqueue_gbps_est",
        "peak_dequeue_gbps_est",
        "avg_offered_enqueue_gbps",
        "avg_enqueue_gbps_est",
        "avg_dequeue_gbps_est",
        "peak_occupancy_bytes",
        "peak_occupancy_time_us",
        "max_fanin",
        "incast_bins_fanin_ge_2",
        "incast_bytes_fanin_ge_2",
        "incast_share",
        "drop_bytes",
        "drop_packets",
    ]
    with path.open("w", newline="", encoding="ascii") as handle:
        writer = csv.DictWriter(handle, fieldnames=fieldnames)
        writer.writeheader()
        for row in summaries:
            writer.writerow(row)
    return path


def write_timeseries(output_dir: Path, port: int, tc: int, rows: list[dict], bin_us: int) -> Path:
    path = output_dir / f"voq-port-{port:02d}-tc-{tc}-bandwidth.csv"
    fieldnames = [
        "time_us",
        "offered_enqueue_bytes",
        "enqueue_bytes_est",
        "dequeue_bytes_est",
        "offered_enqueue_gbps",
        "enqueue_gbps_est",
        "dequeue_gbps_est",
        "occupancy_bytes",
        "drop_delta_bytes",
        "fanin",
    ]
    with path.open("w", newline="", encoding="ascii") as handle:
        writer = csv.DictWriter(handle, fieldnames=fieldnames)
        writer.writeheader()
        for row in rows:
            out = dict(row)
            out["offered_enqueue_gbps"] = f"{gbps(row['offered_enqueue_bytes'], bin_us):.6g}"
            out["enqueue_gbps_est"] = f"{gbps(row['enqueue_bytes_est'], bin_us):.6g}"
            out["dequeue_gbps_est"] = f"{gbps(row['dequeue_bytes_est'], bin_us):.6g}"
            writer.writerow(out)
    return path


def plot_voq(output_dir: Path, port: int, tc: int, voq_id: int, rows: list[dict], bin_us: int, line_rate_gbps: float | None) -> Path:
    x_ms = [row["time_us"] / 1000.0 for row in rows]
    offered = [gbps(row["offered_enqueue_bytes"], bin_us) for row in rows]
    enq = [gbps(row["enqueue_bytes_est"], bin_us) for row in rows]
    deq = [gbps(row["dequeue_bytes_est"], bin_us) for row in rows]
    occ_mb = [row["occupancy_bytes"] / 1e6 for row in rows]
    fanin = [row["fanin"] for row in rows]

    fig, ax1 = plt.subplots(figsize=(10, 4.8))
    ax1.plot(x_ms, offered, label="offered enqueue", color="#a00000", linewidth=1.1, linestyle=":")
    ax1.plot(x_ms, enq, label="VOQ enqueue est.", color="#d03030", linewidth=1.8)
    ax1.plot(x_ms, deq, label="VOQ dequeue est.", color="#2060c0", linewidth=1.5)
    if line_rate_gbps is not None:
        ax1.axhline(line_rate_gbps, color="#606060", linestyle="--", linewidth=1.0, label="line rate")
    ax1.set_xlabel("time (ms)")
    ax1.set_ylabel("bandwidth (Gbps)")
    ax1.grid(True, alpha=0.25)

    ax2 = ax1.twinx()
    ax2.plot(x_ms, occ_mb, label="occupancy", color="#008040", linewidth=1.5)
    ax2.set_ylabel("occupancy (MB)")

    # Mark high fan-in bins without adding too much visual noise.
    high_x = [x for x, f in zip(x_ms, fanin) if f >= 4]
    high_y = [max(enq) * 1.02 if enq else 0 for _ in high_x]
    if high_x:
        ax1.scatter(high_x, high_y, s=12, color="#f0a000", marker="v", label="fanin >= 4")

    lines1, labels1 = ax1.get_legend_handles_labels()
    lines2, labels2 = ax2.get_legend_handles_labels()
    ax1.legend(lines1 + lines2, labels1 + labels2, loc="upper right", fontsize=8)
    ax1.set_title(f"PCAP Trace - VOQ port {port} tc {tc} id {voq_id}")
    fig.tight_layout()

    path = output_dir / f"voq-port-{port:02d}-tc-{tc}-bandwidth.png"
    fig.savefig(path, dpi=150)
    plt.close(fig)
    return path


def main() -> int:
    args = parse_args()
    run_dir = args.run_dir
    if not run_dir.is_dir():
        raise ValueError(f"Run directory does not exist: {run_dir}")
    trace_dir = args.trace_dir or infer_trace_dir(run_dir)
    if not trace_dir.is_dir():
        raise ValueError(f"Trace directory does not exist: {trace_dir}")
    output_dir = args.output_dir or run_dir / "plots" / "voq-bandwidth"
    output_dir.mkdir(parents=True, exist_ok=True)
    line_rate_gbps = args.port_rate_gbps if args.port_rate_gbps is not None else infer_rate_gbps(run_dir)

    flow_events = load_relative_trace(trace_dir, args.port_count, args.bin_us)
    flow_tc = assign_flow_tcs(flow_events, args.port_count, args.default_traffic_class, args.enable_8qos)
    enqueue, fanin = build_enqueue_series(flow_events, flow_tc, args.bin_us)
    voq_stats = load_voq_stats(run_dir, args.test_name, args.bin_us)
    time_bins = iter_time_bins(enqueue, voq_stats, args.bin_us)

    keys = sorted(set(enqueue) | set(voq_stats))
    summaries = []
    series_by_key = {}
    for key in keys:
        rows = build_voq_timeseries(key, time_bins, enqueue, fanin, voq_stats, args.bin_us)
        if not any(row["offered_enqueue_bytes"] or row["enqueue_bytes_est"] or row["dequeue_bytes_est"] or row["occupancy_bytes"] for row in rows):
            continue
        port, tc = key
        state = voq_stats.get(key, {})
        voq_id = state.get("vod_id", port * 8 + tc)
        total_offered = sum(row["offered_enqueue_bytes"] for row in rows)
        total_enq = sum(row["enqueue_bytes_est"] for row in rows)
        total_deq = sum(row["dequeue_bytes_est"] for row in rows)
        incast_bytes = sum(row["offered_enqueue_bytes"] for row in rows if row["fanin"] >= 2)
        summary = {
            "port": port,
            "traffic_class": tc,
            "voq_id": voq_id,
            "total_offered_enqueue_bytes": total_offered,
            "total_enqueue_bytes_est": int(round(total_enq)),
            "total_dequeue_bytes_est": int(round(total_deq)),
            "peak_offered_enqueue_gbps": f"{max(gbps(row['offered_enqueue_bytes'], args.bin_us) for row in rows):.6g}",
            "peak_enqueue_gbps_est": f"{max(gbps(row['enqueue_bytes_est'], args.bin_us) for row in rows):.6g}",
            "peak_dequeue_gbps_est": f"{max(gbps(row['dequeue_bytes_est'], args.bin_us) for row in rows):.6g}",
            "avg_offered_enqueue_gbps": f"{gbps(total_offered / len(rows), args.bin_us):.6g}",
            "avg_enqueue_gbps_est": f"{gbps(total_enq / len(rows), args.bin_us):.6g}",
            "avg_dequeue_gbps_est": f"{gbps(total_deq / len(rows), args.bin_us):.6g}",
            "peak_occupancy_bytes": state.get("peak_bytes", max(row["occupancy_bytes"] for row in rows)),
            "peak_occupancy_time_us": state.get("peak_time_us", 0),
            "max_fanin": max(row["fanin"] for row in rows),
            "incast_bins_fanin_ge_2": sum(1 for row in rows if row["fanin"] >= 2),
            "incast_bytes_fanin_ge_2": incast_bytes,
            "incast_share": f"{incast_bytes / total_offered:.6g}" if total_offered else "0",
            "drop_bytes": state.get("final_drop_bytes", 0),
            "drop_packets": state.get("final_drop_packets", 0),
        }
        summaries.append(summary)
        series_by_key[key] = (voq_id, rows)

    summaries.sort(key=lambda row: int(row["peak_occupancy_bytes"]), reverse=True)
    summary_path = write_summary(output_dir, summaries)

    selected = summaries if args.top_n <= 0 else summaries[: args.top_n]
    for summary in selected:
        port = int(summary["port"])
        tc = int(summary["traffic_class"])
        voq_id, rows = series_by_key[(port, tc)]
        write_timeseries(output_dir, port, tc, rows, args.bin_us)
        if not args.summary_only:
            plot_voq(output_dir, port, tc, voq_id, rows, args.bin_us, line_rate_gbps)

    print(f"Wrote summary: {summary_path}")
    if args.summary_only:
        print(f"Wrote {len(selected)} per-VOQ CSV file(s) to {output_dir}")
    else:
        print(f"Wrote {len(selected)} per-VOQ CSV/PNG plot(s) to {output_dir}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
