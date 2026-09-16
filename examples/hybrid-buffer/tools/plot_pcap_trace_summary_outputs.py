#!/usr/bin/env python3
"""Render PCAP trace summary outputs from pre-collected per-load data.

The simulation pipeline can collect the expensive per-load summaries once and
leave this entry point with only plotting work.  The parent process discovers
inputs and emits stage messages; every matplotlib operation runs in a worker
process so pyplot state is never shared between plot jobs.

The input directory is the output of ``process_pcap_trace_summary_data.py``::

    data-dir/<load>/bm-summary.csv
    data-dir/<load>/flow-size-cdf.csv
    data-dir/<load>/traffic-demand-matrix.csv
    data-dir/<load>/hotspot-share-distribution.csv
    data-dir/<load>/congested-voq-timeseries.csv
    data-dir/<load>/buffer-usage-timeseries.csv

Only these aggregate per-load CSVs are read.  The tool never writes CSV files.
"""

from __future__ import annotations

import argparse
import csv
import json
import logging
import re
import sys
import time
from concurrent.futures import ProcessPoolExecutor
from pathlib import Path
from typing import Any, Iterable, Mapping, Sequence


SCRIPT_DIR = Path(__file__).resolve().parent
if str(SCRIPT_DIR) not in sys.path:
    sys.path.insert(0, str(SCRIPT_DIR))

LOGGER = logging.getLogger("plot_pcap_trace_summary_outputs")

# Keep this list aligned with plot_pcap_trace_drop_summary.BMS without importing
# matplotlib into the coordinator process.
BMS = (
    "dt",
    "bbm",
    "occamy",
    "pushout",
    "themis",
    "dt-sram",
    "dt-spill",
    "dt-bandwidth-aware",
    "dt-proactive",
    "bbm-reactive",
    "bbm-pushout",
    "bbm-bandwidth-agnostic",
)
# Public PCAP plotting groups. A group is only a convenient default BM
# selection; an explicit ``--bm`` always wins. The Themis variant group also
# includes ordinary ``themis`` as its reference algorithm.
BASELINE_BMS = (
    "bbm",
    "dt",
    "occamy",
    "pushout",
    "themis",
    "themis-sbm-o4-i0p125",
)
ABLATION_BMS = (
    "dt",
    "dt-spill",
    "dt-bandwidth-aware",
    "dt-proactive",
    "bbm",
    "bbm-reactive",
    "bbm-pushout",
    "bbm-bandwidth-agnostic",
)
# Result-directory labels for the Themis portwise sweep. They are deliberately
# separate from the core BM list: each case is Themis-SBM with a concrete pair
# of swap-out/swap-in thresholds.  ``p`` is used in place of a decimal point so
# the labels remain safe as directory names and CLI values.
THEMIS_SWEEP_CASES = {
    "themis-sbm-o16-i1": (16.0, 1.0),
    "themis-sbm-o16-i0p5": (16.0, 0.5),
    "themis-sbm-o16-i0p25": (16.0, 0.25),
    "themis-sbm-o16-i0p125": (16.0, 0.125),
    "themis-sbm-o8-i1": (8.0, 1.0),
    "themis-sbm-o8-i0p5": (8.0, 0.5),
    "themis-sbm-o8-i0p25": (8.0, 0.25),
    "themis-sbm-o8-i0p125": (8.0, 0.125),
    "themis-sbm-o4-i1": (4.0, 1.0),
    "themis-sbm-o4-i0p5": (4.0, 0.5),
    "themis-sbm-o4-i0p25": (4.0, 0.25),
    "themis-sbm-o4-i0p125": (4.0, 0.125),
    "themis-sbm-o2-i1": (2.0, 1.0),
    "themis-sbm-o2-i0p5": (2.0, 0.5),
    "themis-sbm-o2-i0p25": (2.0, 0.25),
    "themis-sbm-o2-i0p125": (2.0, 0.125),
}
THEMIS_VARIANT_BMS = ("themis", *THEMIS_SWEEP_CASES)
PLOT_GROUP_BMS = {
    "baseline": BASELINE_BMS,
    "ablation": ABLATION_BMS,
    "themis-varients": THEMIS_VARIANT_BMS,
}
# Keep summary metric metadata local to this coordinator.  The existing plotting
# module imports pyplot at module import time; importing it here would defeat the
# process isolation promised by this entry point.  Worker functions still
# delegate the actual rendering to that module.
SUMMARY_PLOTS = (
    {
        "metric": "total_dropped_pkts",
        "output_png": "drop-pkts-vs-load.png",
        "title": "Dropped packets",
        "ylabel": "Total dropped packets (packets)",
    },
    {
        "metric": "total_dropped_bytes",
        "output_png": "drop-bytes-vs-load.png",
        "title": "Dropped bytes",
        "ylabel": "Total dropped bytes (B)",
    },
    {
        "metric": "drop_rate",
        "output_png": "drop-rate-vs-load.png",
        "title": "Drop rate",
        "ylabel": "Drop rate (%)",
    },
    {
        "metric": "sram_dropped_pkts",
        "output_png": "sram-dropped-pkts-vs-load.png",
        "title": "SRAM dropped packets",
        "ylabel": "SRAM dropped packets (packets)",
    },
    {
        "metric": "dram_dropped_pkts",
        "output_png": "dram-dropped-pkts-vs-load.png",
        "title": "DRAM dropped packets",
        "ylabel": "DRAM dropped packets (packets)",
    },
    {
        "metric": "avg_sram_buffered_bytes",
        "output_png": "avg-sram-buffered-bytes-vs-load.png",
        "title": "Average SRAM buffered bytes",
        "ylabel": "Average SRAM buffered bytes (B)",
    },
    {
        "metric": "avg_dram_buffered_bytes",
        "output_png": "avg-dram-buffered-bytes-vs-load.png",
        "title": "Average DRAM buffered bytes",
        "ylabel": "Average DRAM buffered bytes (B)",
    },
    {
        "metric": "avg_total_buffered_bytes",
        "output_png": "avg-total-buffered-bytes-vs-load.png",
        "title": "Average total buffered bytes",
        "ylabel": "Average total buffered bytes (B)",
    },
    {
        "metric": "avg_wcache_usage_bytes",
        "output_png": "avg-wcache-usage-bytes-vs-load.png",
        "title": "Average WCACHE usage",
        "ylabel": "Average WCACHE usage (B)",
    },
    {
        "metric": "peak_sram_buffered_bytes",
        "output_png": "peak-sram-buffered-bytes-vs-load.png",
        "title": "Peak SRAM buffered bytes",
        "ylabel": "Peak SRAM buffered bytes (B)",
    },
    {
        "metric": "peak_dram_buffered_bytes",
        "output_png": "peak-dram-buffered-bytes-vs-load.png",
        "title": "Peak DRAM buffered bytes",
        "ylabel": "Peak DRAM buffered bytes (B)",
    },
    {
        "metric": "peak_total_buffered_bytes",
        "output_png": "peak-total-buffered-bytes-vs-load.png",
        "title": "Peak total buffered bytes",
        "ylabel": "Peak total buffered bytes (B)",
    },
    {
        "metric": "peak_wcache_bytes",
        "output_png": "peak-wcache-usage-bytes-vs-load.png",
        "title": "Peak WCACHE usage",
        "ylabel": "Peak WCACHE usage (B)",
    },
)

