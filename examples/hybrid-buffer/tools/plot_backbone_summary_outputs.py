#!/usr/bin/env python3
"""Render MAWI and SNDlib backbone summary outputs from per-load data.

The simulation pipeline can collect the expensive per-load summaries once and
leave this entry point with only plotting work.  The parent process discovers
inputs and emits stage messages; every matplotlib operation runs in a worker
process so pyplot state is never shared between plot jobs.

The input directory is the unified output of the backbone summary processor::

    data-dir/<load>/bm-summary.csv
    data-dir/<load>/flow-size-cdf.csv
    data-dir/<load>/traffic-demand-matrix.csv
    data-dir/<load>/hotspot-share-distribution.csv
    data-dir/<load>/congested-voq-timeseries.csv
    data-dir/<load>/buffer-usage-timeseries.csv

Only aggregate per-load CSVs are read.  The tool never writes CSV files.

The two workloads share the summary schema.  MAWI uses a simple demand matrix,
while SNDlib may add ``epoch`` and ``variant`` columns to its matrix and
hotspot tables.  The latter are treated as optional dimensions and produce one
plot for each available slice.
"""

from __future__ import annotations

import argparse
import csv
import logging
import math
import re
import sys
import time
from concurrent.futures import ProcessPoolExecutor
from pathlib import Path
from typing import Any, Mapping, Sequence


SCRIPT_DIR = Path(__file__).resolve().parent
if str(SCRIPT_DIR) not in sys.path:
    sys.path.insert(0, str(SCRIPT_DIR))

LOGGER = logging.getLogger("plot_backbone_summary_outputs")

# Use the same BM ordering, styles and metrics for regular and ablation plots.
import plot_pcap_trace_drop_summary as common  # noqa: E402


SUMMARY_PLOTS = common.SUMMARY_PLOTS
USAGE_OUTPUT_STEMS = {name: spec["output_stem"] for name, spec in common.USAGE_SPECS.items()}
canonical_bm_name = common.canonical_bm_name
FLOW_CDF_NAME = "flow-size-cdf.csv"
MATRIX_NAME = "traffic-demand-matrix.csv"
HOTSPOT_NAME = "hotspot-share-distribution.csv"
CONGESTED_NAME = "congested-voq-timeseries.csv"
USAGE_NAME = "buffer-usage-timeseries.csv"
LOAD_RE = re.compile(r"(?P<load>[0-9]+(?:\.[0-9]+)?)%")
RATE_LOAD_RE = re.compile(
    r"(?P<rate>[0-9]+(?:\.[0-9]+)?)G-(?P<load>[0-9]+(?:\.[0-9]+)?)%",
    re.IGNORECASE,
)


def parse_bm_filter(value: str | Sequence[str], group: str | None = None) -> list[str]:
    try:
        return common.parse_bm_filter(value, group=group)
    except argparse.ArgumentTypeError as error:
        raise ValueError(str(error)) from error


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


def discover_summary_bms(data_dir: Path) -> list[str]:
    """Discover every BM present in the unified per-load summaries."""

    discovered: set[str] = set()
    for load_dir in discover_load_dirs(data_dir):
        summary = load_dir / "bm-summary.csv"
        if not summary.is_file():
            continue
        try:
            with summary.open(newline="", encoding="ascii") as handle:
                for row in csv.DictReader(handle):
                    bm = canonical_bm_name(str(row.get("bm", "")))
                    if bm:
                        discovered.add(bm)
        except (OSError, csv.Error, UnicodeError):
            continue
    return common.plot_bm_order(discovered)


def read_csv_rows(path: Path) -> list[dict[str, str]]:
    with path.open(newline="", encoding="ascii") as handle:
        return list(csv.DictReader(handle))


def find_summary_files(load_dir: Path) -> list[Path]:
    """Ignore per-epoch and per-VOQ summaries when plotting algorithm metrics."""

    summary = load_dir / "bm-summary.csv"
    return [summary] if summary.is_file() else []


def offered_rate_gbps(load_dir: Path) -> float:
    """Read the offered rate from the BM summary or the SNDlib load label."""

    rate, load = parse_rate_and_load(load_dir.name)
    for path in find_summary_files(load_dir):
        with path.open(newline="", encoding="ascii") as handle:
            row = next(csv.DictReader(handle), {})
        if row.get("gbps"):
            return float(row["gbps"])
        if row.get("link_gbps"):
            rate = float(row["link_gbps"])
    return rate * load / 100.0 if rate is not None and load is not None else 0.0


