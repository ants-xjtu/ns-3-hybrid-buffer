#!/usr/bin/env python3

import argparse
import csv
import hashlib
import math
import re
import statistics
from dataclasses import dataclass
from pathlib import Path

import matplotlib

matplotlib.use("Agg")
import matplotlib.pyplot as plt


BM_ORDER = [
    "bbm",
    "dt-sram",
    "dt",
    "occamy",
    "pushout",
    "themis",
    "themis-sbm-o4-i0p125",
    "dt-spill",
    "dt-bandwidth-aware",
    "dt-proactive",
    "bbm-reactive",
    "bbm-pushout",
    "bbm-bandwidth-agnostic",
]
BM_LABELS = {
    "dt-sram": "DT-SRAM",
    "dt": "DT",
    "dt-spill": "DT-SPILL",
    "dt-bandwidth-aware": "DT-Bandwidth-Aware",
    "dt-proactive": "DT-Proactive",
    "bbm": "BBM",
    "bbm-reactive": "BBM-Reactive",
    "bbm-pushout": "BBM-Pushout",
    "bbm-bandwidth-agnostic": "BBM-Bandwidth-Agnostic",
    "occamy": "OCCAMY",
    "pushout": "PUSHOUT",
    "themis": "THEMIS",
    "themis-sbm-o4-i0p125": "THEMIS-SBM o4-i0p125",
}
# Keep the Themis sweep identifiers and fixed swap-out groups aligned with the
# runner and backbone experiment scripts. These are result-directory labels,
# rather than additional core BMs, so they intentionally stay outside
# ``BM_ORDER``.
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
THEMIS_SWEEP_GROUPS = {
    "fixed-out-o16": (
        "themis-sbm-o16-i1",
        "themis-sbm-o16-i0p5",
        "themis-sbm-o16-i0p25",
        "themis-sbm-o16-i0p125",
    ),
    "fixed-out-o8": (
        "themis-sbm-o8-i1",
        "themis-sbm-o8-i0p5",
        "themis-sbm-o8-i0p25",
        "themis-sbm-o8-i0p125",
    ),
    "fixed-out-o4": (
        "themis-sbm-o4-i1",
        "themis-sbm-o4-i0p5",
        "themis-sbm-o4-i0p25",
        "themis-sbm-o4-i0p125",
    ),
    "fixed-out-o2": (
        "themis-sbm-o2-i1",
        "themis-sbm-o2-i0p5",
        "themis-sbm-o2-i0p25",
        "themis-sbm-o2-i0p125",
    ),
}
# This is the same palette selection used by the backbone summary plot.  A
# fixed case gets one color/marker; a profile suffix gets a deterministic
# marker/line variation while retaining its case color.
THEMIS_SWEEP_COLORS = (
    "#1f77b4",
    "#ff7f0e",
    "#2ca02c",
    "#d62728",
    "#a00000",
    "#00a000",
    "#5060d0",
    "#f25900",
    "#8c564b",
    "#0072b2",
    "#d55e00",
    "#009e73",
    "#00bfc4",
    "#cc79a7",
    "#4d4d4d",
    "#7f3c8d",
)
THEMIS_SWEEP_MARKERS = (
    "8",
    "p",
    "H",
    "|",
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
)
THEMIS_SWEEP_HATCHES = (
    "///",
    "xxx",
    "|||",
    "...",
    "",
    "////",
    "xxxx",
    "---",
    "\\\\\\\\",
    "++++",
    "....",
    "xx",
    "oo",
    "||",
    "**",
    "..",
)
THEMIS_PROFILE_MARKERS = ("s", "X", "8", "p", "H", "1", "2", "3", "4", "|", "_")
THEMIS_PROFILE_LINESTYLES = ("--", "-.", ":", "-")
THEMIS_PROFILE_HATCHES = ("oo", "xx", "++", "..", "//", "\\\\", "||", "--", "**")
THEMIS_PROFILE_ORDER = {"dt-8": 0, "dt-4": 1, "dt-2": 2, "tc7": 3}
BM_STYLES = {
    "dt-sram": {"color": "#404040", "marker": "s"},
    "dt": {"color": "#00a000", "marker": "x"},
    "dt-spill": {"color": "#0072b2", "marker": "v"},
    "dt-bandwidth-aware": {"color": "#d55e00", "marker": "h"},
    "dt-proactive": {"color": "#009e73", "marker": "<"},
    "bbm": {"color": "#a00000", "marker": "o"},
    "bbm-reactive": {"color": "#00bfc4", "marker": "^"},
    "bbm-pushout": {"color": "#cc79a7", "marker": "D"},
    "bbm-bandwidth-agnostic": {"color": "#4d4d4d", "marker": "P"},
    "occamy": {"color": "#5060d0", "marker": ">"},
    "pushout": {"color": "#f25900", "marker": "+"},
    "themis": {"color": "#500050", "marker": "*"},
    "themis-sbm-o4-i0p125": {"color": "#8c564b", "marker": "d"},
}
BM_BAR_STYLES = {
    "dt-sram": {"facecolor": "#808080", "edgecolor": "#808080", "hatch": ""},
    "dt": {"facecolor": "white", "edgecolor": "#00a000", "hatch": "////"},
    "bbm": {"facecolor": "#a00000", "edgecolor": "#a00000", "hatch": ""},
    "occamy": {"facecolor": "white", "edgecolor": "#5060d0", "hatch": "xxxx"},
    "pushout": {"facecolor": "white", "edgecolor": "#f25900", "hatch": "---"},
    "themis": {"facecolor": "white", "edgecolor": "#500050", "hatch": "\\\\\\\\"},
    "themis-sbm-o4-i0p125": {"facecolor": "white", "edgecolor": "#ffb700", "hatch": "////"},
    "dt-spill": {"facecolor": "white", "edgecolor": "#808080", "hatch": "++++"},
    "dt-bandwidth-aware": {"facecolor": "white", "edgecolor": "#f25900", "hatch": "\\\\"},
    "dt-proactive": {"facecolor": "white", "edgecolor": "#00a000", "hatch": "...."},
    "bbm-reactive": {"facecolor": "white", "edgecolor": "#500050", "hatch": "xx"},
    "bbm-pushout": {"facecolor": "white", "edgecolor": "#ffb700", "hatch": "oo"},
    "bbm-bandwidth-agnostic": {"facecolor": "white", "edgecolor": "#808080", "hatch": "...."},
}
FALLBACK_MARKERS = ["o", "s", "^", "D", "v", "P", "X", "<", ">", "*"]
FALLBACK_COLORS = [
    "#1f77b4",
    "#ff7f0e",
    "#2ca02c",
    "#d62728",
    "#9467bd",
    "#8c564b",
    "#e377c2",
    "#7f7f7f",
    "#bcbd22",
    "#17becf",
]
CCT_TRACE_PATTERN = re.compile(r"^ai-(?:cct|jct)-(?P<sim_name>.+)\.csv$")
SCENARIO_SIZE_PATTERN = re.compile(r"^(?P<scenario>.+)-(?:rx|msg)(?P<message_size_mb>\d+)mb$", re.IGNORECASE)
BBM_BASELINE_PATTERN = re.compile(
    r"^(?:bbm|leaf-bbm-spine-bbm)(?:-(?:dt-\d+|tc\d+))?$",
    re.IGNORECASE,
)
REMOVED_THEMIS_ALIAS_PATTERN = re.compile(
    r"^(?:themis-portwise|pw-o[0-9]+(?:p[0-9]+)?-i[0-9]+(?:p[0-9]+)?)(?:-.+)?$",
    re.IGNORECASE,
)
THEMIS_SWEEP_CASE_PATTERN = re.compile(
    r"^(?P<case>themis-sbm-o[0-9]+(?:p[0-9]+)?-i[0-9]+(?:p[0-9]+)?)"
    r"(?:-(?P<profile>[a-z0-9](?:[a-z0-9-]*[a-z0-9])?))?$",
    re.IGNORECASE,
)
TIME_UNITS = {
    "ns": (1.0, "ns"),
    "us": (1_000.0, "us"),
    "ms": (1_000_000.0, "ms"),
    "s": (1_000_000_000.0, "s"),
}
METRIC_SPECS = [
    {
        "field": "p50_fct_ns",
        "title": "Leaf-Spine Median FCT vs Message Size",
        "ylabel": "Median FCT",
        "output_stem": "leaf-spine-p50-fct-vs-msgsize",
    },
    {
        "field": "p90_fct_ns",
        "title": "Leaf-Spine p90 FCT vs Message Size",
        "ylabel": "p90 FCT",
        "output_stem": "leaf-spine-p90-fct-vs-msgsize",
    },
    {
        "field": "p95_fct_ns",
        "title": "Leaf-Spine p95 FCT vs Message Size",
        "ylabel": "p95 FCT",
        "output_stem": "leaf-spine-p95-fct-vs-msgsize",
    },
    {
        "field": "p99_fct_ns",
        "title": "Leaf-Spine p99 FCT vs Message Size",
        "ylabel": "p99 FCT",
        "output_stem": "leaf-spine-p99-fct-vs-msgsize",
    },
    {
        "field": "avg_fct_ns",
        "title": "Leaf-Spine Average FCT vs Message Size",
        "ylabel": "Average FCT",
        "output_stem": "leaf-spine-avg-fct-vs-msgsize",
    },
    {
        "field": "p99_cct_ns",
        "title": "Leaf-Spine p99 CCT vs Message Size",
        "ylabel": "p99 CCT",
        "output_stem": "leaf-spine-p99-cct-vs-msgsize",
    },
    {
        "field": "avg_cct_ns",
        "title": "Leaf-Spine Average CCT vs Message Size",
        "ylabel": "Average CCT",
        "output_stem": "leaf-spine-avg-cct-vs-msgsize",
    },
    {
        "field": "max_cct_ns",
        "title": "Leaf-Spine Maximum CCT vs Message Size",
        "ylabel": "Maximum CCT",
        "output_stem": "leaf-spine-max-cct-vs-msgsize",
    },
    {
        "field": "normalized_avg_cct_vs_bbm",
        "title": "Leaf-Spine Normalized Average CCT vs Message Size",
        "ylabel": "Normalized Average CCT vs BBM",
        "output_stem": "leaf-spine-normalized-cct-vs-msgsize",
    },
]