USAGE_OUTPUT_STEMS = {
    "sram": "sram-buffered-bytes",
    "dram": "dram-buffered-bytes",
    "wcache": "wcache-usage",
}
USAGE_TOKENS = {
    "sram": ("sram",),
    "dram": ("dram",),
    "wcache": ("wcache", "wbuffer"),
}
USAGE_VALUE_COLUMNS = {
    "sram": ("sram_buffered_bytes", "allocated_sram_bytes", "buffered_bytes"),
    "dram": ("dram_buffered_bytes", "allocated_dram_bytes", "buffered_bytes"),
    "wcache": ("allocated_wbuffer_bytes", "wcache_bytes", "buffered_bytes"),
}
FLOW_CDF_NAME = "flow-size-cdf.csv"
MATRIX_NAME = "traffic-demand-matrix.csv"
HOTSPOT_NAME = "hotspot-share-distribution.csv"
CONGESTED_NAME = "congested-voq-timeseries.csv"
USAGE_NAME = "buffer-usage-timeseries.csv"
FLOW_SIZE_NAMES = {FLOW_CDF_NAME}
SUMMARY_NAMES = {"bm-summary.csv", "pcap-trace-drop-summary.csv"}
LOAD_RE = re.compile(r"(?P<load>[0-9]+(?:\.[0-9]+)?)%")
RATE_LOAD_RE = re.compile(
    r"(?P<rate>[0-9]+(?:\.[0-9]+)?)G-(?P<load>[0-9]+(?:\.[0-9]+)?)%",
    re.IGNORECASE,
)

# A single image root keeps every plotting view together while retaining a
# stable, discoverable layout.  These names are intentionally independent of
# the legacy output-directory names, which may have been chosen by callers.
IMAGE_OUTPUT_DIRS = ("per-load", "across-load", "ablation-comparisons")


def canonical_bm_name(value: str) -> str:
    """Return the canonical PCAP BM/result label for *value*."""

    return str(value).strip().lower()


def is_themis_sweep_case(value: str) -> bool:
    return canonical_bm_name(value) in THEMIS_SWEEP_CASES


def plot_bm_order(values: Iterable[str] | Mapping[str, Any]) -> list[str]:
    """Return stable core-BM then sweep-case order for plotting."""

    requested = {canonical_bm_name(str(value)) for value in values}
    return [
        *[bm for bm in BMS if bm in requested],
        *[bm for bm in THEMIS_SWEEP_CASES if bm in requested],
    ]


def format_number(value: float) -> str:
    return f"{value:g}"


def parse_bm_filter(
    value: str | Sequence[str] | None,
    group: str | None = None,
) -> list[str]:
    if value is None:
        if group in PLOT_GROUP_BMS:
            return list(PLOT_GROUP_BMS[group])
        return list(BASELINE_BMS)
    if isinstance(value, str):
        requested = [item for part in value.split(",") for item in part.split() if item]
    else:
        requested = [item for part in value for item in part.split(",") for item in part.split()]
    if not requested:
        raise ValueError("--bm must list at least one BM")
    canonical = [canonical_bm_name(bm) for bm in requested]
    invalid = [bm for bm in canonical if bm not in BMS and not is_themis_sweep_case(bm)]
    if invalid:
        valid = [*BMS, *THEMIS_SWEEP_CASES]
        raise ValueError(f"invalid BM(s): {invalid}; valid options: {valid}")
    return list(dict.fromkeys(canonical))


def bm_filter_for_group(
    value: str | Sequence[str] | None, group: str | None
) -> list[str]:
    """Resolve a named plotting group's default without filtering explicit BMs.

    ``--group`` is a view/output label, not a legacy comparison or sweep mode.
    Thus an explicit BM list is preserved exactly, including a list containing
    only Themis-SBM variants.
    """

    return parse_bm_filter(value, group=group)


def parse_load_value(name: str) -> float | None:
    match = LOAD_RE.search(name)
    if match:
        return float(match.group("load"))
    if name.startswith("load-"):
        try:
            return float(name.removeprefix("load-"))
        except ValueError:
            return None
    return None


def parse_rate_and_load(name: str) -> tuple[float | None, float | None]:
    match = RATE_LOAD_RE.search(name)
    if match:
        return float(match.group("rate")), float(match.group("load"))
    return None, parse_load_value(name)


def discover_load_dirs(data_dir: Path) -> list[Path]:
    """Return immediate load directories in deterministic numeric/name order."""

    candidates = [path for path in data_dir.iterdir() if path.is_dir()]
    return sorted(
        candidates,
        key=lambda path: (
            float("inf") if parse_load_value(path.name) is None else parse_load_value(path.name),
            path.name,
        ),
    )


def read_csv_rows(path: Path) -> list[dict[str, str]]:
    with path.open(newline="", encoding="ascii") as handle:
        return list(csv.DictReader(handle))


