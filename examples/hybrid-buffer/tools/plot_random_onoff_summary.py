#!/usr/bin/env python3

import argparse
import copy
import csv
import logging
import os
import shutil
import xml.etree.ElementTree as ET
from collections import defaultdict
from pathlib import Path

import matplotlib

matplotlib.use("Agg")
import matplotlib.pyplot as plt
from matplotlib.markers import CapStyle
from matplotlib.markers import JoinStyle
from matplotlib.markers import MarkerStyle


REPO_ROOT = Path(__file__).resolve().parents[3]
DEFAULT_RESULTS_ROOT = (
    REPO_ROOT / "results" / "star-sim-backbone-random-onoff" / "star-sim-backbone-matrix"
)
DEFAULT_OUTPUT_DIR = DEFAULT_RESULTS_ROOT / "summary"
TEST_NAME = "star-sim-backbone-matrix"
TOPOLOGY_KINDS = ("geant22", "germany50")
BMS = ["dt-evict", "bbm", "occamy", "pushout", "themis"]
BM_DIR_NAMES = {
    "dt-evict": "DT-EVICT",
    "bbm": "BBM",
    "occamy": "OCCAMY",
    "pushout": "PUSHOUT",
    "themis": "THEMIS",
}
markers = ("o", "x", ">", "+", "*")
mstyles = []
for marker in markers:
    mstyle = MarkerStyle(
        marker,
        joinstyle=JoinStyle.round,
        capstyle=CapStyle.round,
    )
    mstyles.append(mstyle)

colors = (
    "#a00000",
    "#00a000",
    "#5060d0",
    "#f25900",
    "#500050",
    "#ffb700",
    "#000000",
    "#808080",
)
markerstyles = (
    {
        "marker": mstyles[0],
        "markevery": 1,
        "markersize": 15,
        "markerfacecolor": "None",
    },
    {
        "marker": mstyles[1],
        "markevery": 1,
        "markerfacecolor": "None",
    },
    {
        "marker": mstyles[2],
        "markersize": 15,
        "markevery": 1,
    },
    {
        "marker": mstyles[3],
        "markevery": 1,
        "markersize": 20,
        "markerfacecolor": "None",
    },
    {
        "marker": mstyles[4],
        "markevery": 1,
        "markersize": 20,
    },
)
style_fname = "paper.mplstyle"
LOGGER = logging.getLogger("random_onoff_summary")
BM_STYLES = {
    bm: {
        "color": colors[index],
        **copy.deepcopy(markerstyles[index]),
    }
    for index, bm in enumerate(BMS)
}
USAGE_SPECS = {
    "sram": {
        "file_prefix": "tm-stats",
        "column": "sram_buffered_bytes",
        "peak_field": "peak_sram_buffered_bytes",
        "avg_field": "avg_sram_buffered_bytes",
        "label": "SRAM Buffered Bytes",
        "ylabel": "Buffered Bytes in SRAM",
        "output_stem": "sram-buffered-bytes",
    },
    "dram": {
        "file_prefix": "tm-stats",
        "column": "dram_buffered_bytes",
        "peak_field": "peak_dram_buffered_bytes",
        "avg_field": "avg_dram_buffered_bytes",
        "label": "DRAM Buffered Bytes",
        "ylabel": "Buffered Bytes in DRAM",
        "output_stem": "dram-buffered-bytes",
    },
    "wcache": {
        "file_prefix": "wcache-usage",
        "column": "allocated_wbuffer_bytes",
        "label": "WCACHE",
        "ylabel": "Allocated WCACHE Bytes",
        "avg_field": "avg_wcache_usage_bytes",
        "peak_field": "peak_wcache_bytes",
        "output_stem": "wcache-usage",
    },
}
SUMMARY_PLOTS = (
    {
        "metric": "total_dropped_pkts",
        "output_png": "drop-pkts-vs-load.png",
        "title": "Random OnOff Total Dropped Packets vs Load",
        "ylabel": "Total Dropped Packets",
    },
    {
        "metric": "total_dropped_bytes",
        "output_png": "drop-bytes-vs-load.png",
        "title": "Random OnOff Total Dropped Bytes vs Load",
        "ylabel": "Total Dropped Bytes",
    },
    {
        "metric": "drop_rate",
        "output_png": "drop-rate-vs-load.png",
        "title": "Random OnOff Drop Rate vs Load",
        "ylabel": "Drop Rate",
    },
    {
        "metric": "sram_dropped_pkts",
        "output_png": "sram-dropped-pkts-vs-load.png",
        "title": "Random OnOff SRAM Dropped Packets vs Load",
        "ylabel": "SRAM Dropped Packets",
    },
    {
        "metric": "dram_dropped_pkts",
        "output_png": "dram-dropped-pkts-vs-load.png",
        "title": "Random OnOff DRAM Dropped Packets vs Load",
        "ylabel": "DRAM Dropped Packets",
    },
    {
        "metric": "avg_sram_buffered_bytes",
        "output_png": "avg-sram-buffered-bytes-vs-load.png",
        "title": "Random OnOff Average SRAM Buffered Bytes vs Load",
        "ylabel": "Average SRAM Buffered Bytes",
    },
    {
        "metric": "avg_dram_buffered_bytes",
        "output_png": "avg-dram-buffered-bytes-vs-load.png",
        "title": "Random OnOff Average DRAM Buffered Bytes vs Load",
        "ylabel": "Average DRAM Buffered Bytes",
    },
    {
        "metric": "avg_total_buffered_bytes",
        "output_png": "avg-total-buffered-bytes-vs-load.png",
        "title": "Random OnOff Average Total Buffered Bytes vs Load",
        "ylabel": "Average Total Buffered Bytes",
    },
    {
        "metric": "avg_wcache_usage_bytes",
        "output_png": "avg-wcache-usage-bytes-vs-load.png",
        "title": "Random OnOff Average WCACHE Usage vs Load",
        "ylabel": "Average WCACHE Usage Bytes",
    },
)


