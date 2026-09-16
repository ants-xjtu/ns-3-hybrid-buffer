#!/usr/bin/env python3

import argparse
import copy
import csv
import hashlib
import logging
import os
import re
import shutil
import sys
import xml.etree.ElementTree as ET
from collections import defaultdict
from pathlib import Path
from typing import Sequence

import matplotlib

matplotlib.use("Agg")
import matplotlib.pyplot as plt
from matplotlib.markers import CapStyle
from matplotlib.markers import JoinStyle
from matplotlib.markers import MarkerStyle


REPO_ROOT = Path(__file__).resolve().parents[3]
SCRIPT_DIR = Path(__file__).resolve().parent
if str(SCRIPT_DIR) not in sys.path:
    sys.path.insert(0, str(SCRIPT_DIR))
DEFAULT_RESULTS_ROOT = (
    REPO_ROOT
    / "results"
    / "star-sim-backbone"
    / "traffic-matrix"
)
DEFAULT_OUTPUT_DIR = DEFAULT_RESULTS_ROOT / "summary"
TEST_NAME = "star-sim-backbone-matrix"
TOPOLOGY_KINDS = ("brain", "geant22", "germany17", "germany50")
BMS = ["dt", "bbm", "occamy", "pushout", "themis", "themis-sbm-o4-i0p125", "dt-spill", "dt-bandwidth-aware", "dt-proactive", "bbm-reactive", "bbm-pushout", "bbm-bandwidth-agnostic"]
DT_VARIANT_BMS = ("dt-spill", "dt-bandwidth-aware", "dt-proactive")
BBM_VARIANT_BMS = ("bbm-reactive", "bbm-pushout", "bbm-bandwidth-agnostic")
SUMMARY_BMS = [bm for bm in BMS if bm not in DT_VARIANT_BMS + BBM_VARIANT_BMS]
BM_DIR_NAMES = {
    "dt": "DT",
    "dt-spill": "DT-SPILL",
    "dt-bandwidth-aware": "DT-BANDWIDTH-AWARE",
    "dt-proactive": "DT-PROACTIVE",
    "bbm": "BBM",
    "bbm-reactive": "BBM-Reactive",
    "bbm-pushout": "BBM-Pushout",
    "bbm-bandwidth-agnostic": "BBM-Bandwidth-Agnostic",
    "occamy": "OCCAMY",
    "pushout": "PUSHOUT",
    "themis": "THEMIS",
    "themis-sbm-o4-i0p125": "THEMIS-SBM-O4-I0P125",
}
SWEEP_CASE_RE = re.compile(
    r"^themis-sbm-o[0-9]+(?:p[0-9]+)?-i[0-9]+(?:p[0-9]+)?$",
    re.IGNORECASE,
)
THEMIS_SWEEP_CASE_ORDER = (
    "themis-sbm-o16-i1",
    "themis-sbm-o16-i0p5",
    "themis-sbm-o16-i0p25",
    "themis-sbm-o16-i0p125",
    "themis-sbm-o8-i1",
    "themis-sbm-o8-i0p5",
    "themis-sbm-o8-i0p25",
    "themis-sbm-o8-i0p125",
    "themis-sbm-o4-i1",
    "themis-sbm-o4-i0p5",
    "themis-sbm-o4-i0p25",
    "themis-sbm-o4-i0p125",
    "themis-sbm-o2-i1",
    "themis-sbm-o2-i0p5",
    "themis-sbm-o2-i0p25",
    "themis-sbm-o2-i0p125",
)
markers = (
    "o",
    "x",
    ">",
    "+",
    "*",
    "d",
    "v",
    "h",
    "<",
    "^",
    "D",
    "P",
    "8",
    "p",
    "H",
    "|",
)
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
    "#8c564b",
    "#0072b2",
    "#d55e00",
    "#009e73",
    "#00bfc4",
    "#cc79a7",
    "#4d4d4d",
    "#7f3c8d",
    "#1f77b4",
    "#ff7f0e",
    "#2ca02c",
    "#d62728",
)
markerstyles = tuple(
    {
        "marker": mstyles[index],
        "markevery": 1,
        "markersize": 15,
        "markerfacecolor": "None",
    }
    for index in range(len(markers))
)
style_fname = "paper.mplstyle"
LOGGER = logging.getLogger("traffic_matrix_summary")
BM_STYLES = {
    bm: {
        "color": colors[index],
        **copy.deepcopy(markerstyles[index]),
    }
    for index, bm in enumerate(BMS)
}
# Keep the legacy ``themis`` colour out of the sweep and give every default
# portwise case its own colour.  The final colours extend the core BM palette
# to cover all 16 current sweep cases.
THEMIS_SWEEP_STYLE_INDICES = (
    13,
    14,
    15,
    16,
    0,
    1,
    2,
    3,
    5,
    6,
    7,
    8,
    9,
    10,
    11,
    12,
)