def _relative_parts(path: Path, root: Path) -> list[str]:
    try:
        return list(path.relative_to(root).parts)
    except ValueError:
        return list(path.parts)


def infer_bm(path: Path, load_dir: Path, row: Mapping[str, Any] | None = None) -> str | None:
    if row is not None:
        value = canonical_bm_name(str(row.get("bm", "")))
        if value in BMS or is_themis_sweep_case(value):
            return value

    relative_parts = _relative_parts(path, load_dir)
    for component in relative_parts[:-1]:
        candidate = canonical_bm_name(component)
        if candidate in BMS or is_themis_sweep_case(candidate):
            return candidate

    load_candidate = canonical_bm_name(load_dir.name)
    if load_candidate in BMS or is_themis_sweep_case(load_candidate):
        return load_candidate

    stem = path.stem.lower()
    labels = {*BMS, *THEMIS_SWEEP_CASES}
    for bm in sorted(labels, key=len, reverse=True):
        if stem == bm or stem.startswith(f"{bm}-") or stem.endswith(f"-{bm}"):
            return canonical_bm_name(bm)
    if stem == "bm-summary":
        return None
    if stem.endswith("-summary"):
        candidate = stem[: -len("-summary")]
        candidate = canonical_bm_name(candidate)
        if candidate in BMS or is_themis_sweep_case(candidate):
            return candidate
    return None


def iter_load_files(load_dir: Path) -> Iterable[Path]:
    yield from sorted(path for path in load_dir.rglob("*") if path.is_file())


def _find_named_file(load_dir: Path, name: str) -> Path | None:
    candidates = sorted(
        path for path in iter_load_files(load_dir) if path.name.lower() == name
    )
    return candidates[0] if candidates else None


def find_flow_file(load_dir: Path, bms: Sequence[str]) -> Path | None:
    del bms
    return _find_named_file(load_dir, FLOW_CDF_NAME)


def find_matrix_file(load_dir: Path) -> Path | None:
    return _find_named_file(load_dir, MATRIX_NAME)


def find_hotspot_file(load_dir: Path) -> Path | None:
    return _find_named_file(load_dir, HOTSPOT_NAME)


def find_summary_files(load_dir: Path) -> list[Path]:
    return sorted(
        path
        for path in iter_load_files(load_dir)
        if path.name.lower() in SUMMARY_NAMES or path.name.lower().endswith("-summary.csv")
    )


def find_congested_files(load_dir: Path) -> list[Path]:
    return sorted(
        path for path in iter_load_files(load_dir) if path.name.lower() == CONGESTED_NAME
    )


def read_metadata(load_dir: Path) -> dict[str, float]:
    """Read optional plotting metadata, with safe defaults for summary fixtures."""

    values: dict[str, float] = {}
    metadata_paths = sorted(
        path
        for path in iter_load_files(load_dir)
        if path.name.lower() in {"metadata.json", "plot-metadata.json", "summary-metadata.json"}
    )
    for path in metadata_paths:
        try:
            payload = json.loads(path.read_text(encoding="utf-8"))
        except (OSError, ValueError, TypeError):
            continue
        if isinstance(payload, dict):
            for key in ("link_gbps", "port_rate_gbps", "port_egress_rate_gbps", "duration_us", "segment_us", "total_us"):
                try:
                    if key in payload:
                        values[key] = float(payload[key])
                except (TypeError, ValueError):
                    pass

    for path in find_summary_files(load_dir):
        try:
            rows = read_csv_rows(path)
        except (OSError, csv.Error, UnicodeError):
            continue
        if not rows:
            continue
        row = rows[0]
        aliases = {
            "link_gbps": ("link_gbps", "link_rate_gbps", "port_rate_gbps", "port_egress_rate_gbps"),
            "duration_us": ("duration_us", "segment_us", "total_us", "trace_duration_us"),
        }
        for target, keys in aliases.items():
            if target in values:
                continue
            for key in keys:
                try:
                    if row.get(key, "") != "":
                        values[target] = float(row[key])
                        break
                except (TypeError, ValueError):
                    continue
    rate, load = parse_rate_and_load(load_dir.name)
    values.setdefault("link_gbps", rate if rate is not None else 1.0)
    values.setdefault("duration_us", 1_000_000.0)
    if load is not None:
        values.setdefault("load_percent", load)
    return values


def _flow_records(path: Path) -> list[tuple[int, int, int]]:
    rows = read_csv_rows(path)
    if not rows:
        return []
    if {"src_port", "dst_port", "flow_size_bytes"}.issubset(rows[0]):
        return [(int(row["src_port"]), int(row["dst_port"]), int(row["flow_size_bytes"])) for row in rows]
    return []


def _flow_sizes(path: Path) -> tuple[list[int], list[float] | None]:
    rows = read_csv_rows(path)
    if not rows:
        return [], None
    size_key = next((key for key in ("flow_size_bytes", "flow_size", "size_bytes", "size") if key in rows[0]), None)
    if size_key is None:
        return [], None
    sizes = [int(float(row[size_key])) for row in rows if row.get(size_key, "") != ""]
    cdf_key = next((key for key in ("cdf", "cdf_percent", "percent") if key in rows[0]), None)
    if cdf_key is None:
        return sizes, None
    return sizes, [float(row[cdf_key]) for row in rows]


def _usage_value_key(usage_key: str, fieldnames: Sequence[str]) -> str | None:
    candidates = list(USAGE_VALUE_COLUMNS[usage_key]) + ["value", "bytes", usage_key]
    return next((key for key in candidates if key in fieldnames), None)


def collect_usage(load_dir: Path, bms: Sequence[str]) -> dict[str, dict[str, list[tuple[float, float]]]]:
    """Collect aggregate buffer usage rows grouped by usage key and BM."""

    selected_bms = set(parse_bm_filter(bms))
    usage: dict[str, dict[str, list[tuple[float, float]]]] = {
        key: {} for key in USAGE_OUTPUT_STEMS
    }
    path = _find_named_file(load_dir, USAGE_NAME)
    if path is None:
        return usage
    try:
        rows = read_csv_rows(path)
    except (OSError, csv.Error, UnicodeError):
        return usage

    for row in rows:
        usage_key = str(row.get("usage_key", "")).strip().lower()
        bm = canonical_bm_name(str(row.get("bm", "")))
        if usage_key not in usage or bm not in selected_bms:
            continue
        try:
            time_value = float(row["time"])
            value = float(row["value"])
        except (KeyError, TypeError, ValueError):
            continue
        usage[usage_key].setdefault(bm, []).append((time_value, value))

    for usage_key in usage:
        for bm, series in usage[usage_key].items():
            series.sort(key=lambda item: (item[0], item[1]))
    return usage