class Plot(object):
    """Plot figures with the reference repository's line-and-grid style."""

    def __init__(self, nplots: int = 1) -> None:
        cur_dir = os.path.dirname(os.path.realpath(__file__))
        plt.style.use(os.path.join(cur_dir, style_fname))
        if shutil.which("latex") is None:
            matplotlib.rcParams["text.usetex"] = False
        self.fig, axes = plt.subplots(nrows=nplots, ncols=1, sharex=True)
        if nplots == 1:
            self.axes = (axes,)
        else:
            self.axes = axes
        self.ax = self.axes[0]
        self.set_ax_style()

    def set_ax_style(self) -> None:
        for ax in self.axes:
            ax.minorticks_on()
            ax.grid(
                visible=True,
                axis="both",
                which="major",
                ls=(0, (0.5, 1.5)),
                linewidth=2,
                alpha=0.9,
            )
            ax.grid(
                visible=True,
                axis="both",
                which="minor",
                linestyle=(0, (0.5, 1.5)),
                linewidth=1.5,
                alpha=0.3,
            )

    def get_plot_args(self, axid: int = 0) -> dict[str, object]:
        return {"zorder": 100}

    def savefig(self, output_png: Path) -> None:
        output_png.parent.mkdir(parents=True, exist_ok=True)
        output_pdf = output_png.with_suffix(".pdf")
        self.fig.savefig(output_pdf)
        self.fig.savefig(output_png, dpi=300)
        plt.close(self.fig)


class LinePlot(Plot):
    """Plot lines with the reference repository's default style."""

    def __init__(self, nplots: int = 1) -> None:
        super().__init__(nplots)
        self.n_lines = [0] * len(self.axes)
        self.colors = copy.deepcopy(colors)

    def get_plot_args(self, axid: int = 0) -> dict[str, object]:
        plot_args = super().get_plot_args(axid)
        if self.n_lines[axid] < len(self.colors):
            plot_args["color"] = self.colors[self.n_lines[axid]]
        return plot_args

    def plot(self, x: list[float], y: list[float], axid: int = 0, **kwargs: object):
        plot_args = self.get_plot_args(axid)
        plot_args.update(kwargs)
        lines = self.axes[axid].plot(x, y, **plot_args)
        self.n_lines[axid] += 1
        if "label" in plot_args:
            self.axes[axid].legend(loc="best")
        return lines


