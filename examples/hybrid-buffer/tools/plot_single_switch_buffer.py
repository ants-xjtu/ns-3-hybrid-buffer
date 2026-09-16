#!/usr/bin/env python3
"""Plot buffer and VOQ time-series diagnostics for one single-switch run."""

from __future__ import annotations

import argparse
import csv
import math
import re
import sys
from collections import defaultdict
from dataclasses import dataclass
from pathlib import Path

import matplotlib

matplotlib.use("Agg")
import matplotlib.pyplot as plt


REPO_ROOT = Path(__file__).resolve().parents[3]
DEFAULT_TEST_NAME = "star-sim-backbone-trace"
STYLE_PATH = Path(__file__).resolve().parent / "paper.mplstyle"


@dataclass
class AnalyzeConfig:
    run_dir: Path
    output_dir: Path | None = None
    test_name: str = DEFAULT_TEST_NAME
    bin_us: int = 10
    trace_dir: Path | None = None
    port_count: int = 32
    default_traffic_class: int = 7
    enable_8qos: bool = False
    top_voq: int = 0
    summary_only: bool = False


class RunDiagnostics:
    def __init__(self, output_dir: Path | None = None) -> None:
        self.output_dir = output_dir
        self.warnings: list[str] = []

    def warning(self, message: str) -> None:
        self.warnings.append(message)
        print(f"WARNING: {message}", file=sys.stderr)

    def flush(self) -> None:
        if not self.output_dir or not self.warnings:
            return
        self.output_dir.mkdir(parents=True, exist_ok=True)
        with (self.output_dir / "warnings.log").open("w", encoding="ascii") as handle:
            for warning in self.warnings:
                handle.write(warning + "\n")


def parse_args() -> argparse.Namespace:
    parser = argparse.ArgumentParser(
        description="Plot single-switch buffer, throughput, drop, and VOQ time-series."
    )
    parser.add_argument("--run-dir", type=Path, required=True, help="One run directory, e.g. .../<bm>/<load>")
    parser.add_argument(
        "--output-dir",
        type=Path,
        default=None,
        help="Output directory. Default: RUN_DIR/plots/single-switch-buffer",
    )
    parser.add_argument("--test-name", default=DEFAULT_TEST_NAME, help=f"Default: {DEFAULT_TEST_NAME}")
    parser.add_argument("--bin-us", type=int, default=10, help="VOQ bandwidth bin in microseconds")
    parser.add_argument("--trace-dir", type=Path, default=None, help="Optional absolute-destination trace directory")
    parser.add_argument("--port-count", type=int, default=32, help="Port count for trace reconstruction")
    parser.add_argument("--default-traffic-class", type=int, default=7, help="Default traffic class")
    parser.add_argument("--enable-8qos", action="store_true", help="Map pcap-trace flows to TC=dport % 8")
    parser.add_argument("--top-voq", type=int, default=0, help="Plot top N VOQs by peak total bytes; 0 plots all")
    parser.add_argument("--summary-only", action="store_true", help="Write CSVs but skip PNG/PDF plots")
    return parser.parse_args()


def apply_plot_style() -> None:
    if STYLE_PATH.exists():
        plt.style.use(str(STYLE_PATH))
    matplotlib.rcParams["text.usetex"] = False
    matplotlib.rcParams["font.family"] = "DejaVu Sans"
    matplotlib.rcParams["font.size"] = 10
    matplotlib.rcParams["axes.titlesize"] = 13
    matplotlib.rcParams["axes.labelsize"] = 11
    matplotlib.rcParams["xtick.labelsize"] = 9
    matplotlib.rcParams["ytick.labelsize"] = 9
    matplotlib.rcParams["legend.fontsize"] = 9
    matplotlib.rcParams["lines.linewidth"] = 1.8
    matplotlib.rcParams["axes.linewidth"] = 1.1


def safe_float(value: str | None, default: float = 0.0) -> float:
    if value in (None, ""):
        return default
    return float(value)


def safe_int(value: str | None, default: int = 0) -> int:
    if value in (None, ""):
        return default
    return int(float(value))


def seconds_to_us(value: str | float) -> int:
    return int(math.floor(float(value) * 1_000_000.0 + 1e-9))


def seconds_to_us_float(value: str | float) -> float:
    """Convert seconds to microseconds without collapsing sub-microsecond intervals."""
    return round(float(value) * 1_000_000.0, 9)


def bytes_to_mb(value: float) -> float:
    return value / 1_000_000.0


def bit_s_to_gbps(value: float) -> float:
    return value / 1e9


def bytes_per_bin_to_gbps(value: float, bin_us: int) -> float:
    return value * 8.0 / (bin_us * 1e-6) / 1e9


def save_figure(fig, png_path: Path) -> None:
    png_path.parent.mkdir(parents=True, exist_ok=True)
    fig.tight_layout(rect=(0, 0, 1, 0.93))
    fig.savefig(png_path, dpi=160, bbox_inches="tight")
    fig.savefig(png_path.with_suffix(".pdf"), bbox_inches="tight")
    plt.close(fig)


def style_time_axis(ax, grid: bool = True) -> None:
    ax.tick_params(axis="both", labelsize=9, length=4, width=1)
    if grid:
        ax.grid(True, axis="both", which="major", alpha=0.28, linewidth=0.8)
        ax.grid(True, axis="both", which="minor", alpha=0.12, linewidth=0.5)
        ax.minorticks_on()


def color_y_axis(ax, color: str) -> None:
    ax.yaxis.label.set_color(color)
    ax.tick_params(axis="y", colors=color)
    ax.spines["left" if ax.yaxis.get_ticks_position() == "left" else "right"].set_color(color)


