#!/usr/bin/env python3
"""Render traffic-matrix summary plots from per-load CSV data.

This is the plotting half of the traffic-matrix summary pipeline.  The input
directory is expected to contain one directory per load, with files produced by
the data stage, for example::

    per-load-summary-data/<load>/bm-summary.csv
    per-load-summary-data/<load>/flow-size-cdf.csv
    per-load-summary-data/<load>/traffic-demand-matrix.csv
    per-load-summary-data/<load>/hotspot-share-distribution.csv

The renderer never discovers simulator run directories and never writes CSV
files.  Matplotlib work is performed in bounded worker processes.  A worker
for a load renders every matrix epoch serially; independent loads, metrics,
and ablation pairs are independent tasks.

The command accepts either ``--stage NAME`` or the stage flags used by the
backbone runners.  The supported stages are ``flow-size-cdf``, ``heatmap``
(including hotspot output), ``drop-rate-by-bm``, ``across-load``,
``ablation-groups``, and ``ablation-stacked-area``.
"""

from __future__ import annotations

import argparse
import csv
import logging
import math
import re
import sys
import time
from concurrent.futures import ProcessPoolExecutor, ThreadPoolExecutor, as_completed
from pathlib import Path
from typing import Any, Iterable, Mapping, Sequence


SCRIPT_DIR = Path(__file__).resolve().parent
if str(SCRIPT_DIR) not in sys.path:
    sys.path.insert(0, str(SCRIPT_DIR))

import ablation_plot_groups


LOGGER = logging.getLogger("traffic_matrix_summary_outputs")
DEFAULT_PARALLEL = 2
DEFAULT_SCENARIO = "traffic-matrix"

# Keep this metadata in lockstep with plot_traffic_matrix_summary.py.  It is
# intentionally kept import-free in the coordinator so importing this stage
# does not initialise pyplot before a worker starts.
BMS = (
    "dt",
    "bbm",
    "occamy",
    "pushout",
    "themis",
    "themis-portwise",
    "dt-sram",
    "dt-spill",
    "dt-bandwidth-aware",
    "dt-proactive",
    "bbm-reactive",
    "bbm-pushout",
    "bbm-bandwidth-agnostic",
)
SWEEP_CASE_RE = re.compile(r"^pw-o[0-9]+(?:p[0-9]+)?-i[0-9]+(?:p[0-9]+)?$", re.IGNORECASE)

SUMMARY_PLOTS = (
    {
        "metric": "total_dropped_pkts",
        "output_png": "drop-pkts-vs-load.png",
        "title": "Total Dropped Packets vs. Load",
        "ylabel": "Total Dropped Packets (packets)",
    },
    {
        "metric": "total_dropped_bytes",
        "output_png": "drop-bytes-vs-load.png",
        "title": "Total Dropped Bytes vs. Load",
        "ylabel": "Total Dropped Bytes (B)",
    },
    {
        "metric": "drop_rate",
        "output_png": "drop-rate-vs-load.png",
        "title": "Drop Rate vs. Load",
        "ylabel": "Drop Rate (%)",
        "scale": 100.0,
    },
    {
        "metric": "sram_dropped_pkts",
        "output_png": "sram-dropped-pkts-vs-load.png",
        "title": "SRAM Dropped Packets vs. Load",
        "ylabel": "SRAM Dropped Packets (packets)",
    },
    {
        "metric": "dram_dropped_pkts",
        "output_png": "dram-dropped-pkts-vs-load.png",
        "title": "DRAM Dropped Packets vs. Load",
        "ylabel": "DRAM Dropped Packets (packets)",
    },
    {
        "metric": "avg_sram_buffered_bytes",
        "output_png": "avg-sram-buffered-bytes-vs-load.png",
        "title": "Average SRAM Buffered Bytes vs. Load",
        "ylabel": "Average SRAM Buffered Bytes (B)",
    },
    {
        "metric": "avg_dram_buffered_bytes",
        "output_png": "avg-dram-buffered-bytes-vs-load.png",
        "title": "Average DRAM Buffered Bytes vs. Load",
        "ylabel": "Average DRAM Buffered Bytes (B)",
    },
    {
        "metric": "avg_total_buffered_bytes",
        "output_png": "avg-total-buffered-bytes-vs-load.png",
        "title": "Average Total Buffered Bytes vs. Load",
        "ylabel": "Average Total Buffered Bytes (B)",
    },
    {
        "metric": "avg_wcache_usage_bytes",
        "output_png": "avg-wcache-usage-bytes-vs-load.png",
        "title": "Average WCACHE Usage vs. Load",
        "ylabel": "Average WCACHE Usage (B)",
    },
    {
        "metric": "peak_sram_buffered_bytes",
        "output_png": "peak-sram-buffered-bytes-vs-load.png",
        "title": "Peak SRAM Buffered Bytes vs. Load",
        "ylabel": "Peak SRAM Buffered Bytes (B)",
    },
    {
        "metric": "peak_dram_buffered_bytes",
        "output_png": "peak-dram-buffered-bytes-vs-load.png",
        "title": "Peak DRAM Buffered Bytes vs. Load",
        "ylabel": "Peak DRAM Buffered Bytes (B)",
    },
    {
        "metric": "peak_total_buffered_bytes",
        "output_png": "peak-total-buffered-bytes-vs-load.png",
        "title": "Peak Total Buffered Bytes vs. Load",
        "ylabel": "Peak Total Buffered Bytes (B)",
    },
    {
        "metric": "peak_wcache_bytes",
        "output_png": "peak-wcache-usage-bytes-vs-load.png",
        "title": "Peak WCACHE Usage vs. Load",
        "ylabel": "Peak WCACHE Usage (B)",
    },
)