class LinePointPlot(LinePlot):
    """Plot data with line points, mirroring the reference repository."""

    def __init__(self, nplots: int = 1) -> None:
        super().__init__(nplots)
        self.markerstyles = copy.deepcopy(markerstyles)

    def get_plot_args(self, axid: int = 0) -> dict[str, object]:
        plot_args = super().get_plot_args(axid)
        if self.n_lines[axid] < len(self.markerstyles):
            plot_args.update(self.markerstyles[self.n_lines[axid]])
        return plot_args


def get_bm_plot_args(bm: str, markevery: int = 1) -> dict[str, object]:
    plot_args = copy.deepcopy(BM_STYLES[bm])
    plot_args["markevery"] = markevery
    return plot_args


def parse_args() -> argparse.Namespace:
    parser = argparse.ArgumentParser(
        description=(
            "Summarize random-onoff backbone runs and generate per-kind load-vs-metric plots "
            "with all BM modes on the same figure."
        )
    )
    parser.add_argument(
        "--results-root",
        type=Path,
        default=DEFAULT_RESULTS_ROOT,
        help="Root directory containing <kind>/<BM>/load-<value> results",
    )
    parser.add_argument(
        "--output-dir",
        type=Path,
        default=DEFAULT_OUTPUT_DIR,
        help="Directory for summary CSVs and plots",
    )
    parser.add_argument(
        "--test-name",
        default=None,
        help="Scenario test name. Defaults to auto-detect per run directory.",
    )
    parser.add_argument(
        "--log-level",
        default="INFO",
        choices=("DEBUG", "INFO", "WARNING", "ERROR"),
        help="Logging verbosity for progress reporting.",
    )
    return parser.parse_args()


def configure_logging(level_name: str) -> None:
    logging.basicConfig(
        level=getattr(logging, level_name),
        format="%(asctime)s %(levelname)s %(message)s",
        datefmt="%H:%M:%S",
    )


def infer_test_name(run_dir: Path, explicit_test_name: str | None) -> str:
    if explicit_test_name is not None:
        return explicit_test_name

    for prefix in ["flow-monitor-", "tm-stats-", "wcache-usage-"]:
        matches = sorted(run_dir.glob(f"{prefix}*.xml")) if prefix == "flow-monitor-" else sorted(
            run_dir.glob(f"{prefix}*.csv")
        )
        if matches:
            return matches[0].stem.removeprefix(prefix)

    raise ValueError(f"unable to infer test name from {run_dir}")


def summarize_flow_monitor(xml_path: Path) -> dict[str, int | float]:
    root = ET.parse(xml_path).getroot()
    flow_stats = root.find("FlowStats")
    if flow_stats is None:
        raise ValueError(f"FlowStats section missing in {xml_path}")

    totals = {
        "tx_packets": 0,
        "rx_packets": 0,
        "tx_bytes": 0,
        "rx_bytes": 0,
        "xml_lost_packets": 0,
    }
    for flow in flow_stats:
        totals["tx_packets"] += int(flow.attrib.get("txPackets", 0))
        totals["rx_packets"] += int(flow.attrib.get("rxPackets", 0))
        totals["tx_bytes"] += int(flow.attrib.get("txBytes", 0))
        totals["rx_bytes"] += int(flow.attrib.get("rxBytes", 0))
        totals["xml_lost_packets"] += int(flow.attrib.get("lostPackets", 0))

    totals["total_dropped_pkts"] = totals["tx_packets"] - totals["rx_packets"]
    totals["total_dropped_bytes"] = totals["tx_bytes"] - totals["rx_bytes"]
    if totals["total_dropped_pkts"] < 0 or totals["total_dropped_bytes"] < 0:
        raise ValueError(f"flow-monitor totals are inconsistent: {xml_path}")

    totals["delivery_ratio"] = (
        totals["rx_packets"] / totals["tx_packets"] if totals["tx_packets"] else 0.0
    )
    totals["drop_rate"] = (
        totals["total_dropped_pkts"] / totals["tx_packets"] if totals["tx_packets"] else 0.0
    )
    return totals