def add_compact_legend(fig, ax) -> None:
    handles, labels = ax.get_legend_handles_labels()
    if not handles:
        fig.tight_layout(pad=1.4)
        return

    fig.canvas.draw()
    axes_bbox = ax.get_window_extent()
    for columns in range(min(3, len(handles)), 0, -1):
        legend = ax.legend(
            handles,
            labels,
            loc="best",
            ncol=columns,
            frameon=True,
            fontsize="x-small",
        )
        fig.canvas.draw()
        legend_bbox = legend.get_window_extent()
        width_ratio = legend_bbox.width / axes_bbox.width
        height_ratio = legend_bbox.height / axes_bbox.height
        if width_ratio <= 0.55 and height_ratio <= 0.50 and width_ratio * height_ratio <= 0.22:
            fig.tight_layout(pad=1.4)
            return
        legend.remove()

    for columns in range(min(3, len(handles)), 0, -1):
        legend = fig.legend(
            handles,
            labels,
            loc="lower center",
            bbox_to_anchor=(0.5, 0.01),
            ncol=columns,
            frameon=True,
            fontsize="x-small",
        )
        fig.canvas.draw()
        legend_bbox = legend.get_window_extent()
        if legend_bbox.width <= fig.bbox.width * 0.96 or columns == 1:
            fig.set_size_inches(
                fig.get_figwidth(), fig.get_figheight() + legend_bbox.height / fig.dpi + 0.2
            )
            fig.canvas.draw()
            legend_bbox = legend.get_window_extent()
            bottom = fig.transFigure.inverted().transform((0, legend_bbox.y1))[1] + 0.02
            fig.tight_layout(rect=(0, bottom, 1, 1), pad=1.4)
            return
        legend.remove()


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
    """Return a stable style for a core BM or a parameterized Themis SBM case."""

    if bm in BM_STYLES and bm not in THEMIS_SWEEP_CASE_ORDER:
        plot_args = copy.deepcopy(BM_STYLES[bm])
    else:
        if bm in THEMIS_SWEEP_CASE_ORDER:
            case_index = THEMIS_SWEEP_CASE_ORDER.index(bm)
            style_index = THEMIS_SWEEP_STYLE_INDICES[case_index]
        else:
            digest = hashlib.sha256(str(bm).encode("utf-8")).digest()
            case_index = int.from_bytes(digest[:4], "big")
            style_index = THEMIS_SWEEP_STYLE_INDICES[
                case_index % len(THEMIS_SWEEP_STYLE_INDICES)
            ]
        plot_args = {
            "color": colors[style_index],
            **copy.deepcopy(markerstyles[style_index % len(markerstyles)]),
        }
    plot_args["markevery"] = markevery
    return plot_args


def ordered_bm_names(
    rows: list[dict[str, object]], bm_order: Sequence[str] | None = None
) -> list[str]:
    """Order known BMs first and dynamically discovered case labels after them."""

    present = {str(row.get("bm", "")).lower() for row in rows}
    if bm_order is not None:
        return [str(bm).lower() for bm in bm_order if str(bm).lower() in present]
    return [bm for bm in BMS if bm in present] + sorted(present - set(BMS) - {""})


def parse_bm_filter(value: str) -> list[str]:
    requested = [item.strip().lower() for item in value.replace(",", " ").split() if item.strip()]
    invalid = [
        bm
        for bm in requested
        if bm not in BMS and not SWEEP_CASE_RE.fullmatch(bm)
    ]
    if invalid:
        raise argparse.ArgumentTypeError(
            f"invalid BM(s): {invalid}; valid options: {BMS} or a case identifier"
        )
    return list(dict.fromkeys(requested))