@dataclass(frozen=True)
class SweepTrace:
    scenario: str
    rx_size_mb: int
    bm: str
    sim_name: str
    run_dir: Path
    fct_path: Path
    cct_path: Path


def parse_args(argv: list[str] | None = None) -> argparse.Namespace:
    parser = argparse.ArgumentParser(
        description=(
            "Summarize leaf-spine message-size sweep results and plot FCT/CCT metrics vs message size."
        )
    )
    parser.add_argument(
        "results_dir",
        nargs="?",
        type=Path,
        default=None,
        help="Optional positional alias for --results-dir.",
    )
    parser.add_argument(
        "--results-dir",
        dest="results_dir_flag",
        type=Path,
        default=None,
        help="Result directory to scan recursively for message-size sweep outputs.",
    )
    parser.add_argument(
        "--output-dir",
        type=Path,
        default=None,
        help="Directory for generated outputs. Defaults to <results_dir>/analysis.",
    )
    parser.add_argument(
        "--scenario",
        default=None,
        help="Only summarize one scenario prefix such as alltoallv-g8-skew08.",
    )
    parser.add_argument(
        "--bm",
        action="append",
        default=[],
        help=(
            "Only summarize matching BM base names. May be repeated or comma-separated, "
            "for example --bm dt --bm bbm or --bm bbm,occamy. A Themis sweep base "
            "case also includes profile-suffixed directories."
        ),
    )
    parser.add_argument(
        "--message-size-mb",
        "--message-sizes-mb",
        action="append",
        default=[],
        help=(
            "Only summarize the specified message sizes in MB. May be repeated or separated "
            "by commas/spaces, for example --message-size-mb '128 256' or "
            "--message-size-mb 128,256. Overrides the minimum/maximum size filters."
        ),
    )
    parser.add_argument(
        "--min-message-size-mb",
        "--min-rx-mb",
        dest="min_rx_mb",
        type=int,
        default=2,
        help="Minimum message size in MB to include. Default: 2.",
    )
    parser.add_argument(
        "--max-message-size-mb",
        "--max-rx-mb",
        dest="max_rx_mb",
        type=int,
        default=64,
        help="Maximum message size in MB to include. Default: 64.",
    )
    parser.add_argument(
        "--time-unit",
        default="ms",
        choices=sorted(TIME_UNITS.keys()),
        help="Unit used on the y-axis.",
    )
    parser.add_argument(
        "--bar-chart",
        action="store_true",
        help="Plot grouped bar charts instead of line charts.",
    )
    args = parser.parse_args(argv)
    args.results_dir = (
        args.results_dir_flag
        or args.results_dir
        or Path("results/leaf-spine-ai-workload/leaf-spine-ai-workload-8x8x16-message-size-sweep")
    )
    args.bm = [bm.strip().lower() for entry in args.bm for bm in entry.split(",") if bm.strip()]
    invalid_bms = [bm for bm in args.bm if bm_base_name(bm) is None]
    if invalid_bms:
        parser.error(f"invalid BM(s): {invalid_bms}")
    message_sizes: set[int] = set()
    for entry in args.message_size_mb:
        for value in re.split(r"[\s,]+", entry.strip()):
            if not value:
                continue
            try:
                message_size = int(value)
            except ValueError:
                parser.error(f"invalid message size in MB: {value!r}")
            if message_size <= 0:
                parser.error(f"message size must be positive, got {message_size}")
            message_sizes.add(message_size)
    args.message_size_mb = sorted(message_sizes)
    delattr(args, "results_dir_flag")
    return args