BM_SUMMARY_NAME = "bm-summary.csv"
FLOW_CDF_NAME = "flow-size-cdf.csv"
MATRIX_NAME = "traffic-demand-matrix.csv"
HOTSPOT_NAME = "hotspot-share-distribution.csv"
LOAD_RE = re.compile(r"(?P<load>[0-9]+(?:\.[0-9]+)?)%")
RATE_LOAD_RE = re.compile(
    r"(?P<rate>[0-9]+(?:\.[0-9]+)?)G-(?P<load>[0-9]+(?:\.[0-9]+)?)%",
    re.IGNORECASE,
)
STAGES = (
    "flow-size-cdf",
    "heatmap",
    "drop-rate-by-bm",
    # Keep a descriptive alias for callers that name the stage by its scope.
    "per-load-drop-rate",
    "across-load",
    "ablation-groups",
    "ablation-stacked-area",
)


def parse_bm_filter(value: str | Sequence[str] | None) -> list[str]:
    """Parse a comma/space separated BM list, preserving requested order."""

    if value is None:
        return list(BMS)
    if isinstance(value, str):
        parts: Iterable[str] = (value,)
    else:
        parts = value
    requested = [
        item
        for part in parts
        for item in str(part).replace(",", " ").split()
        if item
    ]
    if not requested:
        raise ValueError("--bm must list at least one BM")
    normalized = [item.lower() for item in requested]
    invalid = [bm for bm in normalized if bm not in BMS and not SWEEP_CASE_RE.fullmatch(bm)]
    if invalid:
        raise ValueError(
            f"invalid BM(s): {invalid}; valid options: {list(BMS)} or a sweep case identifier"
        )
    return list(dict.fromkeys(normalized))


def discover_summary_bms(data_dir: Path) -> list[str]:
    """Discover core BMs and sweep case identifiers from summary CSVs."""

    discovered: set[str] = set()
    for path in data_dir.rglob(BM_SUMMARY_NAME):
        try:
            rows = read_csv_rows(path)
        except (OSError, UnicodeError, csv.Error):
            continue
        for row in rows:
            value = str(row.get("bm", "")).strip().lower()
            if value in BMS or SWEEP_CASE_RE.fullmatch(value):
                discovered.add(value)
    return [bm for bm in BMS if bm in discovered] + sorted(discovered - set(BMS))


def parse_load_value(name: str) -> float | None:
    """Extract a numeric target load from common load-directory names."""

    match = RATE_LOAD_RE.search(name)
    if match:
        return float(match.group("load"))
    match = LOAD_RE.search(name)
    if match:
        return float(match.group("load"))
    if name.lower().startswith("load-"):
        try:
            return float(name[5:])
        except ValueError:
            return None
    try:
        return float(name)
    except ValueError:
        return None


def discover_load_dirs(data_dir: Path) -> list[Path]:
    """Return immediate load directories in deterministic numeric/name order."""

    candidates = [path for path in data_dir.iterdir() if path.is_dir()]
    return sorted(
        candidates,
        key=lambda path: (
            math.inf if parse_load_value(path.name) is None else parse_load_value(path.name),
            path.name,
        ),
    )


def read_csv_rows(path: Path) -> list[dict[str, str]]:
    with path.open(newline="", encoding="ascii") as handle:
        return list(csv.DictReader(handle))


def _find_named_file(load_dir: Path, name: str) -> Path | None:
    direct = load_dir / name
    if direct.is_file():
        return direct
    candidates = sorted(
        path for path in load_dir.rglob("*") if path.is_file() and path.name == name
    )
    return candidates[0] if candidates else None


def _infer_bm(path: Path, row: Mapping[str, Any]) -> str | None:
    value = str(row.get("bm", "")).strip().lower()
    if value in BMS or SWEEP_CASE_RE.fullmatch(value):
        return value
    stem = path.stem.lower()
    if stem in BMS or SWEEP_CASE_RE.fullmatch(stem):
        return stem
    for bm in sorted(BMS, key=len, reverse=True):
        if stem in {f"{bm}-summary", f"{bm}_summary"}:
            return bm
    return None


def find_summary_files(load_dir: Path) -> list[Path]:
    """Find the single BM-level summary used by across-load plots."""

    path = _find_named_file(load_dir, BM_SUMMARY_NAME)
    return [] if path is None else [path]


def _coerce_load(row: Mapping[str, Any], load_dir: Path) -> float | None:
    for key in ("load", "load_percent", "target_load", "target_load_percent"):
        value = row.get(key, "")
        if value in (None, ""):
            continue
        try:
            return float(str(value).strip().removesuffix("%"))
        except ValueError:
            continue
    return parse_load_value(load_dir.name)