def read_csv_rows(csv_path: Path) -> list[dict[str, str]]:
    with csv_path.open(newline="", encoding="ascii") as handle:
        reader = csv.DictReader(handle)
        return list(reader)


def read_time_series_from_rows(
    rows: list[dict[str, str]],
    value_key: str,
) -> list[tuple[float, int]]:
    return [(float(row["time"]), int(float(row[value_key]))) for row in rows]


def read_last_counter(rows: list[dict[str, str]], value_key: str) -> int:
    if not rows:
        return 0
    return int(float(rows[-1].get(value_key, 0)))


def compute_average(series: list[tuple[float, int]]) -> float:
    if not series:
        return 0.0
    return sum(value for _, value in series) / len(series)


def compute_average_from_rows(rows: list[dict[str, str]], value_key: str) -> float:
    return compute_average(read_time_series_from_rows(rows, value_key))


def build_usage_path(run_dir: Path, test_name: str, usage_key: str) -> Path:
    prefix = USAGE_SPECS[usage_key]["file_prefix"]
    suffix = "csv"
    return run_dir / f"{prefix}-{test_name}.{suffix}"


def build_flow_monitor_path(run_dir: Path, test_name: str) -> Path:
    return run_dir / f"flow-monitor-{test_name}.xml"


def read_case_status(run_dir: Path) -> str:
    status_path = run_dir / "case.status"
    if not status_path.is_file():
        return ""
    return status_path.read_text(encoding="ascii").strip()


def read_sampled_epochs(run_dir: Path) -> list[str]:
    epochs_path = run_dir / "input-epochs.txt"
    if not epochs_path.is_file():
        return []
    return [line.strip() for line in epochs_path.read_text(encoding="ascii").splitlines() if line.strip()]


def read_selected_epochs_manifest(load_dir: Path) -> list[str]:
    selected_path = load_dir / "selected-epochs.txt"
    if not selected_path.is_file():
        return []
    return [line.strip() for line in selected_path.read_text(encoding="ascii").splitlines() if line.strip()]


def read_input_matrix_source(run_dir: Path) -> str:
    source_path = run_dir / "input-matrix-source.txt"
    if not source_path.is_file():
        return ""
    source_value = source_path.read_text(encoding="ascii").strip()
    if not source_value:
        return ""
    return Path(source_value).name


def epoch_label_for_run(run_dir: Path) -> str:
    source_name = read_input_matrix_source(run_dir)
    if source_name:
        return Path(source_name).stem
    return run_dir.name


def discover_run_dirs(load_dir: Path) -> list[Path]:
    direct_status = read_case_status(load_dir)
    if direct_status:
        return [load_dir]
    return sorted(
        [
            path
            for path in load_dir.iterdir()
            if path.is_dir() and read_case_status(path)
        ],
        key=lambda path: path.name,
    )


def aggregate_usage_series(
    series_list: list[list[tuple[float, int]]],
) -> list[tuple[float, float]]:
    if not series_list:
        return []
    if len(series_list) == 1:
        return list(series_list[0])

    values_by_time: dict[float, list[int]] = defaultdict(list)
    for series in series_list:
        for time_value, value in series:
            values_by_time[time_value].append(value)

    return [
        (time_value, sum(values) / len(values))
        for time_value, values in sorted(values_by_time.items())
    ]


def kind_scenario_usage_factory():
    return {
        usage_key: {}
        for usage_key in USAGE_SPECS
    }