def natural_sort_key(value: str) -> list[int | str]:
    parts = re.split(r"(\d+)", value)
    key: list[int | str] = []
    for part in parts:
        if not part:
            continue
        key.append(int(part) if part.isdigit() else part.lower())
    return key


def themis_sweep_case_name(bm: str) -> str | None:
    """Return the canonical sweep case for a case or profile-suffixed label."""
    match = THEMIS_SWEEP_CASE_PATTERN.fullmatch(bm.strip().lower())
    return match.group("case") if match is not None else None


def themis_sweep_profile(bm: str) -> str | None:
    """Return the optional profile suffix from a Themis sweep result label."""
    match = THEMIS_SWEEP_CASE_PATTERN.fullmatch(bm.strip().lower())
    return match.group("profile") if match is not None else None


def themis_sweep_group_name(bm: str) -> str | None:
    """Return the fixed swap-out group associated with a sweep result label."""
    case = themis_sweep_case_name(bm)
    if case is None:
        return None
    for group, cases in THEMIS_SWEEP_GROUPS.items():
        if case in cases:
            return group
    return None


def is_removed_themis_alias(bm: str) -> bool:
    return REMOVED_THEMIS_ALIAS_PATTERN.fullmatch(bm.strip()) is not None


def bm_base_name(bm: str) -> str | None:
    if is_removed_themis_alias(bm):
        return None
    sweep_case = themis_sweep_case_name(bm)
    if sweep_case is not None:
        return sweep_case
    for base in sorted(BM_ORDER, key=len, reverse=True):
        if bm == base or bm.startswith(f"{base}-"):
            return base
    return None


