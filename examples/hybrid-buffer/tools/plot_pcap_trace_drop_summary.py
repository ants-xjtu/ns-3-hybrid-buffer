#!/usr/bin/env python3

import argparse
import copy
import csv
import logging
import os
import re
import sys
import xml.etree.ElementTree as ET
from collections import defaultdict
from pathlib import Path
from typing import NamedTuple, Sequence

SCRIPT_DIR = Path(__file__).resolve().parent
if str(SCRIPT_DIR) not in sys.path:
    sys.path.insert(0, str(SCRIPT_DIR))

import matplotlib

matplotlib.use("Agg")
import matplotlib.pyplot as plt
from matplotlib.markers import CapStyle
from matplotlib.markers import JoinStyle
from matplotlib.markers import MarkerStyle

REPO_ROOT = Path(__file__).resolve().parents[3]
DEFAULT_RESULTS_ROOT = (
    REPO_ROOT
    / "results"
    / "star-sim-backbone"
    / "pcap-trace"
    / "star-sim-backbone-trace-topologyBackBoneStar128x50G-default"
)
DEFAULT_OUTPUT_DIR = DEFAULT_RESULTS_ROOT / "summary"
TEST_NAME = "star-sim-backbone-trace"
# Core BM labels are kept separate from the parameterized Themis-SBM result
# labels below.
BMS = ["dt", "bbm", "occamy", "pushout", "themis", "dt-sram", "dt-spill", "dt-bandwidth-aware", "dt-proactive", "bbm-reactive", "bbm-pushout", "bbm-bandwidth-agnostic"]
# These are result labels for the PCAP Themis sweep, not additional core BMs.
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
DT_VARIANT_BMS = ("dt-spill", "dt-bandwidth-aware", "dt-proactive")
BBM_VARIANT_BMS = ("bbm-reactive", "bbm-pushout", "bbm-bandwidth-agnostic")
THEMIS_VARIANT_BMS = ("themis", *THEMIS_SWEEP_CASES)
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
PLOT_GROUP_BMS = {
    "baseline": BASELINE_BMS,
    "ablation": ABLATION_BMS,
    "themis-varients": THEMIS_VARIANT_BMS,
}
# Keep the no-filter behavior aligned with the baseline view. Ordinary
# ``themis`` is also the reference algorithm in the Themis-SBM variant view.
SUMMARY_BMS = list(BASELINE_BMS)
markers = (
    "o",
    "x",
    ">",
    "+",
    "*",
    "d",
    "s",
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
    "#ffb700",
    "#0072b2",
    "#d55e00",
    "#009e73",
    "#00bfc4",
    "#cc79a7",
    "#4d4d4d",
)
# Dedicated colors keep all 16 portwise sweep cases distinguishable. Do
# not derive these from BMS: the sweep labels are result variants and should
# not inherit or collide with a core BM's color.
THEMIS_SWEEP_COLORS = (
    "#aec7e8",
    "#ffbb78",
    "#98df8a",
    "#ff9896",
    "#1f77b4",
    "#ff7f0e",
    "#2ca02c",
    "#d62728",
    "#9467bd",
    "#9c755f",
    "#e377c2",
    "#7f7f7f",
    "#bcbd22",
    "#17becf",
    "#393b79",
    "#637939",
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
LOGGER = logging.getLogger("pcap_trace_summary")
BM_STYLES = {
    bm: {
        "color": colors[index],
        **copy.deepcopy(markerstyles[index]),
    }
    for index, bm in enumerate(BMS)
}
# Keep the original marker assignment for the existing o8/o4/o2 cases while
# reserving the newly appended marker styles for the o16 group.  Colors use a
# separate index sequence because the four new colors are prepended below.
THEMIS_SWEEP_STYLE_INDICES = (
    13,
    14,
    15,
    16,
    0,
    1,
    2,
    3,
    4,
    5,
    6,
    7,
    8,
    9,
    10,
    11,
)
THEMIS_SWEEP_COLOR_INDICES = tuple(range(len(THEMIS_SWEEP_CASES)))


def canonical_bm_name(value: str) -> str:
    """Return the canonical PCAP BM/result label for *value*."""

    return str(value).strip().lower()


def is_themis_sweep_case(value: str) -> bool:
    return canonical_bm_name(value) in THEMIS_SWEEP_CASES


def plot_bm_order(values: object) -> list[str]:
    """Return stable core-BM then sweep-case order for plotting."""

    if isinstance(values, dict):
        requested = {canonical_bm_name(str(value)) for value in values}
    else:
        requested = {canonical_bm_name(str(value)) for value in values}  # type: ignore[union-attr]
    return [
        *[bm for bm in BMS if bm in requested],
        *[bm for bm in THEMIS_SWEEP_CASES if bm in requested],
    ]


def _sweep_bm_style(bm: str) -> dict[str, object]:
    case_index = list(THEMIS_SWEEP_CASES).index(bm)
    marker_index = THEMIS_SWEEP_STYLE_INDICES[case_index]
    color_index = THEMIS_SWEEP_COLOR_INDICES[case_index]
    return {
        "color": THEMIS_SWEEP_COLORS[color_index],
        **copy.deepcopy(markerstyles[marker_index % len(markerstyles)]),
    }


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

    fig.legend(
        handles,
        labels,
        loc="lower center",
        bbox_to_anchor=(0.5, 0.01),
        ncol=min(3, len(handles)),
        frameon=True,
        fontsize="x-small",
    )
    fig.tight_layout(rect=(0, 0.17, 1, 1), pad=1.4)


USAGE_SPECS = {
    "sram": {
        "source": "tm-stats",
        "column": "sram_buffered_bytes",
        "peak_field": "peak_sram_buffered_bytes",
        "avg_field": "avg_sram_buffered_bytes",
        "label": "SRAM Buffered Bytes",
        "ylabel": "Buffered bytes in SRAM (B)",
        "output_stem": "sram-buffered-bytes",
    },
    "dram": {
        "source": "tm-stats",
        "column": "dram_buffered_bytes",
        "peak_field": "peak_dram_buffered_bytes",
        "avg_field": "avg_dram_buffered_bytes",
        "label": "DRAM Buffered Bytes",
        "ylabel": "Buffered bytes in DRAM (B)",
        "output_stem": "dram-buffered-bytes",
    },
    "wcache": {
        "source": "usage",
        "subdir": "wbuffer",
        "prefix": "wcache-usage",
        "column": "allocated_wbuffer_bytes",
        "label": "WCACHE",
        "ylabel": "Allocated WCACHE bytes (B)",
        "avg_field": "avg_wcache_usage_bytes",
        "peak_field": "peak_wcache_bytes",
        "output_stem": "wcache-usage",
    },
}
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


class Plot(object):
    """Plot figures with the reference repository's line-and-grid style."""

    def __init__(self, nplots: int = 1) -> None:
        cur_dir = os.path.dirname(os.path.realpath(__file__))
        plt.style.use(os.path.join(cur_dir, style_fname))
        # Keep titles and labels literal: `%`, underscores, and line breaks
        # must render identically whether or not a LaTeX installation exists.
        # The repository style was authored for a machine with a Times font
        # and uses 25--30 point labels.  Those defaults make the standalone
        # backbone usage plots oversized and emit a font warning on hosts
        # without Times.  Keep a serif appearance with Matplotlib's bundled
        # font and use compact sizes that leave room for the y-axis label.
        matplotlib.rcParams.update(
            {
                "text.usetex": False,
                "font.family": "serif",
                "font.serif": ["DejaVu Serif"],
                "font.size": 12,
                "axes.titlesize": 13,
                "axes.labelsize": 11,
                "xtick.labelsize": 9,
                "ytick.labelsize": 9,
                "legend.fontsize": 9,
                "savefig.bbox": "tight",
                "savefig.pad_inches": 0.08,
            }
        )
        self.fig, axes = plt.subplots(nrows=nplots, ncols=1, sharex=True)
        self.fig.subplots_adjust(left=0.15, right=0.97, bottom=0.14, top=0.9)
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


def format_number(value: float) -> str:
    return f"{value:g}"


class RunScenario(NamedTuple):
    run_dir: Path
    run_name: str
    gbps: float
    segment_ms: float
    link_gbps: float | None = None
    load_percent: float | None = None
    bin_us: int | None = None
    total_us: int | None = None


DURATION_RE = r"([0-9]+(?:\.[0-9]+)?)(us|ms)"
SCENARIO_DIR_RE = re.compile(
    rf"^[0-9]+(?:\.[0-9]+)?G-{DURATION_RE}-{DURATION_RE}"
    rf"(?:-timeslice-{DURATION_RE})?(?:-aggregate)?(?:-ablation)?$",
    re.IGNORECASE,
)
DESTINATION_DIR_RE = re.compile(
    r"^(?:ip|prefix|pure-ecmp|prefix-ecmp-[0-9]+way)$", re.IGNORECASE
)


def parse_duration_us(value: str, unit: str) -> int:
    multiplier = 1 if unit.lower() == "us" else 1000
    return int(round(float(value) * multiplier))


def parse_run_scenario(
    run_dir: Path,
    expected_total_us: int,
    link_gbps: float | None = None,
    input_bin_us: int | None = None,
) -> RunScenario | None:
    detailed_match = re.match(
        rf"^([0-9]+(?:\.[0-9]+)?)G-([0-9]+(?:\.[0-9]+)?)%-{DURATION_RE}-{DURATION_RE}$",
        run_dir.name,
        re.IGNORECASE,
    )
    if detailed_match:
        link_gbps = float(detailed_match.group(1))
        load_percent = float(detailed_match.group(2))
        bin_us = parse_duration_us(detailed_match.group(3), detailed_match.group(4))
        total_us = parse_duration_us(detailed_match.group(5), detailed_match.group(6))
        if total_us != expected_total_us:
            return None
        return RunScenario(
            run_dir=run_dir,
            run_name=run_dir.name,
            gbps=link_gbps * load_percent / 100.0,
            segment_ms=total_us / 1000.0,
            link_gbps=link_gbps,
            load_percent=load_percent,
            bin_us=bin_us,
            total_us=total_us,
        )

    load_only_match = re.match(r"^([0-9]+(?:\.[0-9]+)?)%$", run_dir.name)
    if load_only_match and link_gbps is not None and input_bin_us is not None:
        load_percent = float(load_only_match.group(1))
        return RunScenario(
            run_dir=run_dir,
            run_name=run_dir.name,
            gbps=link_gbps * load_percent / 100.0,
            segment_ms=expected_total_us / 1000.0,
            link_gbps=link_gbps,
            load_percent=load_percent,
            bin_us=input_bin_us,
            total_us=expected_total_us,
        )

    new_match = re.match(
        r"^([0-9]+(?:\.[0-9]+)?)G-([0-9]+(?:\.[0-9]+)?)%-([0-9]+)ms$",
        run_dir.name,
        re.IGNORECASE,
    )
    if new_match:
        link_gbps = float(new_match.group(1))
        load_percent = float(new_match.group(2))
        segment_ms = int(new_match.group(3))
        total_us = segment_ms * 1000
        if total_us != expected_total_us:
            return None
        return RunScenario(
            run_dir=run_dir,
            run_name=run_dir.name,
            gbps=link_gbps * load_percent / 100.0,
            segment_ms=segment_ms,
            link_gbps=link_gbps,
            load_percent=load_percent,
            total_us=segment_ms * 1000,
        )

    old_match = re.match(
        r"^([0-9]+(?:\.[0-9]+)?)g-([0-9]+)ms$",
        run_dir.name,
        re.IGNORECASE,
    )
    if old_match:
        segment_ms = int(old_match.group(2))
        if segment_ms * 1000 != expected_total_us:
            return None
        return RunScenario(
            run_dir=run_dir,
            run_name=run_dir.name,
            gbps=float(old_match.group(1)),
            segment_ms=segment_ms,
            total_us=segment_ms * 1000,
        )

    return None


def iter_run_scenarios(
    bm_dir: Path,
    expected_total_us: int,
    link_gbps: float | None = None,
    input_bin_us: int | None = None,
) -> list[RunScenario]:
    scenarios = []
    for run_dir in sorted(path for path in bm_dir.iterdir() if path.is_dir()):
        scenario = parse_run_scenario(run_dir, expected_total_us, link_gbps, input_bin_us)
        if scenario is not None:
            scenarios.append(scenario)
    return sorted(scenarios, key=lambda scenario: (scenario.gbps, scenario.run_name))


def get_bm_plot_args(bm: str, markevery: int = 1) -> dict[str, object]:
    bm = canonical_bm_name(bm)
    if bm in BM_STYLES:
        plot_args = copy.deepcopy(BM_STYLES[bm])
    elif is_themis_sweep_case(bm):
        plot_args = _sweep_bm_style(bm)
    else:
        raise KeyError(f"unknown BM plot label: {bm}")
    plot_args["markevery"] = markevery
    return plot_args


def format_duration_us(duration_us: int) -> str:
    if duration_us % 1000 == 0:
        return f"{duration_us // 1000}ms"
    return f"{duration_us}us"


def format_input_bin_us(input_bin_us: int) -> str:
    return f"{input_bin_us}us"


def summary_dir_name(
    link_gbps: float,
    input_bin_us: int | None = None,
    total_us: int | None = None,
) -> str:
    name = f"summary-{format_number(link_gbps)}G"
    if input_bin_us is None or total_us is None:
        return name
    return f"{name}-{format_input_bin_us(input_bin_us)}-{format_duration_us(total_us)}"


def resolve_output_dir(
    output_dir: Path,
    link_gbps: float | None,
    input_bin_us: int | None = None,
    total_us: int | None = None,
) -> Path:
    parent = output_dir.parent
    parent_is_scenario = SCENARIO_DIR_RE.fullmatch(parent.name)
    parent_is_destination = (
        DESTINATION_DIR_RE.fullmatch(parent.name)
        and SCENARIO_DIR_RE.fullmatch(parent.parent.name)
    )
    if (
        link_gbps is None
        or output_dir.name != "summary"
        or parent_is_scenario
        or parent_is_destination
    ):
        return output_dir
    return output_dir.parent / summary_dir_name(link_gbps, input_bin_us, total_us)


def parse_bm_filter(
    value: str | list[str] | tuple[str, ...] | None,
    group: str | None = None,
) -> list[str]:
    if value is None:
        if group in PLOT_GROUP_BMS:
            return list(PLOT_GROUP_BMS[group])
        return list(SUMMARY_BMS)
    if isinstance(value, str):
        raw_values = [value]
    else:
        raw_values = list(value)
    requested = [
        part.strip()
        for raw in raw_values
        for part in raw.split(",")
        for part in part.split()
        if part.strip()
    ]
    if not requested:
        raise argparse.ArgumentTypeError("--bm must list at least one BM")
    canonical = [canonical_bm_name(bm) for bm in requested]
    invalid = [bm for bm in canonical if bm not in BMS and not is_themis_sweep_case(bm)]
    if invalid:
        valid = [*BMS, *THEMIS_SWEEP_CASES]
        raise argparse.ArgumentTypeError(f"invalid BM(s): {invalid}; valid options: {valid}")
    deduped = []
    seen = set()
    for bm in canonical:
        if bm in seen:
            continue
        seen.add(bm)
        deduped.append(bm)
    return deduped


def bm_filter_for_group(
    value: str | list[str] | tuple[str, ...] | None, group: str | None
) -> list[str]:
    """Resolve a plot group's default without filtering explicit BM values.

    Group names are view labels.  They do not carry the old comparison/sweep
    semantics and, importantly, the Themis-SBM variant view contains only its
    twelve explicit canonical cases.
    """

    return parse_bm_filter(value, group=group)


def _bm_result_dir_names(bm: str) -> tuple[str, ...]:
    """Return the only supported result directory name for a BM."""

    canonical = canonical_bm_name(bm)
    if canonical not in BMS and canonical not in THEMIS_SWEEP_CASES:
        return ()
    return (canonical,)


def find_bm_result_dir(results_root: Path, bm: str) -> Path | None:
    """Find a result directory using its canonical BM name."""

    for name in _bm_result_dir_names(bm):
        candidate = results_root / name
        if candidate.is_dir():
            return candidate
    return None


def parse_args() -> argparse.Namespace:
    parser = argparse.ArgumentParser(
        description=(
            "Summarize pcap-trace drop totals and aggregate buffer statistics across "
            "bandwidth scenarios."
        )
    )
    parser.add_argument(
        "--results-root",
        type=Path,
        default=DEFAULT_RESULTS_ROOT,
        help="Root directory containing <bm>/<link>G-<load>%-<ms>ms results",
    )
    parser.add_argument(
        "--output-dir",
        type=Path,
        default=DEFAULT_OUTPUT_DIR,
        help="Directory for summary CSVs and plots",
    )
    parser.add_argument(
        "--segment-ms",
        type=int,
        default=1,
        help="Total trace length encoded in result directory names, e.g. 1 for <link>G-<load>%-10us-1ms",
    )
    parser.add_argument(
        "--segment-us",
        type=int,
        default=None,
        help="Total trace length in microseconds. Overrides --segment-ms and supports sub-millisecond traces.",
    )
    parser.add_argument(
        "--input-bin-us",
        type=int,
        default=10,
        help="Input trace bin size used in result directory names. Default: 10",
    )
    parser.add_argument(
        "--link-gbps",
        type=float,
        default=None,
        help="Only include new-format run directories with this link rate, e.g. 100 for 100G",
    )
    parser.add_argument(
        "--bm",
        type=parse_bm_filter,
        default=None,
        help=(
            "BM list to include, comma- or space-separated. The default is "
            "the baseline group; use --group to select another group's default."
        ),
    )
    parser.add_argument(
        "--group",
        default="baseline",
        help=(
            "Named plot view (baseline, ablation, or themis-varients). The "
            "value is a label and does not restrict an explicit --bm list."
        ),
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

    for pattern, prefix in [
        ("flow-monitor/flow-monitor-*.xml", "flow-monitor-"),
        ("tm-stats-*.csv", "tm-stats-"),
        ("wbuffer/wcache-usage-*.csv", "wcache-usage-"),
        ("tm-congested-voq-*.csv", "tm-congested-voq-"),
    ]:
        matches = sorted(run_dir.glob(pattern))
        if matches:
            return matches[0].stem.removeprefix(prefix)

    raise ValueError(f"unable to infer test name from {run_dir}")


def summarize_flow_monitor(xml_path: Path) -> dict[str, int]:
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
    series = [(float(row["time"]), int(float(row[value_key]))) for row in rows]
    return series


def read_time_series(csv_path: Path, value_key: str) -> list[tuple[float, int]]:
    rows = read_csv_rows(csv_path)
    series = read_time_series_from_rows(rows, value_key)
    return series


def normalize_congested_voq_series(
    rows: list[dict[str, str]],
) -> list[tuple[float, int]]:
    values_by_time: dict[float, int] = {}
    for row in rows:
        values_by_time[float(row["time"])] = int(float(row["congested_voq_count"]))
    values_by_time.setdefault(0.0, 0)
    return sorted(values_by_time.items())


def collect_congested_voq_series(
    results_root: Path,
    expected_total_us: int,
    test_name: str | None,
    link_gbps: float | None = None,
    bms: list[str] | None = None,
    input_bin_us: int | None = None,
) -> list[dict[str, object]]:
    collected: list[dict[str, object]] = []
    selected_bms = parse_bm_filter(bms)
    for bm in selected_bms:
        bm_dir = find_bm_result_dir(results_root, bm)
        if bm_dir is None:
            continue
        scenarios = iter_run_scenarios(bm_dir, expected_total_us, link_gbps, input_bin_us)
        for scenario in scenarios:
            if link_gbps is not None and (
                scenario.link_gbps is None or abs(scenario.link_gbps - link_gbps) > 1e-9
            ):
                continue
            if input_bin_us is not None and scenario.bin_us != input_bin_us:
                continue
            run_test_name = infer_test_name(scenario.run_dir, test_name)
            trace_path = scenario.run_dir / f"tm-congested-voq-{run_test_name}.csv"
            if not trace_path.is_file():
                continue
            series = normalize_congested_voq_series(read_csv_rows(trace_path))
            if not series:
                continue
            collected.append(
                {
                    "bm": canonical_bm_name(bm),
                    "run_name": scenario.run_name,
                    "load_percent": scenario.load_percent,
                    "gbps": scenario.gbps,
                    "series": series,
                }
            )
    return collected


def group_congested_voq_series_by_load(
    collected: list[dict[str, object]],
) -> dict[float, dict[str, list[tuple[float, int]]]]:
    grouped: dict[float, dict[str, list[tuple[float, int]]]] = defaultdict(dict)
    for entry in collected:
        load_percent = entry["load_percent"]
        if load_percent is None:
            LOGGER.info("Skipping congestion trace without load metadata: %s", entry["run_name"])
            continue
        bm = canonical_bm_name(str(entry["bm"]))
        if bm not in BMS and not is_themis_sweep_case(bm):
            continue
        grouped[float(load_percent)][bm] = entry["series"]
    return dict(sorted(grouped.items()))


def write_scenario_congested_voq_outputs(
    collected: list[dict[str, object]],
    output_dir: Path,
) -> list[Path]:
    grouped = group_congested_voq_series_by_load(collected)
    if not grouped:
        LOGGER.info("Skipping scenario congested VOQ plots: no congestion traces found")
        return []

    scenario_dir = output_dir / "scenario"
    written: list[Path] = []
    for load_percent, series_by_bm in grouped.items():
        scenario_label = f"{format_number(load_percent)}% Load"

        plot = LinePlot()
        for bm in plot_bm_order(series_by_bm):
            series = series_by_bm.get(bm)
            if not series:
                continue
            x = [time_value for time_value, _ in series]
            y = [value for _, value in series]
            style = get_bm_plot_args(bm, markevery=max(1, len(x) // 20))
            plot.plot(
                x,
                y,
                label=bm,
                drawstyle="steps-post",
                linewidth=1.5,
                **style,
            )

        plot.ax.set_title(f"Backbone - Congested VOQs over Time ({scenario_label})")
        plot.ax.set_xlabel("Time (s)")
        plot.ax.set_ylabel("Congested VOQ count")
        plot.ax.set_ylim(bottom=0)
        add_compact_legend(plot.fig, plot.ax)
        scenario_output_dir = scenario_dir / f"load-{format_number(load_percent)}"
        output_png = scenario_output_dir / "congested-voq-over-time.png"
        plot.savefig(output_png)
        written.append(output_png)
        LOGGER.info("Wrote scenario congested VOQ plot to %s and PDF", output_png)
    return written


def read_last_counter(rows: list[dict[str, str]], value_key: str) -> int:
    if not rows:
        return 0
    return int(float(rows[-1].get(value_key, 0)))


def compute_average_from_rows(rows: list[dict[str, str]], value_key: str) -> float:
    series = read_time_series_from_rows(rows, value_key)
    return compute_average(series)


def compute_average(series: list[tuple[float, int]]) -> float:
    if not series:
        return 0.0
    return sum(value for _, value in series) / len(series)


def build_usage_path(run_dir: Path, test_name: str, usage_key: str) -> Path:
    spec = USAGE_SPECS[usage_key]
    if spec["source"] == "tm-stats":
        return run_dir / f"tm-stats-{test_name}.csv"
    return run_dir / spec["subdir"] / f"{spec['prefix']}-{test_name}.csv"


def build_flow_monitor_path(run_dir: Path, test_name: str) -> Path:
    return run_dir / "flow-monitor" / f"flow-monitor-{test_name}.xml"


def collect_rows(
    results_root: Path,
    expected_total_us: int,
    test_name: str | None,
    link_gbps: float | None = None,
    bms: list[str] | None = None,
    input_bin_us: int | None = None,
) -> tuple[list[dict[str, object]], dict[float, dict[str, dict[str, list[tuple[float, int]]]]]]:
    rows: list[dict[str, object]] = []
    scenario_usage: dict[float, dict[str, dict[str, list[tuple[float, int]]]]] = defaultdict(
        lambda: {usage_key: {} for usage_key in USAGE_SPECS}
    )

    selected_bms = parse_bm_filter(bms)
    LOGGER.info("Scanning results root %s", results_root)
    for bm in selected_bms:
        bm_dir = find_bm_result_dir(results_root, bm)
        if bm_dir is None:
            LOGGER.info(
                "Skipping BM %s: no result directory found under %s",
                bm,
                results_root,
            )
            continue

        scenarios = iter_run_scenarios(bm_dir, expected_total_us, link_gbps, input_bin_us)
        if link_gbps is not None:
            scenarios = [
                scenario
                for scenario in scenarios
                if scenario.link_gbps is not None and abs(scenario.link_gbps - link_gbps) <= 1e-9
            ]
        if input_bin_us is not None:
            scenarios = [
                scenario
                for scenario in scenarios
                if scenario.bin_us is not None and scenario.bin_us == input_bin_us
            ]
        LOGGER.info("Found %d run(s) for BM %s", len(scenarios), bm)
        for run_index, scenario in enumerate(scenarios, start=1):
            run_dir = scenario.run_dir
            gbps = scenario.gbps
            LOGGER.info(
                "Processing BM %s run %d/%d: %s (%s Gbps)",
                bm,
                run_index,
                len(scenarios),
                run_dir,
                format_number(gbps),
            )
            run_test_name = infer_test_name(run_dir, test_name)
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
                    continue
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
                "bm": bm,
                "run_name": scenario.run_name,
                "gbps": gbps,
                "link_gbps": scenario.link_gbps if scenario.link_gbps is not None else "",
                "load_percent": scenario.load_percent if scenario.load_percent is not None else "",
                "segment_ms": scenario.segment_ms,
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

            for usage_key, spec in USAGE_SPECS.items():
                usage_path = build_usage_path(run_dir, run_test_name, usage_key)
                if not usage_path.is_file():
                    continue
                if spec["source"] == "tm-stats":
                    source_rows = tm_stats_rows
                else:
                    source_rows = read_csv_rows(usage_path)
                series = read_time_series_from_rows(source_rows, spec["column"])
                if not series:
                    continue
                scenario_usage[gbps][usage_key][bm] = series
                if "peak_field" in spec:
                    row[spec["peak_field"]] = max(value for _, value in series)
                if "avg_field" in spec:
                    row[spec["avg_field"]] = compute_average(series)

            rows.append(row)
            LOGGER.info(
                "Finished BM %s %s Gbps: total_drop_pkts=%s sram_drop_pkts=%s dram_drop_pkts=%s",
                bm,
                format_number(gbps),
                row["total_dropped_pkts"],
                row["sram_dropped_pkts"],
                row["dram_dropped_pkts"],
            )

    rows.sort(key=lambda row: (row["bm"], row["gbps"]))
    LOGGER.info("Collected %d summary row(s)", len(rows))
    return rows, dict(sorted(scenario_usage.items()))


def write_summary_csv(rows: list[dict[str, object]], output_csv: Path) -> None:
    output_csv.parent.mkdir(parents=True, exist_ok=True)
    LOGGER.info("Writing summary CSV to %s", output_csv)
    normalized_rows = [
        {**row, "bm": canonical_bm_name(str(row.get("bm", "")))}
        for row in rows
    ]
    with output_csv.open("w", newline="", encoding="ascii") as handle:
        writer = csv.DictWriter(
            handle,
            fieldnames=[
                "bm",
                "run_name",
                "gbps",
                "link_gbps",
                "load_percent",
                "segment_ms",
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
            ],
            extrasaction="ignore",
        )
        writer.writeheader()
        writer.writerows(normalized_rows)


def optional_float(value: object) -> float | None:
    if value is None or value == "":
        return None
    return float(value)


def title_link_context(rows: list[dict[str, object]]) -> str:
    link_values = sorted(
        {link_gbps for row in rows if (link_gbps := optional_float(row.get("link_gbps"))) is not None}
    )
    if len(link_values) == 1:
        return f"at {format_number(link_values[0])}Gbps"
    if link_values:
        return "at " + ", ".join(f"{format_number(value)}Gbps" for value in link_values)
    return "by load"


def metric_display_value(metric: str, value: float) -> float:
    if metric == "drop_rate":
        return value * 100.0
    return value


def plot_metric(
    rows: list[dict[str, object]],
    metric: str,
    output_png: Path,
    title: str,
    ylabel: str,
    bm_order: Sequence[str] | None = None,
) -> None:
    LOGGER.info("Plotting summary metric %s to %s", metric, output_png)
    plot = LinePointPlot()
    normalized_rows = [
        {**row, "bm": canonical_bm_name(str(row.get("bm", "")))}
        for row in rows
    ]
    present_bms = {str(row.get("bm", "")) for row in normalized_rows}
    ordered_bms = (
        plot_bm_order(present_bms)
        if bm_order is None
        else [canonical_bm_name(bm) for bm in bm_order if canonical_bm_name(bm) in present_bms]
    )
    for bm in ordered_bms:
        bm_rows = []
        for row in normalized_rows:
            if row["bm"] != bm:
                continue
            load_percent = optional_float(row.get("load_percent"))
            if load_percent is None:
                continue
            bm_rows.append((load_percent, float(row[metric])))
        if not bm_rows:
            continue
        bm_rows.sort(key=lambda item: item[0])
        x = [item[0] for item in bm_rows]
        y = [metric_display_value(metric, item[1]) for item in bm_rows]
        plot.plot(
            x,
            y,
            label=bm,
            **get_bm_plot_args(bm),
        )

    plot.ax.set_title(f"Backbone - {title} {title_link_context(rows)}")
    plot.ax.set_xlabel("Load (%)")
    plot.ax.set_ylabel(ylabel)
    plot.ax.set_xlim(18, 92)
    plot.ax.set_xticks(list(range(20, 91, 10)))
    add_compact_legend(plot.fig, plot.ax)
    plot.savefig(output_png)


def write_usage_csv(
    gbps: float,
    usage_key: str,
    usage_by_bm: dict[str, list[tuple[float, int]]],
    output_csv: Path,
) -> None:
    output_csv.parent.mkdir(parents=True, exist_ok=True)
    LOGGER.info(
        "Writing scenario usage CSV for %s at %s Gbps to %s",
        usage_key,
        format_number(gbps),
        output_csv,
    )
    with output_csv.open("w", newline="", encoding="ascii") as handle:
        writer = csv.DictWriter(handle, fieldnames=["gbps", "bm", "time", "value"])
        writer.writeheader()
        normalized_usage = _canonical_usage_by_bm(usage_by_bm)
        for bm in plot_bm_order(normalized_usage):
            for time_value, value in normalized_usage.get(bm, []):
                writer.writerow(
                    {
                        "gbps": format_number(gbps),
                        "bm": bm,
                        "time": time_value,
                        "value": value,
                    }
                )


def plot_usage_by_scenario(
    gbps: float,
    usage_key: str,
    usage_by_bm: dict[str, list[tuple[float, int]]],
    output_png: Path,
) -> None:
    spec = USAGE_SPECS[usage_key]
    LOGGER.info(
        "Plotting scenario usage for %s at %s Gbps to %s",
        usage_key,
        format_number(gbps),
        output_png,
    )
    plot = LinePointPlot()
    normalized_usage = _canonical_usage_by_bm(usage_by_bm)
    for bm in plot_bm_order(normalized_usage):
        series = normalized_usage.get(bm)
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

    plot.ax.set_title(f"Backbone - {spec['label']} vs Time ({format_number(gbps)} Gbps)")
    plot.ax.set_xlabel("Time (s)")
    plot.ax.set_ylabel(spec["ylabel"])
    add_compact_legend(plot.fig, plot.ax)
    plot.savefig(output_png)


def _canonical_usage_by_bm(
    usage_by_bm: dict[str, list[tuple[float, int]]],
) -> dict[str, list[tuple[float, int]]]:
    """Canonicalize usage-map keys before writing or displaying them."""

    normalized: dict[str, list[tuple[float, int]]] = {}
    for raw_bm, series in usage_by_bm.items():
        bm = canonical_bm_name(raw_bm)
        # Prefer a canonical key if callers supplied both a legacy alias and
        # its canonical spelling.  Collection normally supplies only one.
        if bm not in normalized or raw_bm == bm:
            normalized[bm] = list(series)
    return normalized


def write_scenario_usage_outputs(
    scenario_usage: dict[float, dict[str, dict[str, list[tuple[float, int]]]]],
    output_dir: Path,
) -> None:
    scenario_dir = output_dir / "scenario-usage"
    LOGGER.info("Writing per-scenario usage outputs under %s", scenario_dir)
    for gbps, usage_map in scenario_usage.items():
        for usage_key, usage_by_bm in usage_map.items():
            if not usage_by_bm:
                LOGGER.info("Skipping %s at %s Gbps: no data", usage_key, format_number(gbps))
                continue
            write_usage_csv(
                gbps,
                usage_key,
                usage_by_bm,
                scenario_dir / f"{format_number(gbps)}g-{USAGE_SPECS[usage_key]['output_stem']}-by-bm.csv",
            )
            plot_usage_by_scenario(
                gbps,
                usage_key,
                usage_by_bm,
                scenario_dir / f"{format_number(gbps)}g-{USAGE_SPECS[usage_key]['output_stem']}-by-bm.png",
            )


def main() -> int:
    args = parse_args()
    configure_logging(getattr(args, "log_level", "INFO"))
    total_us = args.segment_us if args.segment_us is not None else args.segment_ms * 1000
    args.output_dir = resolve_output_dir(
        args.output_dir,
        args.link_gbps,
        getattr(args, "input_bin_us", 10),
        total_us,
    )
    LOGGER.info(
        "Starting pcap-trace summary: results_root=%s output_dir=%s total_us=%d input_bin_us=%s link_gbps=%s bm=%s test_name=%s",
        args.results_root,
        args.output_dir,
        total_us,
        args.input_bin_us,
        args.link_gbps,
        args.bm,
        args.test_name,
    )
    rows, _ = collect_rows(
        args.results_root,
        total_us,
        args.test_name,
        args.link_gbps,
        bm_filter_for_group(args.bm, args.group),
        args.input_bin_us,
    )
    if not rows:
        raise ValueError(f"no matching pcap-trace run directories found under {args.results_root}")

    output_csv = args.output_dir / "pcap-trace-drop-summary.csv"
    write_summary_csv(rows, output_csv)

    for spec in SUMMARY_PLOTS:
        plot_metric(
            rows,
            spec["metric"],
            args.output_dir / spec["output_png"],
            spec["title"],
            spec["ylabel"],
        )

    LOGGER.info("Finished pcap-trace summary for %s", args.results_root)
    print(f"Wrote summary CSV to {output_csv}")
    print(f"Wrote plots to {args.output_dir}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