def collect_congested(load_dir: Path, bms: Sequence[str]) -> dict[str, list[tuple[float, int]]]:
    """Collect aggregate congested-VOQ rows grouped by the row BM column."""

    selected_bms = set(parse_bm_filter(bms))
    collected: dict[str, list[tuple[float, int]]] = {}
    for path in find_congested_files(load_dir):
        try:
            rows = read_csv_rows(path)
        except (OSError, csv.Error, UnicodeError):
            continue
        for row in rows:
            bm = infer_bm(path, load_dir, row)
            if bm not in selected_bms:
                continue
            try:
                time_value = float(row["time"])
                value = int(float(row["congested_voq_count"]))
            except (KeyError, TypeError, ValueError):
                continue
            collected.setdefault(bm, []).append((time_value, value))

    for bm, series in collected.items():
        series.sort(key=lambda item: (item[0], item[1]))
    return collected


def merge_summary_rows(data_dir: Path, bms: Sequence[str]) -> list[dict[str, Any]]:
    """Read all per-load BM summaries without writing a merged CSV."""

    selected_bms = set(parse_bm_filter(bms))
    merged: list[dict[str, Any]] = []
    for load_dir in discover_load_dirs(data_dir):
        load_value = parse_load_value(load_dir.name)
        for path in find_summary_files(load_dir):
            rows = read_csv_rows(path)
            for index, source_row in enumerate(rows):
                row: dict[str, Any] = dict(source_row)
                # Summary writers normally emit numeric values, but accepting
                # ``20%`` here keeps the merge boundary tolerant of hand-made
                # per-load fixtures and directory-derived summaries.
                for field in ("load_percent", "load"):
                    value = row.get(field, "")
                    if isinstance(value, str):
                        row[field] = value.strip().removesuffix("%")
                bm = infer_bm(path, load_dir, row)
                if bm not in selected_bms:
                    continue
                row["bm"] = bm
                if row.get("load_percent", "") == "" and load_value is not None:
                    row["load_percent"] = str(load_value)
                if row.get("load", "") == "" and load_value is not None:
                    row["load"] = str(load_value)
                row.setdefault("run_name", f"{load_dir.name}-{bm}-{index}")
                merged.append(row)

    def sort_key(row: Mapping[str, Any]) -> tuple[str, float, str, str]:
        try:
            load = float(row.get("load_percent", row.get("load", "inf")))
        except (TypeError, ValueError):
            load = float("inf")
        return (str(row.get("bm", "")), load, str(row.get("run_name", "")), str(row.get("load", "")))

    return sorted(merged, key=sort_key)


def _stage_line(
    name: str,
    status: str,
    group: str,
    scenario: str,
    output: Path | None = None,
    elapsed_s: str | None = None,
) -> None:
    suffix = f" elapsed_s={elapsed_s}" if elapsed_s is not None else ""
    suffix += f" output={output}" if output is not None else ""
    print(
        f"[stage:summary-plot-{name}] group={group} scenario={scenario} status={status}{suffix}",
        flush=True,
    )


def _write_png_pdf(plotter: Any, png_path: Path) -> None:
    png_path.parent.mkdir(parents=True, exist_ok=True)
    plotter(png_path)
    plotter(png_path.with_suffix(".pdf"))


def _flow_size_task(task: Mapping[str, Any]) -> str | None:
    path = Path(task["input_path"])
    output = Path(task["output"])
    sizes, cdf = _flow_sizes(path)
    if not sizes:
        return None
    import matplotlib

    matplotlib.use("Agg")
    import matplotlib.pyplot as plt

    ordered = sorted(zip(sizes, cdf, strict=True)) if cdf is not None and len(cdf) == len(sizes) else None

    def plot(path_out: Path) -> None:
        figure, axis = plt.subplots()
        if ordered is None:
            sorted_sizes = sorted(sizes)
            values = [100.0 * (index + 1) / len(sorted_sizes) for index in range(len(sorted_sizes))]
        else:
            sorted_sizes = [value for value, _ in ordered]
            values = [value for _, value in ordered]
        axis.step(sorted_sizes, values, where="post")
        axis.set_title(f"PCAP Trace Flow Size CDF ({task['load']})")
        axis.set_xlabel("Flow Size (B)")
        axis.set_ylabel("CDF (%)")
        axis.set_ylim(0.0, 100.0)
        axis.grid(True, alpha=0.3)
        figure.tight_layout()
        figure.savefig(path_out)
        plt.close(figure)

    _write_png_pdf(plot, output)
    return str(output)


def _read_demand_matrix(path: Path) -> list[list[float]]:
    rows = read_csv_rows(path)
    entries: list[tuple[int, int, float]] = []
    for row in rows:
        try:
            entries.append((int(row["src_port"]), int(row["dst_port"]), float(row["demand_bytes"])))
        except (KeyError, TypeError, ValueError):
            continue
    if not entries:
        return []
    size = max(max(src, dst) for src, dst, _ in entries) + 1
    matrix = [[0.0 for _ in range(size)] for _ in range(size)]
    for src, dst, demand in entries:
        matrix[src][dst] += demand
    return matrix