def bm_sort_key(bm: str) -> tuple[int, str]:
    base = bm_base_name(bm)
    if base in THEMIS_SWEEP_CASE_ORDER:
        return (len(BM_ORDER) + THEMIS_SWEEP_CASE_ORDER.index(base), bm.lower())
    if base is not None and themis_sweep_case_name(base) is not None:
        return (len(BM_ORDER) + len(THEMIS_SWEEP_CASE_ORDER), bm.lower())
    if base in BM_ORDER:
        return (BM_ORDER.index(base), bm)
    return (len(BM_ORDER) + len(THEMIS_SWEEP_CASE_ORDER), bm.lower())


def bm_label(bm: str) -> str:
    sweep_case = themis_sweep_case_name(bm)
    if sweep_case is not None:
        profile = themis_sweep_profile(bm)
        label = f"THEMIS {sweep_case}"
        return f"{label} ({profile})" if profile else label
    base = bm_base_name(bm)
    if base is None:
        return bm.lower()
    return base


def bm_matches_filter(bm: str, bm_filter: set[str]) -> bool:
    value = bm.lower()
    normalized_filter = {entry.lower() for entry in bm_filter}
    base = bm_base_name(value)
    return value in normalized_filter or (base is not None and base in normalized_filter)


def is_bbm_baseline(bm: str) -> bool:
    return BBM_BASELINE_PATTERN.fullmatch(bm) is not None