def summarize_single_run(
    kind: str,
    bm: str,
    load_label: str,
    run_dir: Path,
    test_name: str | None,
) -> tuple[dict[str, object], dict[str, list[tuple[float, int]]]] | None:
    run_test_name = infer_test_name(run_dir, test_name)
    sampled_epochs = read_sampled_epochs(run_dir)

    tm_stats_rows: list[dict[str, str]] = []
    tm_stats_path = run_dir / f"tm-stats-{run_test_name}.csv"
    if tm_stats_path.is_file():
        tm_stats_rows = read_csv_rows(tm_stats_path)

    flow_monitor_path = build_flow_monitor_path(run_dir, run_test_name)
    if flow_monitor_path.is_file():
        flow_totals = summarize_flow_monitor(flow_monitor_path)
    else:
        if not tm_stats_rows:
            LOGGER.warning(
                "Skipping %s: missing both flow-monitor XML and tm-stats CSV",
                run_dir,
            )
            return None
        LOGGER.warning(
            "Flow-monitor XML missing for %s; falling back to tm-stats drop counters",
            run_dir,
        )
        flow_totals = {
            "tx_packets": 0,
            "rx_packets": 0,
            "tx_bytes": 0,
            "rx_bytes": 0,
            "xml_lost_packets": 0,
            "total_dropped_pkts": read_last_counter(tm_stats_rows, "total_dropped_pkts"),
            "total_dropped_bytes": read_last_counter(tm_stats_rows, "total_dropped_bytes"),
            "delivery_ratio": 0.0,
            "drop_rate": 0.0,
        }

    row: dict[str, object] = {
        "kind": kind,
        "bm": bm,
        "load": float(load_label),
        "load_label": load_label,
        "epoch_label": epoch_label_for_run(run_dir),
        "sampled_epoch_count": len(sampled_epochs),
        "sampled_epochs": " ".join(sampled_epochs),
        "input_matrix_source": read_input_matrix_source(run_dir),
        **flow_totals,
        "sram_dropped_pkts": 0,
        "dram_dropped_pkts": 0,
        "peak_wcache_bytes": 0,
        "peak_sram_buffered_bytes": 0,
        "peak_dram_buffered_bytes": 0,
        "avg_sram_buffered_bytes": 0.0,
        "avg_dram_buffered_bytes": 0.0,
        "avg_total_buffered_bytes": 0.0,
        "avg_wcache_usage_bytes": 0.0,
    }
    if tm_stats_rows:
        row["sram_dropped_pkts"] = read_last_counter(tm_stats_rows, "sram_dropped_pkts")
        row["dram_dropped_pkts"] = read_last_counter(tm_stats_rows, "dram_dropped_pkts")
        row["avg_total_buffered_bytes"] = compute_average_from_rows(
            tm_stats_rows,
            "total_buffered_bytes",
        )

    usage_series: dict[str, list[tuple[float, int]]] = {}
    for usage_key, spec in USAGE_SPECS.items():
        usage_path = build_usage_path(run_dir, run_test_name, usage_key)
        if not usage_path.is_file():
            continue
        source_rows = tm_stats_rows if spec["file_prefix"] == "tm-stats" else read_csv_rows(usage_path)
        series = read_time_series_from_rows(source_rows, spec["column"])
        if not series:
            continue
        usage_series[usage_key] = series
        if "peak_field" in spec:
            row[spec["peak_field"]] = max(value for _, value in series)
        if "avg_field" in spec:
            row[spec["avg_field"]] = compute_average(series)

    return row, usage_series


def aggregate_run_group(
    kind: str,
    bm: str,
    load_label: str,
    load_dir: Path,
    run_rows: list[dict[str, object]],
    run_usage: list[dict[str, list[tuple[float, int]]]],
) -> tuple[dict[str, object], dict[str, list[tuple[float, float]]]]:
    selected_epochs = read_selected_epochs_manifest(load_dir)
    if not selected_epochs:
        seen_epochs: set[str] = set()
        for run_row in run_rows:
            source_name = str(run_row.get("input_matrix_source", "")).strip()
            if source_name:
                seen_epochs.add(source_name)
                continue
            for epoch_name in str(run_row.get("sampled_epochs", "")).split():
                if epoch_name:
                    seen_epochs.add(epoch_name)
        selected_epochs = sorted(seen_epochs)

    average_fields = (
        "tx_packets",
        "rx_packets",
        "tx_bytes",
        "rx_bytes",
        "xml_lost_packets",
        "total_dropped_pkts",
        "total_dropped_bytes",
        "sram_dropped_pkts",
        "dram_dropped_pkts",
        "drop_rate",
        "delivery_ratio",
        "avg_sram_buffered_bytes",
        "avg_dram_buffered_bytes",
        "avg_total_buffered_bytes",
        "avg_wcache_usage_bytes",
        "peak_sram_buffered_bytes",
        "peak_dram_buffered_bytes",
        "peak_wcache_bytes",
    )

    row: dict[str, object] = {
        "kind": kind,
        "bm": bm,
        "load": float(load_label),
        "load_label": load_label,
        "epoch_label": "",
        "sampled_epoch_count": len(selected_epochs) if selected_epochs else len(run_rows),
        "sampled_epochs": " ".join(selected_epochs),
    }
    for field in average_fields:
        row[field] = sum(float(run_row[field]) for run_row in run_rows) / len(run_rows)

    aggregated_usage = {
        usage_key: aggregate_usage_series(
            [
                usage_map[usage_key]
                for usage_map in run_usage
                if usage_key in usage_map
            ]
        )
        for usage_key in USAGE_SPECS
    }
    return row, aggregated_usage