def merge_summary_rows(data_dir: Path, bms: Sequence[str] | None = None) -> list[dict[str, Any]]:
    """Read each load's ``bm-summary.csv`` without writing a merged CSV."""

    selected = set(BMS if bms is None else bms)
    merged: list[dict[str, Any]] = []
    for load_dir in discover_load_dirs(data_dir):
        load_value = parse_load_value(load_dir.name)
        for path in find_summary_files(load_dir):
            for index, source in enumerate(read_csv_rows(path)):
                row: dict[str, Any] = dict(source)
                bm = _infer_bm(path, row)
                if bm not in selected:
                    continue
                row["bm"] = bm
                if row.get("load", "") in (None, "") and load_value is not None:
                    row["load"] = load_value
                if row.get("load_percent", "") in (None, "") and load_value is not None:
                    row["load_percent"] = load_value
                row["load_value"] = _coerce_load(row, load_dir)
                row.setdefault("load_label", load_dir.name)
                row.setdefault("run_name", f"{load_dir.name}-{bm}-{index}")
                merged.append(row)

    def sort_key(row: Mapping[str, Any]) -> tuple[str, float, str, str]:
        try:
            load = float(row.get("load_value", math.inf))
        except (TypeError, ValueError):
            load = math.inf
        return (
            str(row.get("bm", "")),
            load,
            str(row.get("load_label", "")),
            str(row.get("run_name", "")),
        )

    return sorted(merged, key=sort_key)


def _metric_present(row: Mapping[str, Any], metric: str) -> bool:
    value = row.get(metric, "")
    if value in (None, ""):
        return False
    try:
        float(value)
    except (TypeError, ValueError):
        return False
    return True


def _normalize_plot_rows(rows: Sequence[Mapping[str, Any]]) -> list[dict[str, Any]]:
    normalized: list[dict[str, Any]] = []
    for row in rows:
        copied = dict(row)
        copied["bm"] = str(copied.get("bm", "")).lower()
        try:
            copied["load"] = float(copied.get("load_value", copied.get("load", 0.0)))
        except (TypeError, ValueError):
            copied["load"] = 0.0
        copied.setdefault("kind", "")
        normalized.append(copied)
    return normalized


def _metric_task(task: Mapping[str, Any]) -> str:
    """Render one metric in a worker process."""

    import plot_traffic_matrix_summary as common

    output = Path(task["output"])
    rows = _normalize_plot_rows(task["rows"])
    output.parent.mkdir(parents=True, exist_ok=True)
    factor_order = task.get("factor_order")
    if factor_order is not None:
        plotted = ablation_plot_groups.plot_incremental_stacked_metric(
            rows,
            str(task["metric"]),
            output,
            str(task["title"]),
            str(task["ylabel"]),
            tuple(str(factor) for factor in factor_order),
            float(task.get("scale", 1.0)),
            str(task.get("scenario", DEFAULT_SCENARIO)),
        )
        if not plotted:
            raise ValueError(
                f"no complete per-load ablation path for {task['metric']!r} "
                f"and order {tuple(factor_order)!r}"
            )
        return str(output)
    common.plot_metric(
        rows,
        str(task["metric"]),
        output,
        str(task["title"]),
        str(task["ylabel"]),
        str(task.get("scenario", DEFAULT_SCENARIO)),
        float(task.get("scale", 1.0)),
    )
    return str(output)


def _safe_component(value: str) -> str:
    cleaned = re.sub(r"[^A-Za-z0-9._-]+", "-", str(value).strip())
    return cleaned.strip("-") or "unknown"


def _flow_rows(path: Path, bms: Sequence[str]) -> dict[str, list[tuple[float, float]]]:
    rows = read_csv_rows(path)
    if not rows:
        return {}
    size_key = next(
        (key for key in ("flow_size_bytes", "flow_size", "size_bytes", "size") if key in rows[0]),
        None,
    )
    if size_key is None:
        raise ValueError(f"missing flow-size column in {path}")
    cdf_key = next(
        (key for key in ("cdf_percent", "cdf", "percent") if key in rows[0]),
        None,
    )
    grouped: dict[str, list[tuple[float, float]]] = {}
    for row in rows:
        bm = str(row.get("bm", "")).strip().lower()
        if bm and bm not in bms:
            continue
        try:
            size = float(row[size_key])
            cdf = (
                float(row[cdf_key])
                if cdf_key is not None and row.get(cdf_key, "") != ""
                else math.nan
            )
        except (KeyError, TypeError, ValueError):
            continue
        grouped.setdefault(bm or "", []).append((size, cdf))
    for values in grouped.values():
        values.sort(key=lambda item: (item[0], item[1]))
        if any(math.isnan(cdf) for _, cdf in values):
            values[:] = [
                (size, 100.0 * index / len(values))
                for index, (size, _) in enumerate(values, start=1)
            ]
    return {key: values for key, values in sorted(grouped.items()) if values}


def _save_figure(figure: Any, output: Path, dpi: int = 300) -> None:
    output.parent.mkdir(parents=True, exist_ok=True)
    try:
        figure.savefig(output, dpi=dpi)
        figure.savefig(output.with_suffix(".pdf"))
    finally:
        # Every worker may render many epochs; release each figure before the
        # next one is built so a single load cannot exhaust the pyplot cache.
        try:
            import matplotlib.pyplot as plt

            plt.close(figure)
        except (ImportError, RuntimeError):
            # A test double or a non-pyplot figure can still be released by
            # clearing its artists; this path is only a defensive fallback.
            clear = getattr(figure, "clear", None)
            if clear is not None:
                clear()