def _flow_rows(path: Path, bms: Sequence[str]) -> dict[str, list[tuple[float, float]]]:
    """Read either a single CDF or a BM-labelled collection of CDF rows."""

    rows = read_csv_rows(path)
    if not rows:
        return {}
    size_key = next(
        (key for key in ("flow_size_bytes", "flow_size", "size_bytes", "size") if key in rows[0]),
        None,
    )
    if size_key is None:
        return {}
    cdf_key = next(
        (key for key in ("cdf_percent", "cdf", "percent") if key in rows[0]),
        None,
    )
    selected = set(bms) if bms else None
    grouped: dict[str, list[tuple[float, float]]] = {}
    for row in rows:
        bm = canonical_bm_name(str(row.get("bm", "")))
        if bm and selected is not None and bm not in selected:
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
        grouped.setdefault(bm, []).append((size, cdf))
    for values in grouped.values():
        values.sort(key=lambda item: (item[0], item[1]))
        if any(math.isnan(cdf) for _, cdf in values):
            values[:] = [
                (size, 100.0 * index / len(values))
                for index, (size, _) in enumerate(values, start=1)
            ]
    return {key: values for key, values in sorted(grouped.items()) if values}


def collect_usage(load_dir: Path, bms: Sequence[str]) -> dict[str, dict[str, list[tuple[float, float]]]]:
    """Collect aggregate buffer usage rows grouped by usage key and BM."""

    selected_bms = set(bms)
    usage: dict[str, dict[str, list[tuple[float, float]]]] = {
        key: {} for key in USAGE_OUTPUT_STEMS
    }
    path = load_dir / USAGE_NAME
    if not path.is_file():
        return usage
    try:
        with path.open(newline="", encoding="ascii") as handle:
            reader = csv.DictReader(handle)
            for row in reader:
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
    except (OSError, csv.Error, UnicodeError):
        return usage

    for usage_key in usage:
        for bm, series in usage[usage_key].items():
            series.sort(key=lambda item: (item[0], item[1]))
    return usage


def collect_congested(
    load_dir: Path, bms: Sequence[str]
) -> dict[str, list[tuple[float, float]]]:
    """Keep fractional VOQ counts when several epochs were averaged."""

    selected_bms = set(bms)
    collected: dict[str, list[tuple[float, float]]] = {}
    path = load_dir / CONGESTED_NAME
    if path.is_file():
        for row in read_csv_rows(path):
            bm = canonical_bm_name(row["bm"])
            if bm in selected_bms:
                point = (float(row["time"]), float(row["congested_voq_count"]))
                collected.setdefault(bm, []).append(point)
    for series in collected.values():
        series.sort(key=lambda item: item[0])
    return collected


def merge_summary_rows(data_dir: Path, bms: Sequence[str]) -> list[dict[str, Any]]:
    """Read all per-load BM summaries without writing a merged CSV."""

    selected_bms = set(bms)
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
                bm = canonical_bm_name(row.get("bm", ""))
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


def _save_figure(figure: Any, output: Path, dpi: int = 300) -> None:
    output.parent.mkdir(parents=True, exist_ok=True)
    try:
        figure.savefig(output, dpi=dpi)
        figure.savefig(output.with_suffix(".pdf"))
    finally:
        try:
            import matplotlib.pyplot as plt

            plt.close(figure)
        except (ImportError, RuntimeError):
            clear = getattr(figure, "clear", None)
            if clear is not None:
                clear()


def _flow_size_task(task: Mapping[str, Any]) -> str | None:
    path = Path(task["input_path"])
    output = Path(task["output"])
    curves = _flow_rows(path, task["bms"])
    if not curves:
        return None
    import matplotlib

    matplotlib.use("Agg")
    import matplotlib.pyplot as plt

    figure, axis = plt.subplots()
    for bm, values in curves.items():
        x = [value for value, _ in values]
        y = [value for _, value in values]
        if bm:
            axis.step(x, y, where="post", label=bm, **common.get_bm_plot_args(bm))
        else:
            axis.step(x, y, where="post", label="traffic trace", color="#1d4ed8")
    axis.set_title(f"Backbone Flow Size CDF ({task['load']})")
    axis.set_xlabel("Flow Size (B)")
    axis.set_ylabel("CDF (%)")
    axis.set_ylim(0.0, 100.0)
    axis.grid(True, alpha=0.3)
    if len(curves) > 1 or next(iter(curves), ""):
        axis.legend(loc="best")
    figure.tight_layout()
    _save_figure(figure, output)
    return str(output)