def collect_rows(
    results_root: Path,
    test_name: str | None,
) -> tuple[
    list[dict[str, object]],
    list[dict[str, object]],
    dict[str, dict[str, dict[str, dict[str, list[tuple[float, float]]]]]],
]:
    rows: list[dict[str, object]] = []
    epoch_rows: list[dict[str, object]] = []
    scenario_usage: dict[str, dict[str, dict[str, dict[str, list[tuple[float, float]]]]]] = defaultdict(
        lambda: defaultdict(kind_scenario_usage_factory)
    )

    LOGGER.info("Scanning random-onoff results root %s", results_root)
    for kind in TOPOLOGY_KINDS:
        kind_dir = results_root / kind
        if not kind_dir.is_dir():
            LOGGER.info("Skipping kind %s: directory not found at %s", kind, kind_dir)
            continue

        for bm in BMS:
            bm_dir = kind_dir / BM_DIR_NAMES[bm]
            if not bm_dir.is_dir():
                LOGGER.info("Skipping BM %s for %s: directory not found at %s", bm, kind, bm_dir)
                continue

            run_dirs = sorted(
                [path for path in bm_dir.iterdir() if path.is_dir() and path.name.startswith("load-")],
                key=lambda path: float(path.name.removeprefix("load-")),
            )
            LOGGER.info("Found %d load directory(s) for %s/%s", len(run_dirs), kind, bm)
            for load_index, load_dir in enumerate(run_dirs, start=1):
                load_label = load_dir.name.removeprefix("load-")
                epoch_run_dirs = discover_run_dirs(load_dir)
                if not epoch_run_dirs:
                    LOGGER.warning("Skipping %s: no completed epoch runs found", load_dir)
                    continue

                LOGGER.info(
                    "Processing %s %s load %d/%d: %s with %d epoch run(s)",
                    kind,
                    bm,
                    load_index,
                    len(run_dirs),
                    load_dir,
                    len(epoch_run_dirs),
                )

                load_rows: list[dict[str, object]] = []
                load_usage_maps: list[dict[str, list[tuple[float, int]]]] = []
                for epoch_index, run_dir in enumerate(epoch_run_dirs, start=1):
                    status = read_case_status(run_dir)
                    if status != "OK":
                        LOGGER.warning(
                            "Skipping %s: case.status=%r (expected 'OK')",
                            run_dir,
                            status,
                        )
                        continue

                    LOGGER.info(
                        "Processing %s %s epoch %d/%d: %s",
                        kind,
                        bm,
                        epoch_index,
                        len(epoch_run_dirs),
                        run_dir,
                    )
                    run_summary = summarize_single_run(kind, bm, load_label, run_dir, test_name)
                    if run_summary is None:
                        continue
                    run_row, usage_map = run_summary
                    epoch_rows.append(run_row)
                    load_rows.append(run_row)
                    load_usage_maps.append(usage_map)

                if not load_rows:
                    LOGGER.warning("Skipping %s: no usable epoch runs found", load_dir)
                    continue

                row, aggregated_usage = aggregate_run_group(
                    kind,
                    bm,
                    load_label,
                    load_dir,
                    load_rows,
                    load_usage_maps,
                )
                rows.append(row)
                for usage_key, series in aggregated_usage.items():
                    if series:
                        scenario_usage[kind][load_label][usage_key][bm] = series
                LOGGER.info(
                    "Finished %s %s load=%s: total_drop_pkts=%s sram_drop_pkts=%s dram_drop_pkts=%s",
                    kind,
                    bm,
                    load_label,
                    row["total_dropped_pkts"],
                    row["sram_dropped_pkts"],
                    row["dram_dropped_pkts"],
                )

    rows.sort(key=lambda row: (str(row["kind"]), str(row["bm"]), float(row["load"])))
    epoch_rows.sort(
        key=lambda row: (
            str(row["kind"]),
            str(row["bm"]),
            float(row["load"]),
            str(row.get("epoch_label", "")),
        )
    )
    LOGGER.info("Collected %d random-onoff summary row(s)", len(rows))
    LOGGER.info("Collected %d random-onoff epoch summary row(s)", len(epoch_rows))
    return rows, epoch_rows, {
        kind: dict(load_map)
        for kind, load_map in sorted(scenario_usage.items())
    }