def _flow_size_task(task: Mapping[str, Any]) -> str | None:
    path = Path(task["input"])
    curves = _flow_rows(path, task["bms"])
    if not curves:
        return None
    import matplotlib

    matplotlib.use("Agg")
    import matplotlib.pyplot as plt
    import plot_traffic_matrix_summary as common

    figure, axis = plt.subplots()
    for index, (bm, values) in enumerate(curves.items()):
        x = [value for value, _ in values]
        y = [value for _, value in values]
        if bm:
            axis.step(x, y, where="post", label=bm, **common.get_bm_plot_args(bm))
        else:
            axis.step(x, y, where="post", label="traffic matrix", color="#1d4ed8")
    axis.set_title(f"Traffic Matrix Flow Size CDF ({task['load']})")
    axis.set_xlabel("Flow Size (B)")
    axis.set_ylabel("CDF (%)")
    axis.set_ylim(0.0, 100.0)
    axis.grid(True, alpha=0.3)
    if len(curves) > 1 or next(iter(curves), ""):
        axis.legend(loc="best")
    figure.tight_layout()
    output = Path(task["output"])
    _save_figure(figure, output)
    return str(output)


def _drop_rate_by_bm_task(task: Mapping[str, Any]) -> str | None:
    """Render all loads as drop-rate lines over the selected BMs."""

    requested = tuple(str(bm).lower() for bm in task["bms"])
    load_specs = list(task.get("loads", ()))
    # Keep the worker tolerant of the old one-load task shape.  This is useful
    # for callers embedding the tool, while the stage coordinator below always
    # submits one task containing all available loads.
    if not load_specs and task.get("input"):
        load_specs = [{"input": task["input"], "load": task.get("load", "")}]

    def load_sort_key(spec: Mapping[str, Any]) -> tuple[float, str]:
        label = str(spec.get("load", ""))
        value = spec.get("load_value")
        try:
            numeric = float(value)
        except (TypeError, ValueError):
            numeric = parse_load_value(label)
        return (math.inf if numeric is None else numeric, label)

    curves: list[tuple[str, list[int], list[float]]] = []
    for spec in sorted(load_specs, key=load_sort_key):
        path = Path(str(spec["input"]))
        values_by_bm: dict[str, list[float]] = {}
        for row in read_csv_rows(path):
            bm = _infer_bm(path, row)
            if bm not in requested:
                continue
            try:
                drop_rate = float(row.get("drop_rate", ""))
            except (TypeError, ValueError):
                continue
            if math.isfinite(drop_rate):
                # Summary data stores drop_rate as a fraction; this plot
                # presents the result in the percentage units used by its
                # y-axis.
                values_by_bm.setdefault(bm, []).append(100.0 * drop_rate)

        values = {
            bm: sum(rates) / len(rates)
            for bm, rates in values_by_bm.items()
            if rates
        }
        if not values:
            continue
        x_values = [index for index, bm in enumerate(requested) if bm in values]
        rates = [values[requested[index]] for index in x_values]
        label = str(spec.get("load", "")).strip() or path.parent.name
        curves.append((label, x_values, rates))

    if not curves:
        return None

    import matplotlib

    matplotlib.use("Agg")
    import matplotlib.pyplot as plt

    figure, axis = plt.subplots(figsize=(max(12.0, 0.7 * len(requested)), 7.0))
    color_map = plt.get_cmap("viridis")
    markers = ("o", "s", "^", "D", "v", "P", "X", "*", "<", ">")
    denominator = max(1, len(curves) - 1)
    for index, (label, x_values, rates) in enumerate(curves):
        color = color_map(index / denominator)
        axis.plot(
            x_values,
            rates,
            color=color,
            linewidth=1.5,
            marker=markers[index % len(markers)],
            markersize=6,
            markerfacecolor=color,
            markeredgecolor=color,
            label=label,
        )
    axis.set_xticks(list(range(len(requested))), labels=list(requested), rotation=45, ha="right")
    axis.set_ylabel("Drop Rate (%)")
    axis.set_xlabel("Buffer manager")
    axis.set_title("Traffic Matrix Drop Rate by BM and Load")
    axis.set_ylim(bottom=0.0)
    axis.grid(axis="y", alpha=0.25)
    axis.legend(title="Load", loc="best")
    figure.tight_layout()
    output = Path(task["output"])
    _save_figure(figure, output)
    return str(output)


def _column(row: Mapping[str, Any], names: Sequence[str], default: str = "") -> str:
    for name in names:
        value = row.get(name, "")
        if value not in (None, ""):
            return str(value)
    return default


def _epoch_sort_key(epoch: str) -> tuple[int, float, str]:
    try:
        return (0, float(epoch), epoch)
    except ValueError:
        return (1, math.inf, epoch)


def _matrix_slices(path: Path) -> dict[tuple[str, str], list[dict[str, Any]]]:
    """Read long-form matrix rows grouped by variant and epoch."""

    rows = read_csv_rows(path)
    if not rows:
        return {}
    source_names = ("src_port", "src", "source", "source_port")
    destination_names = ("dst_port", "dst", "destination", "destination_port")
    demand_names = ("demand_bytes", "demand", "value", "bytes")
    if not any(name in rows[0] for name in source_names + destination_names + demand_names):
        raise ValueError(f"matrix CSV lacks source/destination/demand columns: {path}")
    grouped: dict[tuple[str, str], list[dict[str, Any]]] = {}
    for row in rows:
        try:
            source = int(float(_column(row, source_names)))
            destination = int(float(_column(row, destination_names)))
            demand = float(_column(row, demand_names))
        except (TypeError, ValueError):
            continue
        if source < 0 or destination < 0 or not math.isfinite(demand):
            continue
        variant = _column(row, ("variant", "mode", "matrix_variant", "bm"), "converted")
        epoch = _column(row, ("epoch", "epoch_index", "epoch_id", "part"), "aggregate")
        key = (variant.strip() or "converted", epoch.strip() or "aggregate")
        grouped.setdefault(key, []).append(
            {"src": source, "dst": destination, "demand": demand}
        )
    return grouped