def _column(row: Mapping[str, Any], names: Sequence[str], default: str = "") -> str:
    for name in names:
        value = row.get(name, "")
        if value not in (None, ""):
            return str(value)
    return default


def _safe_component(value: str) -> str:
    cleaned = re.sub(r"[^A-Za-z0-9._-]+", "-", str(value).strip())
    return cleaned.strip("-") or "unknown"


def _epoch_sort_key(epoch: str) -> tuple[int, float, str]:
    try:
        return (0, float(epoch), epoch)
    except ValueError:
        return (1, math.inf, epoch)


def _matrix_slices(path: Path) -> dict[tuple[str, str], list[dict[str, Any]]]:
    """Read simple or epoch/variant long-form demand matrices."""

    rows = read_csv_rows(path)
    if not rows:
        return {}
    source_names = ("src_port", "src", "source", "source_port")
    destination_names = ("dst_port", "dst", "destination", "destination_port")
    demand_names = ("demand_bytes", "demand", "value", "bytes")
    if not any(name in rows[0] for name in source_names + destination_names + demand_names):
        return {}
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
        grouped.setdefault(key, []).append({"src": source, "dst": destination, "demand": demand})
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
    vmax = float(positive.max())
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


def _hotspot_rows_for(path: Path | None, variant: str, epoch: str) -> list[dict[str, str]]:
    if path is None:
        return []
    try:
        rows = read_csv_rows(path)
    except (OSError, csv.Error, UnicodeError):
        return []
    selected: list[dict[str, str]] = []
    for row in rows:
        row_variant = _column(row, ("variant", "mode", "matrix_variant", "bm"), "converted")
        row_epoch = _column(row, ("epoch", "epoch_index", "epoch_id", "part"), "aggregate")
        if row_variant != variant:
            continue
        if row_epoch != epoch:
            continue
        selected.append(row)
    return selected


def _plot_hotspot(
    plt: Any,
    matrix: list[list[float]],
    rows: Sequence[Mapping[str, Any]],
    output: Path,
    title: str,
) -> bool:
    values: list[tuple[int, float]] = []
    if rows:
        for row in rows:
            try:
                port = int(float(row.get("port_index", row.get("port", ""))))
                load = float(row.get("egress_load_percent", row.get("load_percent", "")))
            except (TypeError, ValueError):
                continue
            values.append((port, load))
    using_hotspot_load = bool(values)
    if not values:
        if not matrix:
            return False
        ingress = [
            (destination, sum(matrix[source][destination] for source in range(len(matrix))))
            for destination in range(len(matrix))
        ]
        total = sum(value for _, value in ingress)
        if total <= 0.0:
            return False
        values = [(port, 100.0 * value / total) for port, value in ingress]
    values.sort(key=lambda item: item[0])
    ports = [port for port, _ in values]
    loads = [load for _, load in values]
    figure, axis = plt.subplots(figsize=(11, 6), constrained_layout=True)
    label = "Offered ingress load" if using_hotspot_load else "Ingress demand share"
    axis.bar(ports, loads, color="#3b82f6", width=0.8, label=label)
    axis.plot(ports, loads, color="#1d4ed8", linewidth=1.2)
    if using_hotspot_load:
        axis.axhline(100.0, color="#dc2626", linestyle="--", linewidth=1.2, label="Port egress capacity")
    axis.set_title(title)
    axis.set_xlabel("Destination port")
    axis.set_ylabel(
        "Offered ingress load (% of port egress rate)"
        if using_hotspot_load
        else "Ingress demand share (%)"
    )
    if ports:
        axis.set_xlim(min(ports) - 0.75, max(ports) + 0.75)
    axis.set_ylim(bottom=0.0)
    axis.grid(axis="y", alpha=0.25)
    axis.legend(loc="best")
    _save_figure(figure, output, dpi=180)
    return True