def write_summary_csv(rows: list[dict[str, object]], output_csv: Path, include_kind: bool) -> None:
    output_csv.parent.mkdir(parents=True, exist_ok=True)
    LOGGER.info("Writing summary CSV to %s", output_csv)
    fieldnames = []
    if include_kind:
        fieldnames.append("kind")
    fieldnames.extend(
        [
            "bm",
            "load",
            "epoch_label",
            "sampled_epoch_count",
            "sampled_epochs",
            "tx_packets",
            "rx_packets",
            "total_dropped_pkts",
            "sram_dropped_pkts",
            "dram_dropped_pkts",
            "drop_rate",
            "delivery_ratio",
            "tx_bytes",
            "rx_bytes",
            "total_dropped_bytes",
            "xml_lost_packets",
            "avg_sram_buffered_bytes",
            "avg_dram_buffered_bytes",
            "avg_total_buffered_bytes",
            "avg_wcache_usage_bytes",
            "peak_sram_buffered_bytes",
            "peak_dram_buffered_bytes",
            "peak_wcache_bytes",
        ]
    )
    with output_csv.open("w", newline="", encoding="ascii") as handle:
        writer = csv.DictWriter(
            handle,
            fieldnames=fieldnames,
            extrasaction="ignore",
        )
        writer.writeheader()
        writer.writerows(rows)


def plot_metric(rows: list[dict[str, object]], metric: str, output_png: Path, title: str, ylabel: str) -> None:
    LOGGER.info("Plotting summary metric %s to %s", metric, output_png)
    plot = LinePointPlot()
    for bm in BMS:
        bm_rows = [row for row in rows if row["bm"] == bm]
        if not bm_rows:
            continue
        x = [float(row["load"]) for row in bm_rows]
        y = [float(row[metric]) for row in bm_rows]
        plot.plot(
            x,
            y,
            label=bm,
            **get_bm_plot_args(bm),
        )

    plot.ax.set_title(title)
    plot.ax.set_xlabel("Target Load")
    plot.ax.set_ylabel(ylabel)
    plot.ax.legend(loc="best")
    plot.savefig(output_png)


def write_usage_csv(
    kind: str,
    load_label: str,
    usage_key: str,
    usage_by_bm: dict[str, list[tuple[float, int]]],
    output_csv: Path,
) -> None:
    output_csv.parent.mkdir(parents=True, exist_ok=True)
    LOGGER.info(
        "Writing scenario usage CSV for %s kind=%s load=%s to %s",
        usage_key,
        kind,
        load_label,
        output_csv,
    )
    with output_csv.open("w", newline="", encoding="ascii") as handle:
        writer = csv.DictWriter(handle, fieldnames=["kind", "load", "bm", "time", "value"])
        writer.writeheader()
        for bm in BMS:
            for time_value, value in usage_by_bm.get(bm, []):
                writer.writerow(
                    {
                        "kind": kind,
                        "load": load_label,
                        "bm": bm,
                        "time": time_value,
                        "value": value,
                    }
                )