def _build_matrix(rows: Sequence[Mapping[str, Any]]) -> list[list[float]]:
    if not rows:
        return []
    size = 1 + max(max(int(row["src"]), int(row["dst"])) for row in rows)
    matrix = [[0.0 for _ in range(size)] for _ in range(size)]
    for row in rows:
        matrix[int(row["src"])][int(row["dst"])] += float(row["demand"])
    return matrix


def _plot_matrix(plt: Any, matrix: list[list[float]], output: Path, title: str) -> bool:
    if not matrix:
        return False
    import numpy as np
    from matplotlib.colors import PowerNorm

    array = np.asarray(matrix, dtype=float)
    total = float(array.sum())
    if total <= 0.0:
        return False
    shares = array * 100.0 / total
    positive = shares[shares > 0.0]
    if positive.size == 0:
        return False
    figure, axis = plt.subplots(figsize=(8, 7), constrained_layout=True)
    vmax = max(float(np.percentile(positive, 99.0)), float(positive.max()))
    image = axis.imshow(
        shares,
        cmap="Reds",
        norm=PowerNorm(gamma=0.55, vmin=0.0, vmax=vmax),
        aspect="auto",
    )
    axis.set_title(title)
    axis.set_xlabel("Destination port")
    axis.set_ylabel("Source port")
    figure.colorbar(image, ax=axis, label="OD demand share (% of total)")
    _save_figure(figure, output, dpi=180)
    return True


def _hotspot_values(matrix: list[list[float]]) -> list[tuple[int, float]]:
    if not matrix:
        return []
    size = len(matrix)
    return [
        (destination, sum(matrix[source][destination] for source in range(size)))
        for destination in range(size)
    ]


def _plot_hotspot(
    plt: Any,
    matrix: list[list[float]],
    rows: Sequence[Mapping[str, Any]],
    output: Path,
    title: str,
) -> bool:
    values: list[tuple[int, float]] = []
    rate = None
    if rows:
        for row in rows:
            try:
                port = int(float(row.get("port_index", row.get("port", ""))))
                load = float(row.get("egress_load_percent", row.get("load_percent", "")))
            except (TypeError, ValueError):
                continue
            values.append((port, load))
            if rate is None:
                try:
                    rate = float(row.get("port_egress_rate_gbps", ""))
                except (TypeError, ValueError):
                    pass
    if not values:
        ingress = _hotspot_values(matrix)
        total = sum(value for _, value in ingress)
        if total <= 0.0:
            return False
        values = [(port, 100.0 * value / total) for port, value in ingress]
    values.sort(key=lambda item: item[0])
    ports = [port for port, _ in values]
    loads = [load for _, load in values]
    figure, axis = plt.subplots(figsize=(11, 6), constrained_layout=True)
    axis.bar(ports, loads, color="#3b82f6", width=0.8, label="Offered ingress load")
    axis.plot(ports, loads, color="#1d4ed8", linewidth=1.2)
    if rate is not None:
        axis.axhline(
            100.0,
            color="#dc2626",
            linestyle="--",
            linewidth=1.2,
            label="Port egress capacity",
        )
    axis.set_title(title)
    axis.set_xlabel("Destination port")
    axis.set_ylabel("Offered ingress load (% of port egress rate)")
    if ports:
        axis.set_xlim(min(ports) - 0.75, max(ports) + 0.75)
    axis.set_ylim(bottom=0.0)
    axis.grid(axis="y", alpha=0.25)
    axis.legend(loc="best")
    _save_figure(figure, output, dpi=180)
    return True


def _hotspot_rows_for(
    path: Path | None,
    variant: str,
    epoch: str,
) -> list[dict[str, str]]:
    if path is None:
        return []
    rows = read_csv_rows(path)
    selected: list[dict[str, str]] = []
    for row in rows:
        row_variant = _column(row, ("variant", "mode", "matrix_variant", "bm"), "converted")
        row_epoch = _column(row, ("epoch", "epoch_index", "epoch_id", "part"), "aggregate")
        if row_variant not in {variant, "", "converted" if variant == "converted" else variant}:
            continue
        if row_epoch not in {epoch, "", "aggregate" if epoch == "aggregate" else epoch}:
            continue
        selected.append(row)
    return selected