def bm_style(bm: str) -> dict[str, str]:
    sweep_case = themis_sweep_case_name(bm)
    if sweep_case is not None:
        case_index = _themis_sweep_case_style_index(sweep_case)
        style = {
            "color": THEMIS_SWEEP_COLORS[case_index % len(THEMIS_SWEEP_COLORS)],
            "marker": THEMIS_SWEEP_MARKERS[case_index % len(THEMIS_SWEEP_MARKERS)],
        }
        profile = themis_sweep_profile(bm)
        if profile:
            profile_index = _themis_profile_style_index(profile)
            style.update(
                {
                    "marker": THEMIS_PROFILE_MARKERS[
                        profile_index % len(THEMIS_PROFILE_MARKERS)
                    ],
                    "linestyle": THEMIS_PROFILE_LINESTYLES[
                        profile_index % len(THEMIS_PROFILE_LINESTYLES)
                    ],
                }
            )
        return style
    base = bm_base_name(bm)
    if base is not None:
        return BM_STYLES[base]

    style_index = sum(ord(char) for char in bm)
    return {
        "color": FALLBACK_COLORS[style_index % len(FALLBACK_COLORS)],
        "marker": FALLBACK_MARKERS[style_index % len(FALLBACK_MARKERS)],
    }


def bm_bar_style(bm: str) -> dict[str, str | float]:
    sweep_case = themis_sweep_case_name(bm)
    if sweep_case is not None:
        case_index = _themis_sweep_case_style_index(sweep_case)
        profile = themis_sweep_profile(bm)
        hatch = THEMIS_SWEEP_HATCHES[case_index % len(THEMIS_SWEEP_HATCHES)]
        if profile:
            profile_index = _themis_profile_style_index(profile)
            hatch = THEMIS_PROFILE_HATCHES[profile_index % len(THEMIS_PROFILE_HATCHES)]
        return {
            "facecolor": "white",
            "edgecolor": THEMIS_SWEEP_COLORS[case_index % len(THEMIS_SWEEP_COLORS)],
            "hatch": hatch,
            "linewidth": 1.0,
        }
    base = bm_base_name(bm)
    if base is not None:
        return {**BM_BAR_STYLES[base], "linewidth": 1.0}

    color = bm_style(bm)["color"]
    return {"facecolor": "white", "edgecolor": color, "hatch": "//", "linewidth": 1.0}


def _themis_sweep_case_style_index(case: str) -> int:
    """Return the fixed palette index or a stable index for custom cases."""
    try:
        return THEMIS_SWEEP_CASE_ORDER.index(case)
    except ValueError:
        digest = hashlib.sha256(case.lower().encode("utf-8")).digest()
        return int.from_bytes(digest[:4], "big")


def _themis_profile_style_index(profile: str) -> int:
    """Return a stable style index without depending on Python hash randomization."""
    known_index = THEMIS_PROFILE_ORDER.get(profile.lower())
    if known_index is not None:
        return known_index
    digest = hashlib.sha256(profile.lower().encode("utf-8")).digest()
    return int.from_bytes(digest[:4], "big")