def _plot_hotspot_rows(plt: Any, rows: Sequence[Mapping[str, Any]], path: Path, title: str) -> None:
    # The CSV is ordered by hotspot rank, but this chart's x-axis is the
    # destination port. Connect points in port order so the line does not
    # zigzag back and forth across the plot.
    ordered = sorted(
        rows,
        key=lambda row: float(row.get("port_index", "inf")),
    )
    ports = [int(float(row["port_index"])) for row in ordered]
    loads = [float(row["egress_load_percent"]) for row in ordered]
    figure, axis = plt.subplots(figsize=(11, 6), constrained_layout=True)
    axis.bar(ports, loads, color="#3b82f6", width=0.8, label="Offered ingress load")
    axis.plot(ports, loads, color="#1d4ed8", linewidth=1.2)
    axis.axhline(100.0, color="#dc2626", linestyle="--", linewidth=1.2, label="Port egress capacity")
    axis.set_title(f"{title}: destination port load vs egress capacity")
    axis.set_xlabel("Destination port")
    axis.set_ylabel("Offered ingress load (% of port egress rate)")
    if ports:
        axis.set_xlim(min(ports) - 0.75, max(ports) + 0.75)
    axis.set_ylim(bottom=0.0)
    axis.grid(axis="y", alpha=0.25)
    axis.legend(loc="best")
    figure.savefig(path, dpi=180)
    plt.close(figure)


def _heatmap_task(task: Mapping[str, Any]) -> str | None:
    matrix_path = Path(task["matrix_path"])
    hotspot_path = Path(task["hotspot_path"])
    matrix = _read_demand_matrix(matrix_path)
    try:
        hotspot_rows = read_csv_rows(hotspot_path)
    except (OSError, csv.Error, UnicodeError):
        hotspot_rows = []
    if not matrix or not hotspot_rows:
        return None

    import matplotlib

    matplotlib.use("Agg")
    import matplotlib.pyplot as plt
    import numpy as np
    import plot_pcap_trace_traffic_heatmaps as heatmaps

    output_dir = Path(task["output"])
    title = f"PCAP trace traffic demand (load {task['load']})"
    output_dir.mkdir(parents=True, exist_ok=True)
    matrix_array = np.asarray(matrix, dtype=float)
    heatmaps.plot_heatmap(matrix_array, output_dir / "traffic-demand-heatmap.png", title)
    heatmaps.plot_heatmap(matrix_array, output_dir / "traffic-demand-heatmap.pdf", title)
    _plot_hotspot_rows(
        plt, hotspot_rows, output_dir / "hotspot-share-distribution.png", title
    )
    _plot_hotspot_rows(
        plt, hotspot_rows, output_dir / "hotspot-share-distribution.pdf", title
    )
    return str(output_dir)