def plot_usage_by_scenario(
    kind: str,
    load_label: str,
    usage_key: str,
    usage_by_bm: dict[str, list[tuple[float, int]]],
    output_png: Path,
) -> None:
    spec = USAGE_SPECS[usage_key]
    LOGGER.info(
        "Plotting scenario usage for %s kind=%s load=%s to %s",
        usage_key,
        kind,
        load_label,
        output_png,
    )
    plot = LinePointPlot()
    for bm in BMS:
        series = usage_by_bm.get(bm)
        if not series:
            continue
        x = [time_value for time_value, _ in series]
        y = [value for _, value in series]
        plot.plot(
            x,
            y,
            label=bm,
            linewidth=1.5,
            **get_bm_plot_args(bm, markevery=max(1, len(x) // 20)),
        )

    plot.ax.set_title(f"Random OnOff {spec['label']} vs Time ({kind}, load={load_label})")
    plot.ax.set_xlabel("Time (s)")
    plot.ax.set_ylabel(spec["ylabel"])
    plot.ax.legend(loc="best")
    plot.savefig(output_png)


def write_scenario_usage_outputs(
    kind: str,
    scenario_usage: dict[str, dict[str, dict[str, list[tuple[float, int]]]]],
    output_dir: Path,
) -> None:
    scenario_dir = output_dir / "scenario-usage"
    LOGGER.info("Writing per-scenario usage outputs under %s", scenario_dir)
    for load_label, usage_map in sorted(scenario_usage.items(), key=lambda item: float(item[0])):
        for usage_key, usage_by_bm in usage_map.items():
            if not usage_by_bm:
                LOGGER.info("Skipping %s for %s load=%s: no data", usage_key, kind, load_label)
                continue
            write_usage_csv(
                kind,
                load_label,
                usage_key,
                usage_by_bm,
                scenario_dir / f"load-{load_label}-{USAGE_SPECS[usage_key]['output_stem']}-by-bm.csv",
            )
            plot_usage_by_scenario(
                kind,
                load_label,
                usage_key,
                usage_by_bm,
                scenario_dir / f"load-{load_label}-{USAGE_SPECS[usage_key]['output_stem']}-by-bm.png",
            )


def write_kind_outputs(
    kind: str,
    rows: list[dict[str, object]],
    epoch_rows: list[dict[str, object]],
    scenario_usage: dict[str, dict[str, dict[str, list[tuple[float, int]]]]],
    kind_output_dir: Path,
) -> None:
    kind_output_dir.mkdir(parents=True, exist_ok=True)
    output_csv = kind_output_dir / "random-onoff-summary.csv"
    epoch_output_csv = kind_output_dir / "random-onoff-epoch-summary.csv"
    write_summary_csv(rows, output_csv, include_kind=False)
    write_summary_csv(epoch_rows, epoch_output_csv, include_kind=False)
    LOGGER.info(
        "Skipping per-load scenario usage plots for %s; keeping only summary outputs",
        kind,
    )

    for spec in SUMMARY_PLOTS:
        plot_metric(
            rows,
            spec["metric"],
            kind_output_dir / spec["output_png"],
            f"{spec['title']} ({kind})",
            spec["ylabel"],
        )


def main() -> int:
    args = parse_args()
    configure_logging(getattr(args, "log_level", "INFO"))
    LOGGER.info(
        "Starting random-onoff summary: results_root=%s output_dir=%s test_name=%s",
        args.results_root,
        args.output_dir,
        args.test_name,
    )
    rows, epoch_rows, scenario_usage = collect_rows(args.results_root, args.test_name)
    if not rows:
        raise ValueError(f"no matching random-onoff run directories found under {args.results_root}")

    output_csv = args.output_dir / "random-onoff-summary.csv"
    epoch_output_csv = args.output_dir / "random-onoff-epoch-summary.csv"
    write_summary_csv(rows, output_csv, include_kind=True)
    write_summary_csv(epoch_rows, epoch_output_csv, include_kind=True)

    for kind in TOPOLOGY_KINDS:
        kind_rows = [row for row in rows if row["kind"] == kind]
        kind_epoch_rows = [row for row in epoch_rows if row["kind"] == kind]
        if not kind_rows:
            continue
        write_kind_outputs(
            kind,
            kind_rows,
            kind_epoch_rows,
            scenario_usage.get(kind, {}),
            args.output_dir / kind,
        )

    LOGGER.info("Finished random-onoff summary for %s", args.results_root)
    print(f"Wrote summary CSV to {output_csv}")
    print(f"Wrote plots to {args.output_dir}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