def _heatmap_task(task: Mapping[str, Any]) -> list[str] | None:
    matrix_path = Path(task["matrix_path"])
    hotspot_path = Path(task["hotspot_path"]) if task.get("hotspot_path") else None
    slices = _matrix_slices(matrix_path)
    if not slices:
        return None
    import matplotlib

    matplotlib.use("Agg")
    import matplotlib.pyplot as plt

    output_dir = Path(task["output"])
    output_dir.mkdir(parents=True, exist_ok=True)
    variants = sorted({variant for variant, _ in slices})
    written: list[str] = []
    for variant in variants:
        epoch_keys = sorted(
            [key for key in slices if key[0] == variant],
            key=lambda key: _epoch_sort_key(key[1]),
        )
        variant_suffix = "" if len(variants) == 1 else f"-{_safe_component(variant)}"
        for _, epoch in epoch_keys:
            matrix = _build_matrix(slices[(variant, epoch)])
            title = f"Backbone traffic demand ({task['load']}, {variant})"
            if len(epoch_keys) > 1:
                epoch_component = _safe_component(epoch)
                if not epoch_component.lower().startswith("epoch-"):
                    epoch_component = f"epoch-{epoch_component}"
                suffix = f"{variant_suffix}-{epoch_component}"
                title = f"{title}, epoch {epoch}"
            else:
                suffix = variant_suffix
            heatmap = output_dir / f"traffic-demand-heatmap{suffix}.png"
            if _plot_matrix(plt, matrix, heatmap, title):
                written.extend((str(heatmap), str(heatmap.with_suffix(".pdf"))))
            hotspot = output_dir / f"hotspot-share-distribution{suffix}.png"
            hotspot_rows = _hotspot_rows_for(hotspot_path, variant, epoch)
            if not hotspot_rows and len(epoch_keys) == 1:
                hotspot_rows = _hotspot_rows_for(hotspot_path, variant, "aggregate")
            if _plot_hotspot(plt, matrix, hotspot_rows, hotspot, title):
                written.extend((str(hotspot), str(hotspot.with_suffix(".pdf"))))
    return written or None


def _congested_task(task: Mapping[str, Any]) -> str | None:

    series_by_bm = {
        common.canonical_bm_name(str(bm)): series
        for bm, series in task["series"].items()
    }
    if not series_by_bm:
        return None

    output = Path(task["output"])
    output.parent.mkdir(parents=True, exist_ok=True)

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
    plot.ax.set_title(f"Backbone - Congested VOQs over Time ({task['load']})")
    plot.ax.set_xlabel("Time (s)")
    plot.ax.set_ylabel("Congested VOQ count")
    plot.ax.set_ylim(bottom=0)
    common.add_compact_legend(plot.fig, plot.ax)
    plot.savefig(output)
    return str(output)


def _usage_task(task: Mapping[str, Any]) -> list[str]:
    outputs: list[str] = []

    usage = collect_usage(Path(task["load_dir"]), task["bms"])
    for usage_key, usage_by_bm in usage.items():
        if not usage_by_bm:
            continue
        output = Path(task["output_dir"]) / f"{USAGE_OUTPUT_STEMS[usage_key]}-by-bm.png"
        common.plot_usage_by_scenario(
            float(task.get("gbps", 0.0)), usage_key, usage_by_bm, output
        )
        outputs.append(str(output))
    return outputs


def _metric_task(task: Mapping[str, Any]) -> str:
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


    values_by_load = task["values_by_load"]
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
    axis.set_title("Backbone - Drop rate by BM")
    axis.set_xlabel("Buffer management mode")
    axis.set_ylabel("Drop rate (%)")
    axis.set_xticks(positions)
    axis.set_xticklabels(bms, rotation=45, ha="right")
    axis.set_ylim(bottom=0.0)
    axis.grid(axis="y", alpha=0.25)
    axis.legend(title="Load", loc="best")
    figure.tight_layout()
    _save_figure(figure, output, dpi=180)
    return str(output)


def _ablation_comparison_task(task: Mapping[str, Any]) -> list[str]:
    import ablation_plot_groups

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


def run_flow_size_stage(data_dir: Path, output_dir: Path, bms: Sequence[str], parallel: int) -> None:
    tasks = [
        {
            "input_path": load / FLOW_CDF_NAME,
            "output": output_dir / load.name / "flow-size-cdf.png",
            "load": load.name,
            "bms": bms,
        }
        for load in discover_load_dirs(data_dir)
        if (load / FLOW_CDF_NAME).is_file()
    ]
    _run_process_tasks(tasks, _flow_size_task, parallel)