def _congested_task(task: Mapping[str, Any]) -> str | None:
    import plot_pcap_trace_drop_summary as common

    series_by_bm = {
        common.canonical_bm_name(str(bm)): series
        for bm, series in task["series"].items()
    }
    if not series_by_bm:
        return None

    output = Path(task["output"])
    output.parent.mkdir(parents=True, exist_ok=True)

    def plot(path_out: Path) -> None:
        plot = common.LinePlot()
        for bm in common.plot_bm_order(series_by_bm):
            series = series_by_bm.get(bm)
            if not series:
                continue
            x = [time_value for time_value, _ in series]
            y = [value for _, value in series]
            plot.plot(
                x,
                y,
                label=bm,
                drawstyle="steps-post",
                linewidth=1.5,
                **common.get_bm_plot_args(bm, markevery=max(1, len(x) // 20)),
            )
        plot.ax.set_title(f"PCAP Trace - Congested VOQs over Time ({task['load']})")
        plot.ax.set_xlabel("Time (s)")
        plot.ax.set_ylabel("Congested VOQ count")
        plot.ax.set_ylim(bottom=0)
        common.add_compact_legend(plot.fig, plot.ax)
        plot.savefig(path_out)

    plot(output)
    return str(output)


def _usage_task(task: Mapping[str, Any]) -> list[str]:
    outputs: list[str] = []
    import plot_pcap_trace_drop_summary as common

    for usage_key, usage_by_bm in task["usage"].items():
        if not usage_by_bm:
            continue
        output = Path(task["output_dir"]) / f"{USAGE_OUTPUT_STEMS[usage_key]}-by-bm.png"
        common.plot_usage_by_scenario(
            float(task.get("gbps", 0.0)), usage_key, usage_by_bm, output
        )
        outputs.append(str(output))
    return outputs


def _metric_task(task: Mapping[str, Any]) -> str:
    import plot_pcap_trace_drop_summary as common

    output = Path(task["output"])
    output.parent.mkdir(parents=True, exist_ok=True)
    common.plot_metric(
        task["rows"],
        task["metric"],
        output,
        task["title"],
        task["ylabel"],
    )
    return str(output)


def _drop_rate_task(task: Mapping[str, Any]) -> str | None:
    """Render one drop-rate-by-BM plot containing all available loads."""

    import plot_pcap_trace_drop_summary as common

    values_by_load = task.get("values_by_load")
    if values_by_load is None:
        # Keep direct callers of the old worker contract working while the
        # coordinator uses the single-task multi-load contract below.
        values = task.get("values")
        load = str(task.get("load", ""))
        values_by_load = {load: values} if isinstance(values, Mapping) else {}
    if not isinstance(values_by_load, Mapping):
        return None

    ordered_loads = sorted(
        (str(load) for load in values_by_load),
        key=lambda load: (
            float("inf") if parse_load_value(load) is None else parse_load_value(load),
            load,
        ),
    )
    values_by_load = {
        load: {
            common.canonical_bm_name(str(bm)): value
            for bm, value in values_by_load[load].items()
        }
        for load in ordered_loads
        if isinstance(values_by_load[load], Mapping) and values_by_load[load]
    }
    if not values_by_load:
        return None

    requested_bms = [common.canonical_bm_name(str(bm)) for bm in task["bms"]]
    bms = [
        bm
        for bm in common.plot_bm_order(requested_bms)
        if any(bm in values for values in values_by_load.values())
    ]
    if not bms:
        return None

    import matplotlib

    matplotlib.use("Agg")
    import matplotlib.pyplot as plt
    output = Path(task["output"])

    def plot(path_out: Path) -> None:
        figure, axis = plt.subplots(figsize=(max(11.0, 0.75 * len(bms)), 6.0))
        positions = list(range(len(bms)))
        for index, load in enumerate(values_by_load):
            color = common.colors[index % len(common.colors)]
            rates = [
                100.0 * float(values_by_load[load][bm])
                if bm in values_by_load[load]
                else float("nan")
                for bm in bms
            ]
            axis.plot(
                positions,
                rates,
                label=load,
                color=color,
                linewidth=1.5,
                marker=common.markers[index % len(common.markers)],
                markersize=6,
                markerfacecolor=color,
                markeredgecolor=color,
            )
        axis.set_title("PCAP Trace - Drop rate by BM")
        axis.set_xlabel("Buffer management mode")
        axis.set_ylabel("Drop rate (%)")
        axis.set_xticks(positions)
        axis.set_xticklabels(bms, rotation=45, ha="right")
        axis.set_ylim(bottom=0.0)
        axis.grid(axis="y", alpha=0.25)
        axis.legend(title="Load", loc="best")
        figure.tight_layout()
        figure.savefig(path_out, dpi=180)
        plt.close(figure)

    _write_png_pdf(plot, output)
    return str(output)


def _ablation_comparison_task(task: Mapping[str, Any]) -> list[str]:
    import ablation_plot_groups
    import plot_pcap_trace_drop_summary as common

    return [
        str(path)
        for path in ablation_plot_groups.write_ablation_comparison_line_plots(
            task["rows"],
            Path(task["output"]),
            common.SUMMARY_PLOTS,
            common.plot_metric,
        )
    ]


def _run_process_tasks(tasks: Sequence[Mapping[str, Any]], worker: Any, parallel: int) -> list[Any]:
    if not tasks:
        return []
    results: list[Any] = []
    failures: list[tuple[int, str]] = []
    with ProcessPoolExecutor(max_workers=parallel) as executor:
        futures = [executor.submit(worker, task) for task in tasks]
        for index, future in enumerate(futures):
            try:
                results.append(future.result())
            except Exception as error:  # noqa: BLE001 - report every stable task failure
                failures.append((index, f"{type(error).__name__}: {error}"))
                results.append(None)
    if failures:
        details = "; ".join(f"task[{index}] {message}" for index, message in failures)
        raise RuntimeError(f"plot worker failure(s): {details}")
    return results


def _load_tasks(data_dir: Path, output_dir: Path, bms: Sequence[str]) -> list[dict[str, Any]]:
    tasks: list[dict[str, Any]] = []
    for load_dir in discover_load_dirs(data_dir):
        flow_file = find_flow_file(load_dir, bms)
        metadata = read_metadata(load_dir)
        tasks.append(
            {
                "load": load_dir.name,
                "load_dir": str(load_dir),
                "flow_file": str(flow_file) if flow_file is not None else None,
                "matrix_file": (
                    str(find_matrix_file(load_dir))
                    if find_matrix_file(load_dir) is not None
                    else None
                ),
                "hotspot_file": (
                    str(find_hotspot_file(load_dir))
                    if find_hotspot_file(load_dir) is not None
                    else None
                ),
                "metadata": metadata,
                "output_dir": str(output_dir / load_dir.name),
            }
        )
    return tasks


def run_flow_size_stage(data_dir: Path, output_dir: Path, bms: Sequence[str], parallel: int) -> None:
    tasks = []
    for task in _load_tasks(data_dir, output_dir, bms):
        if task["flow_file"]:
            tasks.append(
                {
                    "input_path": task["flow_file"],
                    "output": str(Path(task["output_dir"]) / "flow-size-cdf.png"),
                    "load": task["load"],
                }
            )
    _run_process_tasks(tasks, _flow_size_task, parallel)


def run_heatmap_stage(data_dir: Path, output_dir: Path, bms: Sequence[str], parallel: int) -> None:
    tasks = []
    for task in _load_tasks(data_dir, output_dir, bms):
        if task["matrix_file"] and task["hotspot_file"]:
            tasks.append(
                {
                    "matrix_path": task["matrix_file"],
                    "hotspot_path": task["hotspot_file"],
                    "output": task["output_dir"],
                    "load": task["load"],
                }
            )
    _run_process_tasks(tasks, _heatmap_task, parallel)


def run_congested_stage(data_dir: Path, output_dir: Path, bms: Sequence[str], parallel: int) -> None:
    tasks = []
    for load_dir in discover_load_dirs(data_dir):
        series = collect_congested(load_dir, bms)
        if series:
            tasks.append(
                {
                    "series": series,
                    "load": load_dir.name,
                    "output": str(output_dir / load_dir.name / "congested-voq-over-time.png"),
                }
            )
    _run_process_tasks(tasks, _congested_task, parallel)


def run_buffer_stage(data_dir: Path, output_dir: Path, bms: Sequence[str], parallel: int) -> None:
    tasks = []
    for load_dir in discover_load_dirs(data_dir):
        usage = collect_usage(load_dir, bms)
        if any(usage_map for usage_map in usage.values()):
            metadata = read_metadata(load_dir)
            load_value = metadata.get("load_percent", parse_load_value(load_dir.name) or 0.0)
            link_gbps = metadata.get("link_gbps", 1.0)
            tasks.append(
                {
                    "usage": usage,
                    "output_dir": str(output_dir / load_dir.name),
                    "gbps": link_gbps * load_value / 100.0,
                }
            )
    _run_process_tasks(tasks, _usage_task, parallel)


def collect_drop_rates(load_dir: Path, bms: Sequence[str]) -> dict[str, float]:
    """Read one drop-rate value per selected BM from a per-load summary."""

    selected_bms = set(parse_bm_filter(bms))
    values: dict[str, float] = {}
    for path in find_summary_files(load_dir):
        try:
            rows = read_csv_rows(path)
        except (OSError, csv.Error, UnicodeError):
            continue
        for row in rows:
            bm = infer_bm(path, load_dir, row)
            if bm not in selected_bms:
                continue
            try:
                value = float(row["drop_rate"])
            except (KeyError, TypeError, ValueError):
                continue
            values[bm] = value
    return values


def run_drop_rate_stage(
    data_dir: Path, output_dir: Path, bms: Sequence[str], parallel: int
) -> None:
    """Render one drop-rate-by-BM chart containing every discovered load."""

    values_by_load: dict[str, dict[str, float]] = {}
    for load_dir in discover_load_dirs(data_dir):
        values = collect_drop_rates(load_dir, bms)
        if values:
            values_by_load[load_dir.name] = values
    tasks = []
    if values_by_load:
        tasks.append(
            {
                "values_by_load": values_by_load,
                "bms": list(bms),
                "output": str(output_dir / "drop-rate-by-bm.png"),
            }
        )
    _run_process_tasks(tasks, _drop_rate_task, parallel)


def _metric_specs() -> list[dict[str, str]]:
    return [
        {
            "metric": str(spec["metric"]),
            "output_png": str(spec["output_png"]),
            "title": str(spec["title"]),
            "ylabel": str(spec["ylabel"]),
        }
        for spec in SUMMARY_PLOTS
    ]


def run_across_load_stage(
    data_dir: Path,
    output_dir: Path,
    bms: Sequence[str],
    parallel: int,
) -> list[dict[str, Any]]:
    rows = merge_summary_rows(data_dir, bms)
    if not rows:
        return rows
    tasks: list[dict[str, Any]] = []
    for spec in _metric_specs():
        metric_rows = [row for row in rows if row.get(spec["metric"], "") not in ("", None)]
        if not metric_rows:
            LOGGER.warning("Skipping metric without data: %s", spec["metric"])
            continue
        tasks.append(
            {
                "rows": metric_rows,
                "metric": spec["metric"],
                "output": str(output_dir / spec["output_png"]),
                "title": spec["title"],
                "ylabel": spec["ylabel"],
            }
        )
    _run_process_tasks(tasks, _metric_task, parallel)
    return rows


def run_ablation_comparison_stage(
    rows: Sequence[Mapping[str, Any]], output_dir: Path, parallel: int
) -> None:
    _validate_ablation_rows(rows)
    if not rows:
        return
    _run_process_tasks(
        [{"rows": list(rows), "output": str(output_dir)}],
        _ablation_comparison_task,
        parallel,
    )


def _validate_ablation_rows(rows: Sequence[Mapping[str, Any]]) -> None:
    """Reject an incomplete ablation cube before starting a worker process.

    The lower-level ablation writer performs the same validation, but doing it
    at the coordinator boundary makes the command-line failure deterministic
    and keeps the actionable missing-BM list out of a process-pool wrapper.
    """

    import ablation_plot_groups

    available_bms = {
        str(row.get("bm", "")).strip().lower()
        for row in rows
        if str(row.get("bm", "")).strip()
    }
    required_bms = {bm.lower() for bm in ablation_plot_groups.BM_FACTOR}
    missing_bms = sorted(required_bms - available_bms)
    if missing_bms:
        raise ValueError(
            "ablation plots require a complete 2^3 row cube; "
            f"missing BM rows: {', '.join(missing_bms)}"
        )


def derive_image_output_dirs(image_root: Path) -> dict[str, Path]:
    """Return the three plotting directories below a unified image root."""

    root = Path(image_root)
    return {name: root / name for name in IMAGE_OUTPUT_DIRS}


def resolve_output_dirs(args: argparse.Namespace) -> dict[str, Path | None]:
    """Resolve unified or legacy output arguments into one stable layout.

    ``--image-root`` is deliberately exclusive with the two legacy options:
    accepting a mixture would make it unclear which directory receives a
    stage's images.  Legacy callers must continue to provide both output
    directories together.
    """

    image_root = getattr(args, "image_root", None)
    per_load = getattr(args, "per_load_output_dir", None)
    across_load = getattr(args, "across_load_output_dir", None)
    legacy_count = sum(path is not None for path in (per_load, across_load))

    if image_root is not None:
        if legacy_count:
            raise ValueError(
                "--image-root cannot be combined with "
                "--per-load-output-dir or --across-load-output-dir"
            )
        derived = derive_image_output_dirs(image_root)
        return {
            "image-root": Path(image_root),
            **derived,
        }

    if legacy_count == 1:
        raise ValueError(
            "--per-load-output-dir and --across-load-output-dir must be provided together"
        )
    if legacy_count == 0:
        raise ValueError(
            "provide --image-root, or provide both "
            "--per-load-output-dir and --across-load-output-dir"
        )

    assert per_load is not None and across_load is not None
    return {
        "image-root": None,
        "per-load": per_load,
        "across-load": across_load,
        "ablation-comparisons": across_load.parent / "ablation-comparisons",
    }


def build_parser() -> argparse.ArgumentParser:
    parser = argparse.ArgumentParser(
        description=(
            "Render PCAP per-load and across-load summary plots without "
            "writing CSV outputs."
        )
    )
    parser.add_argument("--data-dir", type=Path, required=True)
    parser.add_argument(
        "--image-root",
        type=Path,
        default=None,
        help=(
            "Unified image-only root. Stages write below its per-load, "
            "across-load, and ablation-comparisons subdirectories."
        ),
    )
    parser.add_argument(
        "--per-load-output-dir",
        type=Path,
        default=None,
        help=(
            "Legacy per-load image directory (must be paired with "
            "--across-load-output-dir)."
        ),
    )
    parser.add_argument(
        "--across-load-output-dir",
        type=Path,
        default=None,
        help=(
            "Legacy across-load image directory (must be paired with "
            "--per-load-output-dir)."
        ),
    )
    parser.add_argument("--parallel", type=int, default=2)
    parser.add_argument("--bm", default=None, help="Comma- or space-separated BM filter")
    parser.add_argument("--flow-size-cdf", action="store_true")
    parser.add_argument(
        "--heatmap",
        "--traffic-demand-heatmap",
        dest="heatmap",
        action="store_true",
    )
    parser.add_argument("--drop-rate", action="store_true")
    parser.add_argument("--congested-voq", action="store_true")
    parser.add_argument("--buffer-usage", action="store_true")
    parser.add_argument("--across-load", action="store_true")
    parser.add_argument(
        "--ablation-comparisons",
        action="store_true",
        help="Render six four-BM incremental ablation comparisons as line plots.",
    )
    parser.add_argument(
        "--group",
        default="baseline",
        help=(
            "Named plot view (baseline, ablation, or themis-varients). The "
            "value labels output/stage messages and does not restrict an "
            "explicit --bm list."
        ),
    )
    parser.add_argument("--scenario", default="pcap-trace")
    return parser


def main(argv: Sequence[str] | None = None) -> int:
    parser = build_parser()
    args = parser.parse_args(argv)
    try:
        output_dirs = resolve_output_dirs(args)
    except ValueError as error:
        parser.error(str(error))
    if args.parallel <= 0:
        raise SystemExit("--parallel must be positive")
    if not args.data_dir.is_dir():
        raise SystemExit(f"data directory does not exist: {args.data_dir}")
    selected = any(
        (
            args.flow_size_cdf,
            args.heatmap,
            args.drop_rate,
            args.congested_voq,
            args.buffer_usage,
            args.across_load,
            args.ablation_comparisons,
        )
    )
    if not selected:
        LOGGER.info("No summary plot flags selected")
        return 0

    bms = bm_filter_for_group(args.bm, args.group)
    if output_dirs["image-root"] is not None:
        required_output_names: list[str] = []
        if any(
            (
                args.flow_size_cdf,
                args.heatmap,
                args.congested_voq,
                args.buffer_usage,
            )
        ):
            required_output_names.append("per-load")
        if args.drop_rate or args.across_load:
            required_output_names.append("across-load")
        if args.ablation_comparisons:
            required_output_names.append("ablation-comparisons")
        for name in required_output_names:
            output_dir = output_dirs[name]
            assert output_dir is not None
            output_dir.mkdir(parents=True, exist_ok=True)
    else:
        # Preserve the old command's behavior and directory locations when
        # callers have not opted into the unified image root.
        assert output_dirs["per-load"] is not None
        assert output_dirs["across-load"] is not None
        output_dirs["per-load"].mkdir(parents=True, exist_ok=True)
        output_dirs["across-load"].mkdir(parents=True, exist_ok=True)
    per_load_output_dir = output_dirs["per-load"]
    across_load_output_dir = output_dirs["across-load"]
    ablation_comparisons_output_dir = output_dirs["ablation-comparisons"]
    assert per_load_output_dir is not None
    assert across_load_output_dir is not None
    assert ablation_comparisons_output_dir is not None
    if output_dirs["image-root"] is None or any(
        (
            args.flow_size_cdf,
            args.heatmap,
            args.congested_voq,
            args.buffer_usage,
        )
    ):
        # Preserve one stable directory per discovered load whenever a
        # per-load plot stage is selected, even if a load has no optional
        # trace/usage file to render.
        for load_dir in discover_load_dirs(args.data_dir):
            (per_load_output_dir / load_dir.name).mkdir(parents=True, exist_ok=True)

    rows: list[dict[str, Any]] = []
    stages = (
        (
            "flow-size-cdf",
            args.flow_size_cdf,
            run_flow_size_stage,
            per_load_output_dir,
        ),
        ("heatmap", args.heatmap, run_heatmap_stage, per_load_output_dir),
        ("drop-rate", args.drop_rate, run_drop_rate_stage, across_load_output_dir),
        (
            "congested-voq",
            args.congested_voq,
            run_congested_stage,
            per_load_output_dir,
        ),
        ("buffer-usage", args.buffer_usage, run_buffer_stage, per_load_output_dir),
    )
    for name, enabled, function, output in stages:
        if not enabled:
            continue
        started_at = time.monotonic()
        _stage_line(name, "start", args.group, args.scenario, output)
        try:
            function(args.data_dir, output, bms, args.parallel)
        except Exception as error:  # noqa: BLE001 - stage boundary must report failure
            elapsed_s = f"{time.monotonic() - started_at:.3f}"
            _stage_line(name, "failed", args.group, args.scenario, output, elapsed_s)
            LOGGER.error("summary plot stage %s failed: %s", name, error)
            return 1
        elapsed_s = f"{time.monotonic() - started_at:.3f}"
        _stage_line(name, "done", args.group, args.scenario, output, elapsed_s)

    if args.across_load:
        started_at = time.monotonic()
        _stage_line(
            "across-load", "start", args.group, args.scenario, across_load_output_dir
        )
        try:
            rows = run_across_load_stage(
                args.data_dir,
                across_load_output_dir,
                bms,
                args.parallel,
            )
        except Exception as error:  # noqa: BLE001 - stage boundary must report failure
            elapsed_s = f"{time.monotonic() - started_at:.3f}"
            _stage_line(
                "across-load",
                "failed",
                args.group,
                args.scenario,
                across_load_output_dir,
                elapsed_s,
            )
            LOGGER.error("summary plot stage across-load failed: %s", error)
            return 1
        elapsed_s = f"{time.monotonic() - started_at:.3f}"
        _stage_line(
            "across-load",
            "done",
            args.group,
            args.scenario,
            across_load_output_dir,
            elapsed_s,
        )
    elif args.ablation_comparisons:
        # Ablation is a separate pipeline stage.  It needs the merged rows as
        # input, but must not render the regular across-load metric plots here:
        # the parent pipeline may run those stages independently and would
        # otherwise make both processes write the same output files.
        rows = merge_summary_rows(args.data_dir, bms)

    if args.ablation_comparisons:
        started_at = time.monotonic()
        _stage_line(
            "ablation-comparisons",
            "start",
            args.group,
            args.scenario,
            ablation_comparisons_output_dir,
        )
        try:
            run_ablation_comparison_stage(
                rows,
                ablation_comparisons_output_dir,
                args.parallel,
            )
        except Exception as error:  # noqa: BLE001 - stage boundary must report failure
            elapsed_s = f"{time.monotonic() - started_at:.3f}"
            _stage_line(
                "ablation-comparisons",
                "failed",
                args.group,
                args.scenario,
                ablation_comparisons_output_dir,
                elapsed_s,
            )
            LOGGER.error("summary plot stage ablation-comparisons failed: %s", error)
            return 1
        elapsed_s = f"{time.monotonic() - started_at:.3f}"
        _stage_line(
            "ablation-comparisons",
            "done",
            args.group,
            args.scenario,
            ablation_comparisons_output_dir,
            elapsed_s,
        )
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