def _heatmap_task(task: Mapping[str, Any]) -> list[str]:
    """Render one load, keeping every epoch inside this serial worker."""

    matrix_path = Path(task["matrix"]) if task.get("matrix") else None
    hotspot_path = Path(task["hotspot"]) if task.get("hotspot") else None
    slices = _matrix_slices(matrix_path) if matrix_path is not None else {}
    if not slices and hotspot_path is None:
        return []
    import matplotlib

    matplotlib.use("Agg")
    import matplotlib.pyplot as plt

    output_dir = Path(task["output"])
    output_dir.mkdir(parents=True, exist_ok=True)
    variants = sorted({variant for variant, _ in slices}) or ["converted"]
    written: list[str] = []
    for variant in variants:
        epoch_keys = sorted(
            [key for key in slices if key[0] == variant],
            key=lambda key: _epoch_sort_key(key[1]),
        )
        matrices = [_build_matrix(slices[key]) for key in epoch_keys]
        if matrices:
            variant_suffix = "" if len(variants) == 1 else f"-{_safe_component(variant)}"
            base_title = f"Traffic Matrix Demand ({task['load']}, {variant})"
            if len(epoch_keys) == 1:
                matrix = matrices[0]
                heatmap = output_dir / f"traffic-demand-heatmap{variant_suffix}.png"
                if _plot_matrix(plt, matrix, heatmap, base_title):
                    written.extend((str(heatmap), str(heatmap.with_suffix(".pdf"))))
                hotspot = output_dir / f"hotspot-share-distribution{variant_suffix}.png"
                hotspot_rows = _hotspot_rows_for(hotspot_path, variant, "aggregate")
                if _plot_hotspot(plt, matrix, hotspot_rows, hotspot, base_title):
                    written.extend((str(hotspot), str(hotspot.with_suffix(".pdf"))))
                continue

            for (key_variant, epoch), matrix in zip(epoch_keys, matrices):
                del key_variant
                epoch_component = _safe_component(epoch)
                if not epoch_component.lower().startswith("epoch-"):
                    epoch_component = f"epoch-{epoch_component}"
                epoch_suffix = f"{variant_suffix}-{epoch_component}"
                epoch_title = f"Traffic Matrix Demand ({task['load']}, {variant}, epoch {epoch})"
                epoch_heatmap = output_dir / f"traffic-demand-heatmap{epoch_suffix}.png"
                if _plot_matrix(plt, matrix, epoch_heatmap, epoch_title):
                    written.extend((str(epoch_heatmap), str(epoch_heatmap.with_suffix(".pdf"))))
                epoch_hotspot = output_dir / f"hotspot-share-distribution{epoch_suffix}.png"
                epoch_rows = _hotspot_rows_for(hotspot_path, variant, epoch)
                if _plot_hotspot(plt, matrix, epoch_rows, epoch_hotspot, epoch_title):
                    written.extend((str(epoch_hotspot), str(epoch_hotspot.with_suffix(".pdf"))))
    return written


def _run_process_tasks(
    tasks: Sequence[Mapping[str, Any]], worker: Any, parallel: int
) -> list[Any]:
    if parallel <= 0:
        raise ValueError("--parallel must be positive")
    if not tasks:
        return []
    results: list[Any] = [None] * len(tasks)
    failures: list[tuple[int, str]] = []
    # ``importlib.util.module_from_spec`` is commonly used by the unit tests to
    # load a tool without registering it in ``sys.modules``.  Such functions
    # cannot be pickled by ProcessPoolExecutor; use bounded threads for that
    # embedding case while retaining isolated worker processes for normal CLI
    # execution.  The CLI path always registers ``__main__``.
    module = sys.modules.get(getattr(worker, "__module__", ""))
    executor_type = ProcessPoolExecutor
    if module is None or getattr(module, getattr(worker, "__name__", ""), None) is not worker:
        executor_type = ThreadPoolExecutor
    with executor_type(max_workers=min(parallel, len(tasks))) as executor:
        futures = {executor.submit(worker, task): index for index, task in enumerate(tasks)}
        for future in as_completed(futures):
            index = futures[future]
            try:
                results[index] = future.result()
            except Exception as error:  # noqa: BLE001 - aggregate all worker failures
                failures.append((index, f"{type(error).__name__}: {error}"))
    if failures:
        details = "; ".join(f"task[{index}] {message}" for index, message in sorted(failures))
        raise RuntimeError(f"plot worker failure(s): {details}")
    return results


def _metric_specs() -> list[dict[str, Any]]:
    return [dict(spec) for spec in SUMMARY_PLOTS]


def run_flow_size_stage(
    data_dir: Path, output_dir: Path, bms: Sequence[str], parallel: int
) -> None:
    tasks = []
    for load_dir in discover_load_dirs(data_dir):
        input_path = _find_named_file(load_dir, FLOW_CDF_NAME)
        if input_path is not None:
            tasks.append(
                {
                    "input": str(input_path),
                    "output": str(output_dir / load_dir.name / "flow-size-cdf.png"),
                    "load": load_dir.name,
                    "bms": tuple(bms),
                }
            )
    _run_process_tasks(tasks, _flow_size_task, parallel)


def run_drop_rate_by_bm_stage(
    data_dir: Path, output_dir: Path, bms: Sequence[str], parallel: int
) -> None:
    """Render one categorical drop-rate plot containing every available load."""

    loads = []
    for load_dir in discover_load_dirs(data_dir):
        input_path = _find_named_file(load_dir, BM_SUMMARY_NAME)
        if input_path is None:
            continue
        loads.append(
            {
                "input": str(input_path),
                "load": load_dir.name,
                "load_value": parse_load_value(load_dir.name),
            }
        )
    tasks = []
    if loads:
        tasks.append(
            {
                "loads": tuple(loads),
                "output": str(output_dir / "drop-rate-by-bm.png"),
                "bms": tuple(bms),
            }
        )
    _run_process_tasks(tasks, _drop_rate_by_bm_task, parallel)