def discover_sweep_traces(
    results_dir: Path,
    min_rx_mb: int,
    max_rx_mb: int,
    scenario: str | None = None,
    bms: list[str] | None = None,
    message_sizes_mb: list[int] | None = None,
) -> list[SweepTrace]:
    traces: list[SweepTrace] = []
    bm_filter = set(bms or [])
    message_size_filter = set(message_sizes_mb or [])
    canonical_paths = list(results_dir.rglob("ai-cct-*.csv"))
    canonical_runs = {
        (path.parent, CCT_TRACE_PATTERN.fullmatch(path.name).group("sim_name"))
        for path in canonical_paths
        if CCT_TRACE_PATTERN.fullmatch(path.name) is not None
    }
    legacy_paths = [
        path
        for path in results_dir.rglob("ai-jct-*.csv")
        if (path.parent, path.name.removeprefix("ai-jct-").removesuffix(".csv"))
        not in canonical_runs
    ]
    cct_paths = canonical_paths + legacy_paths
    for cct_path in sorted(cct_paths):
        match = CCT_TRACE_PATTERN.fullmatch(cct_path.name)
        if match is None:
            continue

        bm_dir = cct_path.parent
        if is_removed_themis_alias(bm_dir.name):
            continue
        if bm_filter and not bm_matches_filter(bm_dir.name, bm_filter):
            continue

        scenario_rx_dir = bm_dir.parent
        scenario_match = SCENARIO_SIZE_PATTERN.fullmatch(scenario_rx_dir.name)
        if scenario_match is None:
            continue

        rx_size_mb = int(scenario_match.group("message_size_mb"))
        if message_size_filter:
            if rx_size_mb not in message_size_filter:
                continue
        elif rx_size_mb < min_rx_mb or rx_size_mb > max_rx_mb:
            continue

        scenario_name = scenario_match.group("scenario")
        if scenario is not None and scenario_name != scenario:
            continue

        sim_name = match.group("sim_name")
        fct_path = bm_dir / "rdma" / f"rdma-fct-{sim_name}.csv"
        if not fct_path.is_file():
            continue

        traces.append(
            SweepTrace(
                scenario=scenario_name,
                rx_size_mb=rx_size_mb,
                bm=bm_dir.name,
                sim_name=sim_name,
                run_dir=bm_dir,
                fct_path=fct_path,
                cct_path=cct_path,
            )
        )

    return sorted(
        traces,
        key=lambda trace: (
            natural_sort_key(trace.scenario),
            trace.rx_size_mb,
            bm_sort_key(trace.bm),
            natural_sort_key(trace.sim_name),
        ),
    )


def load_metric_values(csv_path: Path, column: str) -> list[int]:
    values: list[int] = []
    with csv_path.open(newline="", encoding="ascii") as handle:
        reader = csv.DictReader(handle)
        if reader.fieldnames is None:
            raise ValueError(f"{csv_path} is missing a CSV header")
        if column not in reader.fieldnames:
            raise ValueError(f"{csv_path} does not contain column {column!r}")
        for row in reader:
            values.append(int(row[column]))
    return values


def load_cct_values(csv_path: Path) -> list[int]:
    """Load canonical CCT data while accepting legacy JCT trace columns."""
    with csv_path.open(newline="", encoding="ascii") as handle:
        reader = csv.DictReader(handle)
        if reader.fieldnames is None:
            raise ValueError(f"{csv_path} is missing a CSV header")
        column = "cct_ns" if "cct_ns" in reader.fieldnames else "jct_ns"
        if column not in reader.fieldnames:
            raise ValueError(f"{csv_path} does not contain column 'cct_ns'")
        return [int(row[column]) for row in reader]


def percentile_lower(values: list[int], fraction: float) -> int:
    if not values:
        raise ValueError("percentile requires at least one value")
    if not 0.0 < fraction <= 1.0:
        raise ValueError("fraction must be within (0, 1]")
    sorted_values = sorted(values)
    index = max(0, math.floor(len(sorted_values) * fraction) - 1)
    return sorted_values[index]


def summarize_sweep_traces(traces: list[SweepTrace]) -> list[dict[str, object]]:
    grouped: dict[tuple[str, int, str], list[SweepTrace]] = {}
    for trace in traces:
        grouped.setdefault((trace.scenario, trace.rx_size_mb, trace.bm), []).append(trace)

    rows: list[dict[str, object]] = []
    for scenario, rx_size_mb, bm in sorted(
        grouped,
        key=lambda item: (natural_sort_key(item[0]), item[1], bm_sort_key(item[2])),
    ):
        fct_values: list[int] = []
        cct_values: list[int] = []
        for trace in grouped[(scenario, rx_size_mb, bm)]:
            fct_values.extend(load_metric_values(trace.fct_path, "fct_ns"))
            cct_values.extend(load_cct_values(trace.cct_path))
        if not fct_values or not cct_values:
            continue
        rows.append(
            {
                "scenario": scenario,
                "message_size_mb": rx_size_mb,
                "rx_size_mb": rx_size_mb,
                "bm": bm,
                "trace_count": len(grouped[(scenario, rx_size_mb, bm)]),
                "flow_count": len(fct_values),
                "job_count": len(cct_values),
                "p50_fct_ns": statistics.median(fct_values),
                "p90_fct_ns": percentile_lower(fct_values, 0.90),
                "p95_fct_ns": percentile_lower(fct_values, 0.95),
                "p99_fct_ns": percentile_lower(fct_values, 0.99),
                "avg_fct_ns": sum(fct_values) / len(fct_values),
                "p99_cct_ns": percentile_lower(cct_values, 0.99),
                "avg_cct_ns": sum(cct_values) / len(cct_values),
                "max_cct_ns": max(cct_values),
            }
        )
    return rows