def run_heatmap_stage(data_dir: Path, output_dir: Path, bms: Sequence[str], parallel: int) -> None:
    tasks = [
        {
            "matrix_path": load / MATRIX_NAME,
            "hotspot_path": load / HOTSPOT_NAME,
            "output": output_dir / load.name,
            "load": load.name,
        }
        for load in discover_load_dirs(data_dir)
        if (load / MATRIX_NAME).is_file()
    ]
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
    # Only send paths to workers. A full load may contain millions of samples.
    tasks = [
        {
            "load_dir": load,
            "bms": bms,
            "output_dir": output_dir / load.name,
            "gbps": offered_rate_gbps(load),
        }
        for load in discover_load_dirs(data_dir)
        if (load / USAGE_NAME).is_file()
    ]
    _run_process_tasks(tasks, _usage_task, parallel)


def collect_drop_rates(load_dir: Path, bms: Sequence[str]) -> dict[str, float]:
    """Read one drop-rate value per selected BM from a per-load summary."""

    selected_bms = set(bms)
    values: dict[str, float] = {}
    for path in find_summary_files(load_dir):
        try:
            rows = read_csv_rows(path)
        except (OSError, csv.Error, UnicodeError):
            continue
        for row in rows:
            bm = canonical_bm_name(row.get("bm", ""))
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
    for spec in SUMMARY_PLOTS:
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


STAGES = (
    "flow-size-cdf",
    "heatmap",
    "drop-rate-by-bm",
    "across-load",
    "congested-voq",
    "buffer-usage",
    "ablation-comparisons",
)


def build_parser() -> argparse.ArgumentParser:
    """Build the single MAWI/SNDlib plotting command line."""

    parser = argparse.ArgumentParser(
        description="Render MAWI and SNDlib backbone summary plots without writing CSV files."
    )
    parser.add_argument("--data-dir", type=Path, required=True)
    parser.add_argument("--image-root", type=Path, required=True)
    parser.add_argument("--parallel", type=int, default=2)
    parser.add_argument(
        "--bm",
        default=None,
        help="Comma- or space-separated BM filter. Omit to discover all BMs.",
    )
    parser.add_argument("--group", default="summary")
    parser.add_argument("--scenario", default="backbone")
    parser.add_argument("--stage", choices=STAGES, required=True)
    return parser


def main(argv: Sequence[str] | None = None) -> int:
    parser = build_parser()
    args = parser.parse_args(argv)
    if args.parallel <= 0:
        parser.error("--parallel must be positive")
    if not args.data_dir.is_dir():
        parser.error(f"data directory does not exist: {args.data_dir}")
    if args.bm is None:
        bms = discover_summary_bms(args.data_dir)
    else:
        try:
            bms = parse_bm_filter(args.bm, group=args.group)
        except ValueError as error:
            parser.error(str(error))
    if not bms and args.stage not in {"flow-size-cdf", "heatmap"}:
        parser.error(f"no BM rows found in {args.data_dir}")

    per_load = args.image_root / "per-load"
    across_load = args.image_root / "across-load"
    ablation = args.image_root / "ablation-comparisons"
    stage = args.stage
    if stage in {"flow-size-cdf", "heatmap", "congested-voq", "buffer-usage"}:
        output = per_load
        function = {
            "flow-size-cdf": run_flow_size_stage,
            "heatmap": run_heatmap_stage,
            "congested-voq": run_congested_stage,
            "buffer-usage": run_buffer_stage,
        }[stage]
        output.mkdir(parents=True, exist_ok=True)
        for load_dir in discover_load_dirs(args.data_dir):
            (output / load_dir.name).mkdir(parents=True, exist_ok=True)
    elif stage in {"drop-rate-by-bm", "across-load"}:
        output = across_load
        function = run_drop_rate_stage if stage == "drop-rate-by-bm" else run_across_load_stage
        output.mkdir(parents=True, exist_ok=True)
    else:
        output = ablation
        function = None
        output.mkdir(parents=True, exist_ok=True)

    started_at = time.monotonic()
    _stage_line(stage, "start", args.group, args.scenario, output)
    try:
        if stage == "ablation-comparisons":
            run_ablation_comparison_stage(merge_summary_rows(args.data_dir, bms), output, args.parallel)
        else:
            function(args.data_dir, output, bms, args.parallel)
    except Exception as error:  # noqa: BLE001 - report a stable stage failure
        elapsed_s = f"{time.monotonic() - started_at:.3f}"
        _stage_line(stage, "failed", args.group, args.scenario, output, elapsed_s)
        LOGGER.error("summary plot stage %s failed: %s", stage, error)
        return 1
    elapsed_s = f"{time.monotonic() - started_at:.3f}"
    _stage_line(stage, "done", args.group, args.scenario, output, elapsed_s)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