def run_heatmap_stage(
    data_dir: Path, output_dir: Path, parallel: int
) -> None:
    tasks = []
    for load_dir in discover_load_dirs(data_dir):
        matrix_path = _find_named_file(load_dir, MATRIX_NAME)
        hotspot_path = _find_named_file(load_dir, HOTSPOT_NAME)
        if matrix_path is None and hotspot_path is None:
            continue
        tasks.append(
            {
                "matrix": str(matrix_path) if matrix_path is not None else None,
                "hotspot": str(hotspot_path) if hotspot_path is not None else None,
                "output": str(output_dir / load_dir.name),
                "load": load_dir.name,
            }
        )
    _run_process_tasks(tasks, _heatmap_task, parallel)


def run_across_load_stage(
    data_dir: Path,
    output_dir: Path,
    bms: Sequence[str],
    parallel: int,
    scenario: str = DEFAULT_SCENARIO,
) -> list[dict[str, Any]]:
    rows = merge_summary_rows(data_dir, bms)
    tasks = []
    for spec in _metric_specs():
        metric = str(spec["metric"])
        metric_rows = [row for row in rows if _metric_present(row, metric)]
        if not metric_rows:
            continue
        tasks.append(
            {
                "rows": metric_rows,
                "metric": metric,
                "output": str(output_dir / str(spec["output_png"])),
                "title": str(spec["title"]),
                "ylabel": str(spec["ylabel"]),
                "scale": float(spec.get("scale", 1.0)),
                "scenario": scenario,
            }
        )
    _run_process_tasks(tasks, _metric_task, parallel)
    return rows


def _validate_ablation_rows(rows: Sequence[Mapping[str, Any]]) -> None:
    ablation_plot_groups.validate_factor_cube()
    available = {str(row.get("bm", "")).lower() for row in rows}
    missing = sorted(set(ablation_plot_groups.BM_FACTOR) - available)
    if missing:
        raise ValueError(
            "ablation plots require a complete 2^3 BM cube; missing BM rows: "
            + ", ".join(missing)
        )


def run_ablation_group_stage(
    rows: Sequence[Mapping[str, Any]],
    output_dir: Path,
    parallel: int,
    scenario: str = DEFAULT_SCENARIO,
) -> None:
    """Render pairwise ablation-group tasks with bounded workers."""

    _validate_ablation_rows(rows)
    tasks: list[dict[str, Any]] = []
    pairs_by_factor = ablation_plot_groups.build_factor_pairs()
    for factor in ablation_plot_groups.FACTORS:
        for context in ablation_plot_groups.CONTEXT_BITS:
            pair = pairs_by_factor[factor][context]
            pair_rows = [row for row in rows if str(row.get("bm", "")).lower() in pair]
            pair_dir = output_dir / factor / ablation_plot_groups.pair_label(pair)
            for spec in _metric_specs():
                metric = str(spec["metric"])
                metric_rows = [row for row in pair_rows if _metric_present(row, metric)]
                if not metric_rows:
                    continue
                tasks.append(
                    {
                        "rows": metric_rows,
                        "metric": metric,
                        "output": str(pair_dir / str(spec["output_png"])),
                        "title": f"{spec['title']} ({factor}, {pair[0]} vs {pair[1]})",
                        "ylabel": str(spec["ylabel"]),
                        "scale": float(spec.get("scale", 1.0)),
                        "scenario": scenario,
                    }
                )
    _run_process_tasks(tasks, _metric_task, parallel)


def run_ablation_stacked_area_stage(
    rows: Sequence[Mapping[str, Any]],
    output_dir: Path,
    parallel: int,
    scenario: str = DEFAULT_SCENARIO,
) -> None:
    """Render the six incremental stacked-area orders with bounded workers."""

    _validate_ablation_rows(rows)
    tasks: list[dict[str, Any]] = []
    for order in ablation_plot_groups.factor_orders():
        stacked_dir = output_dir / ablation_plot_groups.order_directory_name(order)
        path = ablation_plot_groups.incremental_bm_path(order)
        path_rows = [row for row in rows if str(row.get("bm", "")).lower() in path]
        for spec in _metric_specs():
            metric = str(spec["metric"])
            metric_rows = [row for row in path_rows if _metric_present(row, metric)]
            if not metric_rows:
                continue
            tasks.append(
                {
                    "rows": metric_rows,
                    "metric": metric,
                    "output": str(stacked_dir / str(spec["output_png"])),
                    "title": str(spec["title"]),
                    "ylabel": str(spec["ylabel"]),
                    "scale": float(spec.get("scale", 1.0)),
                    "scenario": scenario,
                    "factor_order": order,
                }
            )
    _run_process_tasks(tasks, _metric_task, parallel)


run_ablation_stage = run_ablation_group_stage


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