def add_normalized_avg_cct(rows: list[dict[str, object]]) -> None:
    """Normalize average CCT to the single BBM row for each scenario and message size."""
    bbm_rows_by_case: dict[tuple[str, int], list[dict[str, object]]] = {}
    for row in rows:
        if not is_bbm_baseline(str(row["bm"])):
            continue
        case = (str(row["scenario"]), int(row["rx_size_mb"]))
        bbm_rows_by_case.setdefault(case, []).append(row)

    for case, bbm_rows in bbm_rows_by_case.items():
        if len(bbm_rows) != 1:
            names = ", ".join(sorted(str(row["bm"]) for row in bbm_rows))
            raise ValueError(f"Multiple BBM baselines found for {case[0]} at {case[1]}MB: {names}")
        baseline_cct = float(bbm_rows[0]["avg_cct_ns"])
        if baseline_cct <= 0:
            raise ValueError(f"BBM baseline CCT must be positive for {case[0]} at {case[1]}MB")
        for row in rows:
            row_case = (str(row["scenario"]), int(row["rx_size_mb"]))
            if row_case == case:
                row["normalized_avg_cct_vs_bbm"] = float(row["avg_cct_ns"]) / baseline_cct


def write_summary_csv(rows: list[dict[str, object]], output_csv: Path) -> None:
    output_csv.parent.mkdir(parents=True, exist_ok=True)
    with output_csv.open("w", newline="", encoding="ascii") as handle:
        writer = csv.DictWriter(
            handle,
            fieldnames=[
                "scenario",
                "message_size_mb",
                "rx_size_mb",
                "bm",
                "trace_count",
                "flow_count",
                "job_count",
                "p50_fct_ns",
                "p90_fct_ns",
                "p95_fct_ns",
                "p99_fct_ns",
                "avg_fct_ns",
                "p99_cct_ns",
                "avg_cct_ns",
                "max_cct_ns",
                "normalized_avg_cct_vs_bbm",
            ],
        )
        writer.writeheader()
        writer.writerows(rows)