def place_legend(ax, other_ax=None, ncol: int = 3) -> None:
    lines, labels = ax.get_legend_handles_labels()
    if other_ax is not None:
        other_lines, other_labels = other_ax.get_legend_handles_labels()
        lines += other_lines
        labels += other_labels
    if not lines:
        return
    ax.legend(
        lines,
        labels,
        loc="upper center",
        bbox_to_anchor=(0.5, 1.22),
        ncol=ncol,
        frameon=False,
        columnspacing=1.2,
        handlelength=2.4,
        borderaxespad=0.0,
    )


def find_file(run_dir: Path, relative_dir: str | None, prefix: str, test_name: str) -> Path | None:
    base = run_dir / relative_dir if relative_dir else run_dir
    if not base.is_dir():
        return None
    expected = base / f"{prefix}-{test_name}.csv"
    if expected.exists():
        return expected
    matches = sorted(base.glob(f"{prefix}-*.csv"))
    return matches[0] if matches else None


def load_csv_rows(path: Path) -> list[dict[str, str]]:
    with path.open(newline="", encoding="ascii") as handle:
        return list(csv.DictReader(handle))


def load_tm_stats(run_dir: Path, test_name: str, diagnostics: RunDiagnostics) -> list[dict]:
    path = find_file(run_dir, None, "tm-stats", test_name)
    if path is None:
        diagnostics.warning(f"tm-stats not found under {run_dir}")
        return []
    rows = []
    for row in load_csv_rows(path):
        rows.append(
            {
                "time_us": seconds_to_us(row["time"]),
                "sram_bytes": safe_int(row.get("sram_buffered_bytes")),
                "dram_bytes": safe_int(row.get("dram_buffered_bytes")),
                "total_bytes": safe_int(row.get("total_buffered_bytes")),
                "drop_bytes": safe_int(row.get("total_dropped_bytes")),
                "drop_pkts": safe_int(row.get("total_dropped_pkts")),
                "sram_drop_bytes": safe_int(row.get("sram_dropped_bytes")),
                "sram_drop_pkts": safe_int(row.get("sram_dropped_pkts")),
                "dram_drop_bytes": safe_int(row.get("dram_dropped_bytes")),
                "dram_drop_pkts": safe_int(row.get("dram_dropped_pkts")),
                "aqm_drop_bytes": safe_int(row.get("aqm_dropped_bytes")),
                "aqm_drop_pkts": safe_int(row.get("aqm_dropped_pkts")),
            }
        )
    return rows


def load_usage_series(
    run_dir: Path,
    subdir: str,
    prefix: str,
    allocated_column: str,
    test_name: str,
    diagnostics: RunDiagnostics,
    required: bool = False,
) -> list[dict]:
    path = find_file(run_dir, subdir, prefix, test_name)
    if path is None:
        if required:
            diagnostics.warning(f"{prefix} usage file not found under {run_dir / subdir}")
        return []
    rows = []
    for row in load_csv_rows(path):
        if "time" not in row or allocated_column not in row:
            diagnostics.warning(f"{path} missing time or {allocated_column}; skipping")
            return []
        rows.append({"time_us": seconds_to_us(row["time"]), "bytes": safe_int(row[allocated_column])})
    return rows


def load_throughput_series(
    run_dir: Path,
    subdir: str,
    prefix: str,
    test_name: str,
    diagnostics: RunDiagnostics,
) -> list[dict]:
    path = find_file(run_dir, subdir, prefix, test_name)
    if path is None:
        return []
    intervals = []
    for row in load_csv_rows(path):
        missing = [field for field in ("start", "end", "read_rate", "write_rate", "total_rate") if field not in row]
        if missing:
            diagnostics.warning(f"{path} missing columns {missing}; skipping")
            return []
        start_us = seconds_to_us_float(row["start"])
        end_us = seconds_to_us_float(row["end"])
        if end_us <= start_us:
            diagnostics.warning(f"{path} has non-positive interval [{start_us}, {end_us}]; skipping")
            continue
        intervals.append(
            (
                start_us,
                end_us,
                {
                    "read_gbps": bit_s_to_gbps(safe_float(row["read_rate"])),
                    "write_gbps": bit_s_to_gbps(safe_float(row["write_rate"])),
                    "total_gbps": bit_s_to_gbps(safe_float(row["total_rate"])),
                },
            )
        )

    intervals.sort(key=lambda interval: (interval[0], interval[1]))
    rows = []
    zero_rates = {"read_gbps": 0.0, "write_gbps": 0.0, "total_gbps": 0.0}
    for index, (start_us, end_us, rates) in enumerate(intervals):
        rows.append({"time_us": start_us, **rates})
        next_start_us = intervals[index + 1][0] if index + 1 < len(intervals) else None
        if next_start_us is None or not math.isclose(next_start_us, end_us, abs_tol=1e-9):
            rows.append({"time_us": end_us, **zero_rates})
    return rows


def step_series(rows: list[dict], value_field: str) -> dict[int, float]:
    series: dict[int, float] = {}
    for row in rows:
        series[int(row["time_us"])] = float(row[value_field])
    return series


def align_step_series(series_by_name: dict[str, dict[int, float]]) -> list[dict]:
    times = sorted({time for series in series_by_name.values() for time in series})
    if not times:
        return []
    last = {name: 0.0 for name in series_by_name}
    aligned = []
    for time_us in times:
        row = {"time_us": time_us}
        for name, series in series_by_name.items():
            if time_us in series:
                last[name] = series[time_us]
            row[name] = last[name]
        aligned.append(row)
    return aligned


def summarize_values(values: list[float]) -> tuple[float | None, float | None]:
    if not values:
        return None, None
    return sum(values) / len(values), max(values)