def parse_args() -> argparse.Namespace:
    parser = argparse.ArgumentParser(
        description=(
            "Summarize traffic-matrix backbone runs and generate overall load-vs-metric plots "
            "with all BM modes on the same figure."
        )
    )
    parser.add_argument(
        "--results-root",
        type=Path,
        default=DEFAULT_RESULTS_ROOT,
        help=(
            "Root directory containing traffic-matrix runs. Supports legacy <kind>/<BM>/load-*, "
            "<scenario>/<bm>/<rate>G-<load>%%, and "
            "<scenario>/<feature>/<bm>/<rate>G-<load>%% layouts"
        ),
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
        "--bm",
        type=parse_bm_filter,
        default=list(SUMMARY_BMS),
        help="BM list to include, comma- or space-separated. Default: non-BBM-ablation modes.",
    )
    parser.add_argument(
        "--ablation-groups",
        action="store_true",
        help="Generate controlled ablation-group plots from the collected summary rows.",
    )
    parser.add_argument(
        "--ablation-stacked-area",
        action="store_true",
        help="Generate incremental stacked-area ablation plots from the collected summary rows.",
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
        if prefix == "flow-monitor-":
            matches = sorted((run_dir / "flow-monitor").glob(f"{prefix}*.xml"))
            matches.extend(sorted(run_dir.glob(f"{prefix}*.xml")))
        else:
            matches = sorted(run_dir.glob(f"{prefix}*.csv"))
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
        lost_packets = int(flow.attrib.get("lostPackets", 0))
        if lost_packets != 0:
            flow_id = flow.attrib.get("flowId", "unknown")
            raise ValueError(
                f"FlowMonitor lostPackets must be zero: {xml_path} "
                f"(flowId={flow_id}, lostPackets={lost_packets})"
            )
        totals["tx_packets"] += int(flow.attrib.get("txPackets", 0))
        totals["rx_packets"] += int(flow.attrib.get("rxPackets", 0))
        totals["tx_bytes"] += int(flow.attrib.get("txBytes", 0))
        totals["rx_bytes"] += int(flow.attrib.get("rxBytes", 0))
        totals["xml_lost_packets"] += lost_packets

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
    filename = f"flow-monitor-{test_name}.xml"
    paths = (run_dir / "flow-monitor" / filename, run_dir / filename)
    return next((path for path in paths if path.is_file()), paths[0])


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
    bms: list[str] | None = None,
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
        "peak_total_buffered_bytes": 0,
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
        row["peak_total_buffered_bytes"] = max(
            (value for _, value in read_time_series_from_rows(tm_stats_rows, "total_buffered_bytes")),
            default=0,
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
    )
    peak_fields = (
        "peak_sram_buffered_bytes",
        "peak_dram_buffered_bytes",
        "peak_total_buffered_bytes",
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
    for field in peak_fields:
        row[field] = max(float(run_row.get(field, 0.0)) for run_row in run_rows)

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


def infer_kind_from_path(path: Path) -> str | None:
    for candidate in (path, *path.parents):
        name = candidate.name.lower()
        for kind in TOPOLOGY_KINDS:
            if kind in name:
                return kind
    return None


def add_bm_layout(
    layouts: list[tuple[str, str, Path]],
    seen: set[tuple[str, str, str]],
    kind: str,
    bm: str,
    bm_dir: Path,
) -> None:
    key = (kind, bm, str(bm_dir.resolve()))
    if key in seen or not bm_dir.is_dir():
        return
    seen.add(key)
    layouts.append((kind, bm, bm_dir))


def add_bm_layouts_under(
    layouts: list[tuple[str, str, Path]],
    seen: set[tuple[str, str, str]],
    kind: str,
    parent: Path,
) -> None:
    """Add core BM layouts and dynamically named Themis sweep cases."""

    for bm in BMS:
        add_bm_layout(layouts, seen, kind, bm, parent / bm)
        add_bm_layout(layouts, seen, kind, bm, parent / BM_DIR_NAMES[bm])
    if not parent.is_dir():
        return
    for child in sorted(path for path in parent.iterdir() if path.is_dir()):
        bm = child.name.lower()
        if SWEEP_CASE_RE.fullmatch(bm):
            add_bm_layout(layouts, seen, kind, bm, child)


def discover_bm_layouts(results_root: Path) -> list[tuple[str, str, Path]]:
    layouts: list[tuple[str, str, Path]] = []
    seen: set[tuple[str, str, str]] = set()

    # Legacy layout: <results-root>/<kind>/<BM>/load-*.
    for kind in TOPOLOGY_KINDS:
        add_bm_layouts_under(layouts, seen, kind, results_root / kind)

    # New single-scenario layout: <scenario>/<bm>/<rate>G-<load>%.
    direct_kind = infer_kind_from_path(results_root)
    if direct_kind is not None:
        add_bm_layouts_under(layouts, seen, direct_kind, results_root)

    # New run-root layouts: <run-root>/<scenario>/<bm>/<rate>G-<load>% and
    # <run-root>/<scenario>/<feature>/<bm>/<rate>G-<load>%.
    if results_root.is_dir():
        for scenario_dir in sorted(path for path in results_root.iterdir() if path.is_dir()):
            scenario_kind = infer_kind_from_path(scenario_dir)
            if scenario_kind is None:
                continue
            add_bm_layouts_under(layouts, seen, scenario_kind, scenario_dir)
            for feature_dir in sorted(path for path in scenario_dir.iterdir() if path.is_dir()):
                add_bm_layouts_under(layouts, seen, scenario_kind, feature_dir)

    return layouts


def parse_load_dir_name(name: str) -> tuple[str, float]:
    if name.startswith("load-"):
        return name.removeprefix("load-"), float(name.removeprefix("load-"))

    match = re.fullmatch(r"[0-9]+(?:\.[0-9]+)?G-([0-9]+(?:\.[0-9]+)?)%", name)
    if match is None:
        raise ValueError(f"unsupported load directory name: {name}")
    return match.group(1), float(match.group(1))


def load_dir_sort_key(path: Path) -> float:
    try:
        return parse_load_dir_name(path.name)[1]
    except ValueError:
        return float("inf")


def collect_rows(
    results_root: Path,
    test_name: str | None,
    bms: list[str] | None = None,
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

    LOGGER.info("Scanning traffic-matrix results root %s", results_root)
    bm_layouts = discover_bm_layouts(results_root)
    LOGGER.info("Discovered %d BM result directory(s)", len(bm_layouts))

    selected_bms = set(BMS if bms is None else bms)
    for kind, bm, bm_dir in bm_layouts:
        if bm not in selected_bms:
            continue
        run_dirs = sorted(
            [
                path
                for path in bm_dir.iterdir()
                if path.is_dir() and load_dir_sort_key(path) != float("inf")
            ],
            key=load_dir_sort_key,
        )
        LOGGER.info("Found %d load directory(s) for %s/%s at %s", len(run_dirs), kind, bm, bm_dir)
        for load_index, load_dir in enumerate(run_dirs, start=1):
            load_label, _ = parse_load_dir_name(load_dir.name)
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
    LOGGER.info("Collected %d traffic-matrix summary row(s)", len(rows))
    LOGGER.info("Collected %d traffic-matrix epoch summary row(s)", len(epoch_rows))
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
            "peak_total_buffered_bytes",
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


def scenario_label(rows: list[dict[str, object]]) -> str:
    """Return the topology name(s) represented by the current summary."""
    return ", ".join(sorted({str(row["kind"]) for row in rows}))


def plot_metric(
    rows: list[dict[str, object]],
    metric: str,
    output_png: Path,
    title: str,
    ylabel: str,
    scenario: str,
    scale: float = 1.0,
    bm_order: Sequence[str] | None = None,
) -> None:
    LOGGER.info("Plotting summary metric %s to %s", metric, output_png)
    plot = LinePointPlot()
    kinds = sorted({str(row["kind"]) for row in rows})
    split_by_kind = len(kinds) > 1
    plotted = False

    for kind in (kinds if split_by_kind else [None]):
        kind_rows = rows if kind is None else [row for row in rows if str(row["kind"]) == kind]
        for bm in ordered_bm_names(kind_rows, bm_order):
            bm_rows = [
                row
                for row in rows
                if row["bm"] == bm and (kind is None or str(row["kind"]) == kind)
            ]
            if not bm_rows:
                continue
            bm_rows.sort(key=lambda row: float(row["load"]))
            x = [float(row["load"]) for row in bm_rows]
            y = [float(row[metric]) * scale for row in bm_rows]
            label = bm if kind is None else f"{kind}/{bm}"
            plot.plot(
                x,
                y,
                label=label,
                **get_bm_plot_args(bm),
            )
            plotted = True

    plot.ax.set_title(f"Traffic Matrix ({scenario}) {title}")
    plot.ax.set_xlabel(r"Target Load (\%)")
    plot.ax.set_ylabel(ylabel.replace("%", r"\%"))
    plot.ax.set_xlim(18, 92)
    plot.ax.set_xticks(list(range(20, 91, 10)))
    add_compact_legend(plot.fig, plot.ax)
    plot.savefig(output_png)


def write_ablation_group_plots(
    rows: list[dict[str, object]],
    output_dir: Path,
) -> None:
    """Delegate ablation-group rendering without recollecting summary rows."""
    try:
        from ablation_plot_groups import write_ablation_group_plots as write_groups
    except ModuleNotFoundError as exc:
        if exc.name != "ablation_plot_groups":
            raise
        raise RuntimeError(
            "--ablation-groups requires examples/hybrid-buffer/tools/"
            "ablation_plot_groups.py with write_ablation_group_plots(rows, output_dir)"
        ) from exc

    scales = {
        str(spec["metric"]): float(spec.get("scale", 1.0))
        for spec in SUMMARY_PLOTS
    }

    def plot_group_metric(
        group_rows: list[dict[str, object]],
        metric: str,
        output_png: Path,
        title: str,
        ylabel: str,
    ) -> None:
        bm_pair = output_png.parent.name.replace("-vs-", " vs ")
        factor = output_png.parent.parent.name
        plot_metric(
            group_rows,
            metric,
            output_png,
            f"{title} ({factor}, {bm_pair})",
            ylabel,
            scenario_label(group_rows),
            scales.get(metric, 1.0),
        )

    write_groups(
        rows,
        output_dir.parent / "ablation-groups",
        plot_specs=SUMMARY_PLOTS,
        plot_metric=plot_group_metric,
    )


def write_ablation_stacked_area_plots(
    rows: list[dict[str, object]],
    output_dir: Path,
) -> None:
    """Render stacked-area ablation plots without recollecting summary rows."""

    from ablation_plot_groups import write_ablation_stacked_area_plots as write_stacked

    write_stacked(rows, output_dir.parent / "stacked-area", plot_specs=SUMMARY_PLOTS)



def main() -> int:
    args = parse_args()
    configure_logging(getattr(args, "log_level", "INFO"))
    LOGGER.info(
        "Starting traffic-matrix summary: results_root=%s output_dir=%s test_name=%s",
        args.results_root,
        args.output_dir,
        args.test_name,
    )
    rows, _, _ = collect_rows(args.results_root, args.test_name, args.bm)
    if not rows:
        raise ValueError(f"no matching traffic-matrix run directories found under {args.results_root}")

    output_csv = args.output_dir / "traffic-matrix-summary.csv"
    write_summary_csv(rows, output_csv, include_kind=True)

    for spec in SUMMARY_PLOTS:
        plot_metric(
            rows,
            spec["metric"],
            args.output_dir / spec["output_png"],
            spec["title"],
            spec["ylabel"],
            scenario_label(rows),
            float(spec.get("scale", 1.0)),
        )

    if args.ablation_groups:
        write_ablation_group_plots(rows, args.output_dir)
    if args.ablation_stacked_area:
        write_ablation_stacked_area_plots(rows, args.output_dir)

    LOGGER.info("Finished traffic-matrix summary for %s", args.results_root)
    print(f"Wrote summary CSV to {output_csv}")
    print(f"Wrote plots to {args.output_dir}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