def plot_metric(
    rows: list[dict[str, object]],
    metric_spec: dict[str, str],
    output_png: Path,
    time_unit: str,
    bar_chart: bool = False,
) -> Path:
    if not rows:
        raise ValueError("no summary rows supplied")

    field = metric_spec["field"]
    rows = [row for row in rows if field in row]
    if not rows:
        raise ValueError(f"no summary rows contain metric {field}")

    normalized_metric = field == "normalized_avg_cct_vs_bbm"
    time_scale, time_unit_label = (1.0, "") if normalized_metric else TIME_UNITS[time_unit]
    scenarios = sorted({str(row["scenario"]) for row in rows}, key=natural_sort_key)
    rx_ticks = sorted({int(row["rx_size_mb"]) for row in rows})
    tick_positions = {rx_size_mb: index for index, rx_size_mb in enumerate(rx_ticks)}

    fig, axes = plt.subplots(
        nrows=len(scenarios),
        ncols=1,
        sharex=True,
        figsize=(7.2, max(3.8, 3.2 * len(scenarios))),
    )
    if len(scenarios) == 1:
        axes = [axes]

    legend_handles = []
    legend_labels: list[str] = []
    for axis, scenario in zip(axes, scenarios, strict=True):
        scenario_rows = [row for row in rows if str(row["scenario"]) == scenario]
        scenario_bms = sorted({str(row["bm"]) for row in scenario_rows}, key=bm_sort_key)
        bar_width = 0.8 / max(1, len(scenario_bms))
        for bm_index, bm in enumerate(scenario_bms):
            bm_rows = sorted(
                [row for row in scenario_rows if str(row["bm"]) == bm],
                key=lambda row: int(row["rx_size_mb"]),
            )
            x_values = [int(row["rx_size_mb"]) for row in bm_rows]
            y_values = [float(row[field]) / time_scale for row in bm_rows]
            if bar_chart:
                offset = (bm_index - (len(scenario_bms) - 1) / 2) * bar_width
                bar_positions = [tick_positions[x_value] + offset for x_value in x_values]
                artist = axis.bar(
                    bar_positions,
                    y_values,
                    width=bar_width,
                    label=bm_label(bm),
                    **bm_bar_style(bm),
                )
            else:
                (artist,) = axis.plot(
                    x_values,
                    y_values,
                    linewidth=1.8,
                    markersize=7,
                    label=bm_label(bm),
                    **bm_style(bm),
                )
            label = bm_label(bm)
            if label not in legend_labels:
                legend_handles.append(artist)
                legend_labels.append(label)

        axis.set_title(scenario)
        ylabel = metric_spec["ylabel"]
        axis.set_ylabel(ylabel if normalized_metric else f"{ylabel} ({time_unit_label})")
        if normalized_metric:
            axis.axhline(1.0, color="black", linestyle="--", linewidth=1.0)
        if bar_chart:
            axis.set_xticks(range(len(rx_ticks)), [f"{tick}MB" for tick in rx_ticks])
        else:
            axis.set_xticks(rx_ticks, [f"{tick}MB" for tick in rx_ticks])
        axis.grid(True, linestyle=":", linewidth=0.8, alpha=0.7)
        axis.set_axisbelow(True)

    axes[-1].set_xlabel("Message Size")
    fig.suptitle(metric_spec["title"])
    if legend_handles:
        fig.legend(
            legend_handles,
            legend_labels,
            loc="lower center",
            bbox_to_anchor=(0.5, 0.01),
            ncol=min(3, len(legend_handles)),
            frameon=True,
            fontsize="small",
        )
    fig.tight_layout(rect=(0, 0.15, 1, 0.95))

    output_png.parent.mkdir(parents=True, exist_ok=True)
    output_pdf = output_png.with_suffix(".pdf")
    fig.savefig(output_png, dpi=300)
    fig.savefig(output_pdf)
    plt.close(fig)
    return output_png


def main(argv: list[str] | None = None) -> int:
    args = parse_args(argv)
    output_dir = args.output_dir if args.output_dir is not None else args.results_dir / "analysis"
    traces = discover_sweep_traces(
        args.results_dir,
        args.min_rx_mb,
        args.max_rx_mb,
        args.scenario,
        args.bm,
        args.message_size_mb,
    )
    if not traces:
        raise SystemExit(
            "No leaf-spine message-size sweep traces found. Expected ai-cct-*.csv (or legacy "
            "ai-jct-*.csv) and matching "
            "rdma/rdma-fct-*.csv files under <scenario>-msg<size>mb/<bm>/ or legacy <scenario>-rx<size>mb/<bm>/."
        )

    summary_rows = summarize_sweep_traces(traces)
    if not summary_rows:
        raise SystemExit("No non-empty FCT/CCT traces found to summarize.")
    add_normalized_avg_cct(summary_rows)

    output_csv = output_dir / "leaf-spine-message-size-sweep-summary.csv"
    write_summary_csv(summary_rows, output_csv)
    print(f"[summary] {output_csv}")
    for metric_spec in METRIC_SPECS:
        if not any(metric_spec["field"] in row for row in summary_rows):
            print(f"[skip] {metric_spec['field']}: no matching BBM baseline")
            continue
        chart_suffix = "-bar" if args.bar_chart else ""
        output_png = output_dir / f"{metric_spec['output_stem']}{chart_suffix}.png"
        plot_path = plot_metric(
            summary_rows,
            metric_spec,
            output_png,
            args.time_unit,
            bar_chart=args.bar_chart,
        )
        print(f"[plot] {plot_path}")

    return 0


if __name__ == "__main__":
    raise SystemExit(main())