def weighted_step_average(rows: list[dict], value_field: str) -> float | None:
    """Average a step series over elapsed time between its boundary samples."""
    if not rows:
        return None
    if len(rows) == 1:
        return float(rows[0][value_field])
    weighted_value = 0.0
    total_duration = 0.0
    for current, following in zip(rows, rows[1:]):
        duration = float(following["time_us"]) - float(current["time_us"])
        if duration <= 0:
            continue
        weighted_value += float(current[value_field]) * duration
        total_duration += duration
    if total_duration <= 0:
        return float(rows[0][value_field])
    return weighted_value / total_duration


def clean_run_outputs(output_dir: Path) -> None:
    stale_names = [
        "buffer-occupancy.csv",
        "buffer-occupancy.png",
        "buffer-occupancy.pdf",
        "memory-throughput.csv",
        "memory-throughput.png",
        "memory-throughput.pdf",
        "drop-buffer-timeline.csv",
        "drop-buffer-timeline.png",
        "drop-buffer-timeline.pdf",
        "tm-buffer-timeline.csv",
        "tm-buffer-timeline.png",
        "tm-buffer-timeline.pdf",
        "tm-buffer.csv",
        "tm-buffer.png",
        "tm-buffer.pdf",
        "tm-drop.csv",
        "tm-drop.png",
        "tm-drop.pdf",
        "sram-buffer.csv",
        "sram-buffer.png",
        "sram-buffer.pdf",
        "dram-buffer.csv",
        "dram-buffer.png",
        "dram-buffer.pdf",
        "wbuffer-buffer.csv",
        "wbuffer-buffer.png",
        "wbuffer-buffer.pdf",
    ]
    for name in stale_names:
        candidate = output_dir / name
        if candidate.exists():
            candidate.unlink()


def plot_tm_timeline(
    output_dir: Path,
    tm_rows: list[dict],
    summary: dict[str, object],
    summary_only: bool,
) -> None:
    if not tm_rows:
        return

    for name, field in (
        ("sram_buffered", "sram_bytes"),
        ("dram_buffered", "dram_bytes"),
        ("total_buffered", "total_bytes"),
    ):
        values = [row[field] for row in tm_rows]
        avg_value, peak_value = summarize_values(values)
        summary[f"avg_{name}_bytes"] = "" if avg_value is None else f"{avg_value:.6g}"
        summary[f"peak_{name}_bytes"] = "" if peak_value is None else f"{peak_value:.6g}"

    for name, field in (
        ("total_drop", "drop_bytes"),
        ("sram_drop", "sram_drop_bytes"),
        ("dram_drop", "dram_drop_bytes"),
        ("aqm_drop", "aqm_drop_bytes"),
    ):
        summary[f"final_{name}_bytes"] = max(row[field] for row in tm_rows)
    summary["final_drop_pkts"] = max(row["drop_pkts"] for row in tm_rows)

    buffer_path = output_dir / "tm-buffer.csv"
    with buffer_path.open("w", newline="", encoding="ascii") as handle:
        fieldnames = ["time_us", "sram_buffered_bytes", "dram_buffered_bytes", "total_buffered_bytes"]
        writer = csv.DictWriter(handle, fieldnames=fieldnames)
        writer.writeheader()
        for row in tm_rows:
            writer.writerow(
                {
                    "time_us": row["time_us"],
                    "sram_buffered_bytes": row["sram_bytes"],
                    "dram_buffered_bytes": row["dram_bytes"],
                    "total_buffered_bytes": row["total_bytes"],
                }
            )

    drop_path = output_dir / "tm-drop.csv"
    with drop_path.open("w", newline="", encoding="ascii") as handle:
        fieldnames = [
            "time_us",
            "total_dropped_bytes",
            "sram_dropped_bytes",
            "dram_dropped_bytes",
            "aqm_dropped_bytes",
            "total_dropped_pkts",
            "sram_dropped_pkts",
            "dram_dropped_pkts",
            "aqm_dropped_pkts",
        ]
        writer = csv.DictWriter(handle, fieldnames=fieldnames)
        writer.writeheader()
        for row in tm_rows:
            writer.writerow(
                {
                    "time_us": row["time_us"],
                    "total_dropped_bytes": row["drop_bytes"],
                    "sram_dropped_bytes": row["sram_drop_bytes"],
                    "dram_dropped_bytes": row["dram_drop_bytes"],
                    "aqm_dropped_bytes": row["aqm_drop_bytes"],
                    "total_dropped_pkts": row["drop_pkts"],
                    "sram_dropped_pkts": row["sram_drop_pkts"],
                    "dram_dropped_pkts": row["dram_drop_pkts"],
                    "aqm_dropped_pkts": row["aqm_drop_pkts"],
                }
            )

    if summary_only:
        return

    x_ms = [row["time_us"] / 1000.0 for row in tm_rows]
    fig, ax = plt.subplots(figsize=(12, 5.8))
    ax.plot(x_ms, [bytes_to_mb(row["sram_bytes"]) for row in tm_rows], label="SRAM", color="#a00000")
    ax.plot(x_ms, [bytes_to_mb(row["dram_bytes"]) for row in tm_rows], label="DRAM", color="#5060d0")
    ax.plot(x_ms, [bytes_to_mb(row["total_bytes"]) for row in tm_rows], label="total", color="#303030")
    ax.set_xlabel("time (ms)")
    ax.set_ylabel("TM buffer occupancy (MB)")
    style_time_axis(ax)
    color_y_axis(ax, "#303030")
    place_legend(ax, ncol=3)
    ax.set_title("Single switch - Traffic-manager buffer occupancy", pad=28)
    save_figure(fig, output_dir / "tm-buffer.png")

    fig, ax1 = plt.subplots(figsize=(12, 5.8))
    ax1.plot(x_ms, [bytes_to_mb(row["drop_bytes"]) for row in tm_rows], label="total bytes", color="#303030")
    ax1.plot(x_ms, [bytes_to_mb(row["sram_drop_bytes"]) for row in tm_rows], label="SRAM bytes", color="#a00000")
    ax1.plot(x_ms, [bytes_to_mb(row["dram_drop_bytes"]) for row in tm_rows], label="DRAM bytes", color="#5060d0")
    ax1.plot(x_ms, [bytes_to_mb(row["aqm_drop_bytes"]) for row in tm_rows], label="AQM bytes", color="#f25900")
    ax1.set_xlabel("time (ms)")
    ax1.set_ylabel("dropped bytes (MB)")
    style_time_axis(ax1)
    color_y_axis(ax1, "#303030")
    ax2 = ax1.twinx()
    ax2.plot(x_ms, [row["drop_pkts"] for row in tm_rows], label="total pkts", color="#500050", linestyle="--")
    ax2.set_ylabel("dropped packets (packets)")
    color_y_axis(ax2, "#500050")
    place_legend(ax1, ax2, ncol=3)
    ax1.set_title("Single switch - Traffic-manager drops by category", pad=28)
    save_figure(fig, output_dir / "tm-drop.png")