def build_parser() -> argparse.ArgumentParser:
    parser = argparse.ArgumentParser(
        description=(
            "Render traffic-matrix summary plots from per-load CSV data "
            "without writing CSVs."
        )
    )
    parser.add_argument("stage_positional", nargs="?", choices=STAGES)
    parser.add_argument(
        "--data-dir",
        "--data-root",
        dest="data_dir",
        type=Path,
        required=True,
        help="Per-load summary-data root (one directory per load).",
    )
    parser.add_argument("--per-load-output-dir", type=Path, default=None)
    parser.add_argument("--across-load-output-dir", type=Path, default=None)
    parser.add_argument("--parallel", type=int, default=DEFAULT_PARALLEL)
    parser.add_argument(
        "--bm",
        nargs="+",
        default=None,
        help="BM names, separated by spaces or commas",
    )
    parser.add_argument("--stage", choices=STAGES, default=None)
    parser.add_argument("--flow-size-cdf", action="store_true")
    parser.add_argument(
        "--heatmap",
        "--hotspot",
        "--traffic-demand-heatmap",
        dest="heatmap",
        action="store_true",
    )
    parser.add_argument(
        "--drop-rate-by-bm",
        "--per-load-drop-rate",
        dest="drop_rate_by_bm",
        action="store_true",
        help="Render one categorical drop-rate comparison containing all loads.",
    )
    parser.add_argument("--across-load", action="store_true")
    parser.add_argument(
        "--ablation",
        "--ablation-groups",
        dest="ablation_groups",
        action="store_true",
    )
    parser.add_argument("--ablation-stacked-area", action="store_true")
    parser.add_argument("--group", default="summary")
    parser.add_argument("--scenario", default=DEFAULT_SCENARIO)
    parser.add_argument(
        "--log-level",
        choices=("DEBUG", "INFO", "WARNING", "ERROR", "CRITICAL"),
        default="INFO",
    )
    return parser


def parse_args(argv: Sequence[str] | None = None) -> argparse.Namespace:
    args = build_parser().parse_args(argv)
    args.bm_filter_explicit = args.bm is not None
    args.bms = parse_bm_filter(args.bm)
    if args.parallel <= 0:
        raise ValueError("--parallel must be positive")
    if args.per_load_output_dir is None:
        args.per_load_output_dir = args.data_dir.parent / "per-load-summary-plot"
    if args.across_load_output_dir is None:
        args.across_load_output_dir = args.data_dir.parent / "across-load-summary-plot"
    selected: list[str] = []
    if args.stage is not None:
        selected.append(args.stage)
    if args.stage_positional is not None:
        selected.append(args.stage_positional)
    if args.flow_size_cdf:
        selected.append("flow-size-cdf")
    if args.heatmap:
        selected.append("heatmap")
    if args.drop_rate_by_bm:
        selected.append("drop-rate-by-bm")
    if args.across_load:
        selected.append("across-load")
    if args.ablation_groups:
        selected.append("ablation-groups")
    if args.ablation_stacked_area:
        selected.append("ablation-stacked-area")
    args.stages = list(dict.fromkeys(selected))
    args.ablation_groups_output_dir = (
        args.across_load_output_dir.parent / "ablation-groups"
    )
    args.ablation_stacked_area_output_dir = (
        args.across_load_output_dir.parent / "stacked-area"
    )
    return args


def main(argv: Sequence[str] | None = None) -> int:
    try:
        args = parse_args(argv)
    except (ValueError, SystemExit):
        raise
    logging.basicConfig(
        level=getattr(logging, args.log_level),
        format="%(asctime)s %(levelname)s %(message)s",
        datefmt="%H:%M:%S",
    )
    if not args.data_dir.is_dir():
        LOGGER.error("data directory does not exist: %s", args.data_dir)
        return 2
    if not args.bm_filter_explicit:
        discovered_bms = discover_summary_bms(args.data_dir)
        if discovered_bms:
            args.bms = discovered_bms
    args.per_load_output_dir.mkdir(parents=True, exist_ok=True)
    args.across_load_output_dir.mkdir(parents=True, exist_ok=True)
    for load_dir in discover_load_dirs(args.data_dir):
        (args.per_load_output_dir / load_dir.name).mkdir(parents=True, exist_ok=True)
    if not args.stages:
        LOGGER.info("No summary plot stage selected")
        return 0

    for stage in args.stages:
        started = time.monotonic()
        output_by_stage = {
            "drop-rate-by-bm": args.per_load_output_dir,
            "per-load-drop-rate": args.per_load_output_dir,
            "across-load": args.across_load_output_dir,
            "ablation-groups": args.ablation_groups_output_dir,
            "ablation-stacked-area": args.ablation_stacked_area_output_dir,
        }
        output = output_by_stage.get(stage, args.per_load_output_dir)
        _stage_line(stage, "start", args.group, args.scenario, output)
        try:
            if stage == "flow-size-cdf":
                run_flow_size_stage(
                    args.data_dir, args.per_load_output_dir, args.bms, args.parallel
                )
            elif stage in {"drop-rate-by-bm", "per-load-drop-rate"}:
                run_drop_rate_by_bm_stage(
                    args.data_dir, args.per_load_output_dir, args.bms, args.parallel
                )
            elif stage == "heatmap":
                run_heatmap_stage(args.data_dir, args.per_load_output_dir, args.parallel)
            elif stage == "across-load":
                run_across_load_stage(
                    args.data_dir,
                    args.across_load_output_dir,
                    args.bms,
                    args.parallel,
                    args.scenario,
                )
            elif stage == "ablation-groups":
                rows = merge_summary_rows(args.data_dir, args.bms)
                run_ablation_group_stage(rows, output, args.parallel, args.scenario)
            elif stage == "ablation-stacked-area":
                rows = merge_summary_rows(args.data_dir, args.bms)
                run_ablation_stacked_area_stage(rows, output, args.parallel, args.scenario)
        except Exception as error:  # noqa: BLE001 - stage boundary reports a stable status
            elapsed = f"{time.monotonic() - started:.3f}"
            _stage_line(stage, "failed", args.group, args.scenario, output, elapsed)
            LOGGER.error("summary plot stage %s failed: %s", stage, error)
            return 1
        elapsed = f"{time.monotonic() - started:.3f}"
        _stage_line(stage, "done", args.group, args.scenario, output, elapsed)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