def plot_memory_device(
    output_dir: Path,
    name: str,
    display_name: str,
    usage_rows: list[dict],
    throughput_rows: list[dict],
    summary: dict[str, object],
    summary_only: bool,
) -> None:
    if not usage_rows and not throughput_rows:
        return

    if usage_rows:
        values = [row["bytes"] for row in usage_rows]
        avg_value, peak_value = summarize_values(values)
        summary[f"avg_{name}_allocated_bytes"] = "" if avg_value is None else f"{avg_value:.6g}"
        summary[f"peak_{name}_allocated_bytes"] = "" if peak_value is None else f"{peak_value:.6g}"
    if throughput_rows:
        for field in ("read_gbps", "write_gbps", "total_gbps"):
            values = [row[field] for row in throughput_rows]
            avg_value = weighted_step_average(throughput_rows, field)
            peak_value = max(values) if values else None
            summary[f"avg_{name}_{field}"] = "" if avg_value is None else f"{avg_value:.6g}"
            summary[f"peak_{name}_{field}"] = "" if peak_value is None else f"{peak_value:.6g}"

    usage_series = {row["time_us"]: float(row["bytes"]) for row in usage_rows}
    throughput_series = {
        row["time_us"]: {
            "read_gbps": row["read_gbps"],
            "write_gbps": row["write_gbps"],
            "total_gbps": row["total_gbps"],
        }
        for row in throughput_rows
    }
    times = sorted(set(usage_series) | set(throughput_series))
    last_usage = 0.0
    last_rates = {"read_gbps": 0.0, "write_gbps": 0.0, "total_gbps": 0.0}
    rows = []
    for time_us in times:
        if time_us in usage_series:
            last_usage = usage_series[time_us]
        if time_us in throughput_series:
            last_rates = dict(throughput_series[time_us])
        rows.append({"time_us": time_us, "allocated_bytes": last_usage, **last_rates})

    path = output_dir / f"{name}-buffer.csv"
    with path.open("w", newline="", encoding="ascii") as handle:
        fieldnames = ["time_us", "allocated_bytes", "read_gbps", "write_gbps", "total_gbps"]
        writer = csv.DictWriter(handle, fieldnames=fieldnames)
        writer.writeheader()
        writer.writerows(rows)

    if summary_only:
        return

    fig, ax_bw = plt.subplots(figsize=(12, 5.8))
    if throughput_rows:
        x_bw_ms = [row["time_us"] / 1000.0 for row in throughput_rows]
        ax_bw.plot(
            x_bw_ms,
            [row["read_gbps"] for row in throughput_rows],
            color="#5060d0",
            label="read",
            drawstyle="steps-post",
        )
        ax_bw.plot(
            x_bw_ms,
            [row["write_gbps"] for row in throughput_rows],
            color="#a00000",
            label="write",
            drawstyle="steps-post",
        )
        ax_bw.plot(
            x_bw_ms,
            [row["total_gbps"] for row in throughput_rows],
            color="#303030",
            label="total bandwidth",
            drawstyle="steps-post",
        )
    ax_bw.set_xlabel("time (ms)")
    ax_bw.set_ylabel("bandwidth (Gbps)")
    style_time_axis(ax_bw)
    color_y_axis(ax_bw, "#303030")

    ax_occ = ax_bw.twinx()
    if usage_rows:
        x_occ_ms = [row["time_us"] / 1000.0 for row in usage_rows]
        ax_occ.plot(x_occ_ms, [bytes_to_mb(row["bytes"]) for row in usage_rows], color="#00a000", label="allocated buffer", drawstyle="steps-post")
    ax_occ.set_ylabel("buffer occupancy (MB)")
    color_y_axis(ax_occ, "#00a000")

    place_legend(ax_bw, ax_occ, ncol=4)
    ax_bw.set_title(f"Single switch - {display_name} bandwidth and buffer occupancy", pad=28)
    save_figure(fig, output_dir / f"{name}-buffer.png")


def plot_memory_devices(
    output_dir: Path,
    sram_usage: list[dict],
    dram_usage: list[dict],
    wcache_usage: list[dict],
    throughput_by_name: dict[str, list[dict]],
    summary: dict[str, object],
    summary_only: bool,
) -> None:
    plot_memory_device(output_dir, "sram", "SRAM", sram_usage, throughput_by_name.get("sram", []), summary, summary_only)
    plot_memory_device(output_dir, "dram", "DRAM", dram_usage, throughput_by_name.get("dram", []), summary, summary_only)
    plot_memory_device(output_dir, "wbuffer", "WBUFFER", wcache_usage, throughput_by_name.get("wcache", []), summary, summary_only)


def resolve_source_files(trace_dir: Path, port_count: int) -> list[Path]:
    files = sorted(trace_dir.glob("*.csv"))
    if not files:
        raise ValueError(f"trace directory contains no CSV files: {trace_dir}")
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
        raise ValueError(f"expected {port_count} trace files in {trace_dir}, found {len(files)}")
    return files


def load_absolute_trace(trace_dir: Path, port_count: int, bin_us: int):
    source_files = resolve_source_files(trace_dir, port_count)
    flow_events: dict[tuple[int, int], list[tuple[int, int]]] = defaultdict(list)
    for src, path in enumerate(source_files):
        with path.open(newline="", encoding="ascii") as handle:
            reader = csv.DictReader(handle)
            expected = ["time_us"] + [f"port{i}_bytes" for i in range(port_count)]
            missing = [name for name in expected if name not in (reader.fieldnames or [])]
            if missing:
                raise ValueError(f"{path} missing expected columns: {missing}")
            for row in reader:
                time_us = safe_int(row["time_us"])
                bin_start = (time_us // bin_us) * bin_us
                for dst in range(port_count):
                    bytes_value = safe_int(row[f"port{dst}_bytes"])
                    if dst == src or bytes_value == 0:
                        continue
                    flow_events[(src, dst)].append((bin_start, bytes_value))
    return flow_events


def assign_flow_tcs(flow_events, port_count: int, default_tc: int, enable_8qos: bool):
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


def build_offered_enqueue(flow_events, flow_tc):
    enqueue: dict[tuple[int, int], dict[int, int]] = defaultdict(lambda: defaultdict(int))
    fanin: dict[tuple[int, int], dict[int, set[int]]] = defaultdict(lambda: defaultdict(set))
    for (src, dst), events in flow_events.items():
        tc = flow_tc[(src, dst)]
        key = (dst, tc)
        for bin_start, bytes_value in events:
            enqueue[key][bin_start] += bytes_value
            fanin[key][bin_start].add(src)
    return enqueue, fanin


def load_offered_series(config: AnalyzeConfig, diagnostics: RunDiagnostics):
    if config.trace_dir is None:
        return {}, {}
    if not config.trace_dir.is_dir():
        diagnostics.warning(f"trace directory not found, offered enqueue skipped: {config.trace_dir}")
        return {}, {}
    try:
        flow_events = load_absolute_trace(config.trace_dir, config.port_count, config.bin_us)
        flow_tc = assign_flow_tcs(
            flow_events,
            config.port_count,
            config.default_traffic_class,
            config.enable_8qos,
        )
        return build_offered_enqueue(flow_events, flow_tc)
    except Exception as exc:  # noqa: BLE001
        diagnostics.warning(f"failed to reconstruct offered enqueue from {config.trace_dir}: {exc}")
        return {}, {}


def load_voq_stats(run_dir: Path, test_name: str, diagnostics: RunDiagnostics):
    path = find_file(run_dir, "stats", "voq-stats", test_name)
    if path is None:
        diagnostics.warning(f"voq-stats not found under {run_dir / 'stats'}")
        return {}

    voqs: dict[tuple[int, int], dict] = {}
    for row in load_csv_rows(path):
        port = safe_int(row.get("port"))
        tc = safe_int(row.get("priority"))
        key = (port, tc)
        total_bytes = safe_int(row.get("total_buffered_bytes"))
        sample = {
            "time_us": seconds_to_us(row["time"]),
            "sram_bytes": safe_int(row.get("sram_buffered_bytes")),
            "dram_bytes": safe_int(row.get("dram_buffered_bytes")),
            "total_bytes": total_bytes,
            "total_pkts": safe_int(row.get("total_buffered_pkts")),
            "drop_bytes": safe_int(row.get("total_dropped_bytes")),
            "drop_pkts": safe_int(row.get("total_dropped_pkts")),
        }
        state = voqs.setdefault(
            key,
            {
                "voq_id": safe_int(row.get("vod_id"), port * 8 + tc),
                "samples": [],
                "peak_total_bytes": 0,
                "peak_sram_bytes": 0,
                "peak_dram_bytes": 0,
                "peak_time_us": 0,
                "final_drop_bytes": 0,
                "final_drop_pkts": 0,
            },
        )
        state["samples"].append(sample)
        if total_bytes > state["peak_total_bytes"]:
            state["peak_total_bytes"] = total_bytes
            state["peak_sram_bytes"] = sample["sram_bytes"]
            state["peak_dram_bytes"] = sample["dram_bytes"]
            state["peak_time_us"] = sample["time_us"]
        state["final_drop_bytes"] = max(state["final_drop_bytes"], sample["drop_bytes"])
        state["final_drop_pkts"] = max(state["final_drop_pkts"], sample["drop_pkts"])
    return voqs


def build_voq_timeseries(key, state, offered, fanin, bin_us: int) -> list[dict]:
    offered_series = offered.get(key, {})
    fanin_series = fanin.get(key, {})
    by_bin: dict[int, dict] = {}
    for bin_start, bytes_value in offered_series.items():
        by_bin.setdefault(
            bin_start,
            {
                "time_us": bin_start,
                "sram_bytes": 0,
                "dram_bytes": 0,
                "total_bytes": 0,
                "offered_enqueue_bytes": 0,
                "enqueue_est_bytes": 0,
                "dequeue_est_bytes": 0,
                "sram_delta_bytes": 0,
                "dram_delta_bytes": 0,
                "drop_delta_bytes": 0,
                "drop_delta_pkts": 0,
                "total_drop_bytes": 0,
                "total_drop_pkts": 0,
                "fanin": 0,
                "has_sample": False,
            },
        )
        by_bin[bin_start]["offered_enqueue_bytes"] = bytes_value
        by_bin[bin_start]["fanin"] = len(fanin_series.get(bin_start, set()))

    prev_total = prev_sram = prev_dram = prev_drop = prev_drop_pkts = 0
    for sample in sorted(state["samples"], key=lambda item: item["time_us"]):
        bin_start = (sample["time_us"] // bin_us) * bin_us
        row = by_bin.setdefault(
            bin_start,
            {
                "time_us": bin_start,
                "sram_bytes": 0,
                "dram_bytes": 0,
                "total_bytes": 0,
                "offered_enqueue_bytes": offered_series.get(bin_start, 0),
                "enqueue_est_bytes": 0,
                "dequeue_est_bytes": 0,
                "sram_delta_bytes": 0,
                "dram_delta_bytes": 0,
                "drop_delta_bytes": 0,
                "drop_delta_pkts": 0,
                "total_drop_bytes": 0,
                "total_drop_pkts": 0,
                "fanin": len(fanin_series.get(bin_start, set())),
                "has_sample": False,
            },
        )
        total_delta = sample["total_bytes"] - prev_total
        sram_delta = sample["sram_bytes"] - prev_sram
        dram_delta = sample["dram_bytes"] - prev_dram
        drop_delta = max(0, sample["drop_bytes"] - prev_drop)
        drop_pkts_delta = max(0, sample["drop_pkts"] - prev_drop_pkts)
        if total_delta > 0:
            row["enqueue_est_bytes"] += total_delta
        elif total_delta < 0:
            removed = -total_delta
            row["dequeue_est_bytes"] += max(0, removed - min(removed, drop_delta))
        row["sram_delta_bytes"] += sram_delta
        row["dram_delta_bytes"] += dram_delta
        row["drop_delta_bytes"] += drop_delta
        row["drop_delta_pkts"] += drop_pkts_delta
        row["total_drop_bytes"] = sample["drop_bytes"]
        row["total_drop_pkts"] = sample["drop_pkts"]
        row["has_sample"] = True
        row["sram_bytes"] = sample["sram_bytes"]
        row["dram_bytes"] = sample["dram_bytes"]
        row["total_bytes"] = sample["total_bytes"]
        prev_total = sample["total_bytes"]
        prev_sram = sample["sram_bytes"]
        prev_dram = sample["dram_bytes"]
        prev_drop = sample["drop_bytes"]
        prev_drop_pkts = sample["drop_pkts"]

    rows = []
    last_sram = last_dram = last_total = last_drop_bytes = last_drop_pkts = 0
    for bin_start in sorted(by_bin):
        row = by_bin[bin_start]
        if not row.get("has_sample", False):
            row["sram_bytes"] = last_sram
            row["dram_bytes"] = last_dram
            row["total_bytes"] = last_total
            row["total_drop_bytes"] = last_drop_bytes
            row["total_drop_pkts"] = last_drop_pkts
        else:
            last_sram = row["sram_bytes"]
            last_dram = row["dram_bytes"]
            last_total = row["total_bytes"]
            last_drop_bytes = row["total_drop_bytes"]
            last_drop_pkts = row["total_drop_pkts"]
        rows.append(row)
    return rows


def write_voq_csv(path: Path, rows: list[dict], bin_us: int) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    fieldnames = [
        "time_us",
        "sram_bytes",
        "dram_bytes",
        "total_bytes",
        "offered_enqueue_bytes",
        "enqueue_est_bytes",
        "dequeue_est_bytes",
        "sram_delta_bytes",
        "dram_delta_bytes",
        "offered_enqueue_gbps",
        "enqueue_est_gbps",
        "dequeue_est_gbps",
        "sram_delta_gbps",
        "dram_delta_gbps",
        "drop_delta_bytes",
        "drop_delta_pkts",
        "total_drop_bytes",
        "total_drop_pkts",
        "fanin",
    ]
    with path.open("w", newline="", encoding="ascii") as handle:
        writer = csv.DictWriter(handle, fieldnames=fieldnames)
        writer.writeheader()
        for row in rows:
            out = dict(row)
            out.pop("has_sample", None)
            out["offered_enqueue_gbps"] = f"{bytes_per_bin_to_gbps(row['offered_enqueue_bytes'], bin_us):.6g}"
            out["enqueue_est_gbps"] = f"{bytes_per_bin_to_gbps(row['enqueue_est_bytes'], bin_us):.6g}"
            out["dequeue_est_gbps"] = f"{bytes_per_bin_to_gbps(row['dequeue_est_bytes'], bin_us):.6g}"
            out["sram_delta_gbps"] = f"{bytes_per_bin_to_gbps(row['sram_delta_bytes'], bin_us):.6g}"
            out["dram_delta_gbps"] = f"{bytes_per_bin_to_gbps(row['dram_delta_bytes'], bin_us):.6g}"
            writer.writerow(out)


def plot_voq(path: Path, port: int, tc: int, voq_id: int, rows: list[dict], bin_us: int) -> None:
    x_ms = [row["time_us"] / 1000.0 for row in rows]
    fig, ax_bw = plt.subplots(figsize=(12, 5.8))
    ax_bw.plot(
        x_ms,
        [bytes_per_bin_to_gbps(row["offered_enqueue_bytes"], bin_us) for row in rows],
        label="offered enqueue",
        color="#a00000",
        linestyle=":",
    )
    ax_bw.plot(
        x_ms,
        [bytes_per_bin_to_gbps(row["enqueue_est_bytes"], bin_us) for row in rows],
        label="enqueue est.",
        color="#f25900",
    )
    ax_bw.plot(
        x_ms,
        [bytes_per_bin_to_gbps(row["dequeue_est_bytes"], bin_us) for row in rows],
        label="dequeue est.",
        color="#5060d0",
    )
    ax_bw.set_xlabel("time (ms)")
    ax_bw.set_ylabel("bandwidth (Gbps)")
    style_time_axis(ax_bw)
    color_y_axis(ax_bw, "#303030")

    ax_occ = ax_bw.twinx()
    ax_occ.plot(x_ms, [bytes_to_mb(row["sram_bytes"]) for row in rows], label="SRAM buffer", color="#00a000", drawstyle="steps-post")
    ax_occ.plot(x_ms, [bytes_to_mb(row["dram_bytes"]) for row in rows], label="DRAM buffer", color="#500050", drawstyle="steps-post")
    ax_occ.plot(x_ms, [bytes_to_mb(row["total_bytes"]) for row in rows], label="total buffer", color="#303030", linestyle="--", drawstyle="steps-post")
    ax_occ.set_ylabel("VOQ buffer occupancy (MB)")
    color_y_axis(ax_occ, "#00a000")

    place_legend(ax_bw, ax_occ, ncol=3)
    ax_bw.set_title(f"Single switch - VOQ port {port} tc {tc} id {voq_id}: bandwidth and buffer", pad=28)
    save_figure(fig, path)


def write_voq_drop_csv(path: Path, rows: list[dict]) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    fieldnames = ["time_us", "total_drop_bytes", "total_drop_pkts", "drop_delta_bytes", "drop_delta_pkts"]
    with path.open("w", newline="", encoding="ascii") as handle:
        writer = csv.DictWriter(handle, fieldnames=fieldnames)
        writer.writeheader()
        for row in rows:
            writer.writerow({field: row[field] for field in fieldnames})


def plot_voq_drop(path: Path, port: int, tc: int, voq_id: int, rows: list[dict]) -> None:
    x_ms = [row["time_us"] / 1000.0 for row in rows]
    fig, ax_bytes = plt.subplots(figsize=(12, 5.8))
    ax_bytes.plot(x_ms, [bytes_to_mb(row["total_drop_bytes"]) for row in rows], label="total drop bytes", color="#a00000")
    ax_bytes.set_xlabel("time (ms)")
    ax_bytes.set_ylabel("dropped bytes (MB)")
    style_time_axis(ax_bytes)
    color_y_axis(ax_bytes, "#a00000")

    ax_pkts = ax_bytes.twinx()
    ax_pkts.plot(x_ms, [row["total_drop_pkts"] for row in rows], label="total drop packets", color="#5060d0", linestyle="--")
    ax_pkts.set_ylabel("dropped packets (packets)")
    color_y_axis(ax_pkts, "#5060d0")

    place_legend(ax_bytes, ax_pkts, ncol=2)
    ax_bytes.set_title(f"Single switch - VOQ port {port} tc {tc} id {voq_id}: drops", pad=28)
    save_figure(fig, path)


def clean_voq_outputs(voq_dir: Path) -> None:
    if not voq_dir.exists():
        return
    for pattern in ("voq-port-*-tc-*.csv", "voq-port-*-tc-*.png", "voq-port-*-tc-*.pdf", "voq-port-*-tc-*-drop.csv", "voq-port-*-tc-*-drop.png", "voq-port-*-tc-*-drop.pdf"):
        for path in voq_dir.glob(pattern):
            path.unlink()
    for name in ("voq-summary.csv", "top-voq-summary.csv"):
        path = voq_dir / name
        if path.exists():
            path.unlink()


def process_voqs(
    output_dir: Path,
    voqs,
    offered,
    fanin,
    config: AnalyzeConfig,
    diagnostics: RunDiagnostics,
) -> None:
    voq_dir = output_dir / "voq"
    clean_voq_outputs(voq_dir)
    if not voqs:
        return

    summaries = []
    series_by_key = {}
    for key, state in voqs.items():
        rows = build_voq_timeseries(key, state, offered, fanin, config.bin_us)
        if not rows:
            continue
        port, tc = key
        total_enq = sum(row["enqueue_est_bytes"] for row in rows)
        total_deq = sum(row["dequeue_est_bytes"] for row in rows)
        peak_offered = max(bytes_per_bin_to_gbps(row["offered_enqueue_bytes"], config.bin_us) for row in rows)
        peak_enq = max(bytes_per_bin_to_gbps(row["enqueue_est_bytes"], config.bin_us) for row in rows)
        peak_deq = max(bytes_per_bin_to_gbps(row["dequeue_est_bytes"], config.bin_us) for row in rows)
        summary = {
            "port": port,
            "traffic_class": tc,
            "voq_id": state["voq_id"],
            "peak_total_bytes": state["peak_total_bytes"],
            "peak_sram_bytes": state["peak_sram_bytes"],
            "peak_dram_bytes": state["peak_dram_bytes"],
            "peak_time_us": state["peak_time_us"],
            "total_enqueue_est_bytes": int(round(total_enq)),
            "total_dequeue_est_bytes": int(round(total_deq)),
            "peak_offered_enqueue_gbps": f"{peak_offered:.6g}",
            "peak_enqueue_est_gbps": f"{peak_enq:.6g}",
            "peak_dequeue_est_gbps": f"{peak_deq:.6g}",
            "max_fanin": max(row["fanin"] for row in rows),
            "drop_bytes": state["final_drop_bytes"],
            "drop_pkts": state["final_drop_pkts"],
        }
        summaries.append(summary)
        series_by_key[key] = rows

    summaries.sort(key=lambda row: int(row["peak_total_bytes"]), reverse=True)
    voq_dir.mkdir(parents=True, exist_ok=True)
    with (voq_dir / "voq-summary.csv").open("w", newline="", encoding="ascii") as handle:
        fieldnames = [
            "port",
            "traffic_class",
            "voq_id",
            "peak_total_bytes",
            "peak_sram_bytes",
            "peak_dram_bytes",
            "peak_time_us",
            "total_enqueue_est_bytes",
            "total_dequeue_est_bytes",
            "peak_offered_enqueue_gbps",
            "peak_enqueue_est_gbps",
            "peak_dequeue_est_gbps",
            "max_fanin",
            "drop_bytes",
            "drop_pkts",
        ]
        writer = csv.DictWriter(handle, fieldnames=fieldnames)
        writer.writeheader()
        writer.writerows(summaries)

    selected = summaries if config.top_voq <= 0 else summaries[: config.top_voq]
    with (voq_dir / "top-voq-summary.csv").open("w", newline="", encoding="ascii") as handle:
        writer = csv.DictWriter(handle, fieldnames=list(summaries[0].keys()) if summaries else [])
        if summaries:
            writer.writeheader()
            writer.writerows(selected)

    for summary in selected:
        port = int(summary["port"])
        tc = int(summary["traffic_class"])
        key = (port, tc)
        rows = series_by_key[key]
        csv_path = voq_dir / f"voq-port-{port:02d}-tc-{tc}.csv"
        write_voq_csv(csv_path, rows, config.bin_us)
        write_voq_drop_csv(voq_dir / f"voq-port-{port:02d}-tc-{tc}-drop.csv", rows)
        if not config.summary_only:
            plot_voq(voq_dir / f"voq-port-{port:02d}-tc-{tc}.png", port, tc, int(summary["voq_id"]), rows, config.bin_us)
            plot_voq_drop(voq_dir / f"voq-port-{port:02d}-tc-{tc}-drop.png", port, tc, int(summary["voq_id"]), rows)

    if not summaries:
        diagnostics.warning(f"no active VOQ rows found in {config.run_dir}")


def write_run_summary(output_dir: Path, summary: dict[str, object]) -> None:
    output_dir.mkdir(parents=True, exist_ok=True)
    with (output_dir / "run-summary.csv").open("w", newline="", encoding="ascii") as handle:
        writer = csv.DictWriter(handle, fieldnames=list(summary.keys()))
        writer.writeheader()
        writer.writerow(summary)


def analyze_run(config: AnalyzeConfig) -> dict[str, object]:
    run_dir = config.run_dir
    if not run_dir.is_dir():
        raise FileNotFoundError(f"run directory does not exist: {run_dir}")

    output_dir = config.output_dir or run_dir / "plots" / "single-switch-buffer"
    output_dir.mkdir(parents=True, exist_ok=True)
    diagnostics = RunDiagnostics(output_dir)
    apply_plot_style()

    summary: dict[str, object] = {
        "run_dir": str(run_dir),
        "output_dir": str(output_dir),
    }

    tm_rows = load_tm_stats(run_dir, config.test_name, diagnostics)
    sram_usage = load_usage_series(
        run_dir,
        "sram",
        "sram-buffer-usage",
        "allocated_sram_bytes",
        config.test_name,
        diagnostics,
    )
    dram_usage = load_usage_series(
        run_dir,
        "dram",
        "dram-buffer-usage",
        "allocated_dram_bytes",
        config.test_name,
        diagnostics,
    )
    wcache_usage = load_usage_series(
        run_dir,
        "wbuffer",
        "wcache-usage",
        "allocated_wbuffer_bytes",
        config.test_name,
        diagnostics,
    )

    throughput_by_name = {
        "sram": load_throughput_series(run_dir, "sram", "sram-throughput", config.test_name, diagnostics),
        "dram": load_throughput_series(run_dir, "dram", "dram-throughput", config.test_name, diagnostics),
        "wcache": load_throughput_series(run_dir, "wbuffer", "wcache-throughput", config.test_name, diagnostics),
    }

    clean_run_outputs(output_dir)
    plot_tm_timeline(output_dir, tm_rows, summary, config.summary_only)
    plot_memory_devices(
        output_dir,
        sram_usage,
        dram_usage,
        wcache_usage,
        throughput_by_name,
        summary,
        config.summary_only,
    )

    offered, fanin = load_offered_series(config, diagnostics)
    voqs = load_voq_stats(run_dir, config.test_name, diagnostics)
    process_voqs(output_dir, voqs, offered, fanin, config, diagnostics)

    if not any((tm_rows, sram_usage, dram_usage, wcache_usage, voqs, *throughput_by_name.values())):
        diagnostics.warning("no recognized single-switch stats found")

    write_run_summary(output_dir, summary)
    diagnostics.flush()
    return {
        "run_dir": str(run_dir),
        "output_dir": str(output_dir),
        "warnings": len(diagnostics.warnings),
    }


def main() -> int:
    args = parse_args()
    output_dir = args.output_dir or args.run_dir / "plots" / "single-switch-buffer"
    config = AnalyzeConfig(
        run_dir=args.run_dir,
        output_dir=output_dir,
        test_name=args.test_name,
        bin_us=args.bin_us,
        trace_dir=args.trace_dir,
        port_count=args.port_count,
        default_traffic_class=args.default_traffic_class,
        enable_8qos=args.enable_8qos,
        top_voq=args.top_voq,
        summary_only=args.summary_only,
    )
    try:
        result = analyze_run(config)
    except FileNotFoundError as exc:
        print(f"ERROR: {exc}", file=sys.stderr)
        return 2
    except OSError as exc:
        print(f"ERROR: {exc}", file=sys.stderr)
        return 2
    print(f"Wrote single-switch plots: {result['output_dir']}")
    if result["warnings"]:
        print(f"Completed with {result['warnings']} warning(s)")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
