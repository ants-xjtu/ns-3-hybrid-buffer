#!/usr/bin/env python3

import argparse
import functools
import hashlib
import json
import math
import re
import shlex
import shutil
import subprocess
import sys
import time
from datetime import datetime, timezone
from concurrent.futures import FIRST_COMPLETED, ThreadPoolExecutor, wait
from pathlib import Path
from typing import Mapping, NamedTuple


REPO_ROOT = Path(__file__).resolve().parents[3]
TEST_NAME = "star-sim-backbone-trace"
DEFAULT_RESULT_BASE = REPO_ROOT / "results" / "star-sim-backbone" / "pcap-trace"
DEFAULT_TRACE_ROOT = REPO_ROOT / "examples" / "hybrid-buffer" / "star-sim-backbone-tests" / "traces"
DEFAULT_RESULTS_ROOT = DEFAULT_TRACE_ROOT
DEFAULT_SIM_OUTPUT_ROOT = DEFAULT_RESULT_BASE / TEST_NAME
TRACE_BATCH_SCRIPT = REPO_ROOT / "examples/hybrid-buffer/tools/batch_sample_single_node_backbone_segments.py"
SUMMARY_DATA_SCRIPT = REPO_ROOT / "examples/hybrid-buffer/tools/process_pcap_trace_summary_data.py"
SUMMARY_OUTPUT_PLOT_SCRIPT = REPO_ROOT / "examples/hybrid-buffer/tools/plot_pcap_trace_summary_outputs.py"
DEFAULT_BINARY = REPO_ROOT / "build" / "examples" / "hybrid-buffer" / "ns3.37-star-sim-backbone-trace-optimized"
PLOT_SCRIPT = REPO_ROOT / "scripts" / "plot-stats.py"
SPLIT_SCRIPT = REPO_ROOT / "scripts" / "split-stats.py"

# The sweep labels are result-directory labels, not additional simulator BMs.
# Keep the exact pairs here so both the command builder and the summary stages
# use a stable, human-readable name without relying on floating-point parsing.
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
THEMIS_DEFAULT_CASE = "themis-sbm-o4-i0p125"
# Must stay in sync with ConfigBufferManagement() in
# examples/hybrid-buffer/star-sim-backbone-tests/star-sim-backbone-trace.cc
VALID_BMS = (
    "dt-sram",
    "dt",
    "bbm",
    "occamy",
    "pushout",
    "themis",
    "dt-spill",
    "dt-bandwidth-aware",
    "dt-proactive",
    "bbm-reactive",
    "bbm-pushout",
    "bbm-bandwidth-agnostic",
)
BASELINE_BMS = ("bbm", "dt", "occamy", "pushout", "themis", THEMIS_DEFAULT_CASE)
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
THEMIS_VARIANTS_BMS = ("themis", *THEMIS_SWEEP_CASES)
PLOT_VIEW_BM_SETS = {
    "baseline": BASELINE_BMS,
    "ablation": ABLATION_BMS,
    "themis-varients": THEMIS_VARIANTS_BMS,
}
PLOT_VIEW_ENABLE_FLAGS = {
    "baseline": "enable_baseline_plot",
    "ablation": "enable_ablation_plot",
    "themis-varients": "enable_themis_varients_plot",
}
TRAFFIC_ANALYSIS_VIEW = "traffic-analysis"
DEFAULT_TRAFFIC_MODE = "destination-only"
TRAFFIC_MODE_CHOICES = ("destination-only", "source-destination")
DEFAULT_DESTINATION_KEY = "ip"
DESTINATION_KEY_CHOICES = ("ip", "prefix", "pure-ecmp", "prefix-ecmp")
DEFAULT_ECMP_WIDTH = 8
DEFAULT_HASH_TIME_SLICE_US = 0
DEFAULT_SUMMARY_PARALLEL = 2
DEFAULT_PLOT_PARALLEL = 2
FLOW_START_MODE_CHOICES = ("random", "load-aware", "load-aware-incast", "zero")
LOAD_AWARE_FLOW_START_MODES = ("load-aware", "load-aware-incast")
LOAD_AWARE_IDLE_BUDGET_MODES = ("load-aware",)


class LoadTarget(NamedTuple):
    load_percent: float
    target_gbps: float


def format_number(value: float) -> str:
    return f"{value:g}"


def is_themis_sweep_case(value: str) -> bool:
    """Return whether *value* is one of the configured sweep labels."""

    return normalize_bm_name(value) in THEMIS_SWEEP_CASES


def themis_case_parameters(value: str) -> tuple[float, float] | None:
    """Return (swap-out alpha, swap-in alpha) for a sweep label."""

    return THEMIS_SWEEP_CASES.get(normalize_bm_name(value))


def normalize_bm_name(value: str) -> str:
    """Normalize CLI whitespace/case without accepting alternate BM names."""

    return value.strip().lower()


def parse_plot_view(value: str) -> tuple[str, list[str]]:
    """Parse ``NAME=BM1,BM2`` while validating the canonical BM names."""

    if "=" not in value:
        raise argparse.ArgumentTypeError("--plot-view must use NAME=BM1,BM2")
    name, bm_value = value.split("=", 1)
    name = name.strip()
    if not name or not re.fullmatch(r"[A-Za-z0-9][A-Za-z0-9_.-]*", name):
        raise argparse.ArgumentTypeError(
            "plot view name must contain only letters, numbers, '.', '_' or '-'"
        )
    return name, parse_bm_list(bm_value)


def selected_plot_view_flags(args: argparse.Namespace) -> set[str]:
    """Return the explicitly enabled named plot views.

    A caller may provide ``--plot-view`` selections directly.  The enable
    switches are still useful with that form because the shell can pass one
    common BM union and independently request plots for any subset of views.
    """

    return {
        view_name
        for view_name, flag_name in PLOT_VIEW_ENABLE_FLAGS.items()
        if getattr(args, flag_name, False)
    }


def plot_views_for(args: argparse.Namespace) -> list[tuple[str, list[str]]]:
    explicit = getattr(args, "plot_view", None)
    if explicit:
        seen: set[str] = set()
        views: list[tuple[str, list[str]]] = []
        enabled_views = selected_plot_view_flags(args)
        for name, bms in explicit:
            if name in seen:
                raise ValueError(f"duplicate plot view name: {name}")
            if enabled_views and name in PLOT_VIEW_ENABLE_FLAGS and name not in enabled_views:
                seen.add(name)
                continue
            seen.add(name)
            views.append((name, bms))
        if not views:
            raise ValueError("no --plot-view remains enabled")
        return views

    views: list[tuple[str, list[str]]] = []
    enabled_views = selected_plot_view_flags(args)
    if enabled_views:
        for view_name in PLOT_VIEW_ENABLE_FLAGS:
            if view_name not in enabled_views:
                continue
            selected = list(PLOT_VIEW_BM_SETS[view_name])
            views.append((view_name, selected))
        return views

    return [("unified", list(args.bm))]


def summary_data_bms(args: argparse.Namespace) -> list[str]:
    """Return the ordered BM union needed by summary CSV generation.

    Plot views may intentionally point at results produced by an earlier run,
    so their BMs need not be present in the current simulation grid.  The
    summary stage scans both the current ``--bm`` selection and every selected
    plot view, while ``--plot-only`` skips this stage altogether.
    """

    selected = [] if getattr(args, "plot_only", False) else ordered_bm_union(list(args.bm))
    for _, view_bms in plot_views_for(args):
        selected = ordered_bm_union(selected, view_bms)
    return selected


def trace_duration_us(args: argparse.Namespace) -> int:
    return args.segment_us * args.segments_per_trace


def load_aware_total_idle_us(
    args: argparse.Namespace, target: LoadTarget
) -> float:
    idle_percent = 100.0 - target.load_percent
    total_idle_us = trace_duration_us(args) * idle_percent / 100.0
    if not math.isfinite(total_idle_us) or total_idle_us <= 0.0:
        raise ValueError(
            "load-aware flow start mode requires load percentages below 100"
        )
    return total_idle_us


def flow_start_parameters_for(
    args: argparse.Namespace, target: LoadTarget
) -> tuple[str, float]:
    if args.flow_start_mode in LOAD_AWARE_IDLE_BUDGET_MODES:
        return args.flow_start_mode, load_aware_total_idle_us(args, target)
    if args.flow_start_mode == "load-aware-incast":
        return args.flow_start_mode, 0.0
    return args.flow_start_mode, args.flow_start_mean_us


def format_duration_us(duration_us: int) -> str:
    if duration_us % 1000 == 0:
        return f"{duration_us // 1000}ms"
    return f"{duration_us}us"


def format_input_bin_us(input_bin_us: int) -> str:
    return f"{input_bin_us}us"


def traffic_mode_for(args: argparse.Namespace) -> str:
    return getattr(args, "traffic_mode", DEFAULT_TRAFFIC_MODE)


def destination_key_for(args: argparse.Namespace) -> str:
    return getattr(args, "destination_key", DEFAULT_DESTINATION_KEY)


def ecmp_width_for(args: argparse.Namespace) -> int:
    return getattr(args, "ecmp_width", DEFAULT_ECMP_WIDTH)


def format_destination_key(destination_key: str, ecmp_width: int) -> str:
    if destination_key == "prefix-ecmp":
        return f"{destination_key}-{ecmp_width}way"
    return destination_key


def optional_path(value: str) -> Path | None:
    return Path(value) if value else None


def hash_time_slice_us_for(args: argparse.Namespace) -> int:
    return getattr(args, "hash_time_slice_us", DEFAULT_HASH_TIME_SLICE_US)


def trace_link_feature_name(link_gbps: float, input_bin_us: int, total_us: int) -> str:
    """Return the shared trace directory name for a link and trace duration."""
    return (
        f"{format_number(link_gbps)}G-"
        f"{format_input_bin_us(input_bin_us)}-{format_duration_us(total_us)}"
    )


def trace_variant_name(
    destination_key: str,
    hash_time_slice_us: int = DEFAULT_HASH_TIME_SLICE_US,
    ecmp_width: int = DEFAULT_ECMP_WIDTH,
) -> str:
    """Return the trace variant directory name."""
    name = format_destination_key(destination_key, ecmp_width)
    if hash_time_slice_us:
        name += f"-timeslice-{hash_time_slice_us}us"
    return name


def trace_load_dir_name(load_percent: float) -> str:
    """Return the load directory name used below a trace variant."""
    return f"{format_number(load_percent)}%"


def trace_root_for_args(args: argparse.Namespace) -> Path:
    return (
        args.results_root
        / trace_link_feature_name(
            args.link_gbps,
            args.input_bin_us,
            trace_duration_us(args),
        )
        / trace_variant_name(
            destination_key_for(args),
            hash_time_slice_us_for(args),
            ecmp_width_for(args),
        )
    )


def trace_dir_name_for_args(args: argparse.Namespace, target: LoadTarget) -> str:
    return trace_load_dir_name(target.load_percent)


def trace_output_dir_for_args(args: argparse.Namespace, target: LoadTarget) -> Path:
    """Return the trace directory consumed by one simulation target."""
    return trace_root_for_args(args) / trace_dir_name_for_args(args, target)


def scenario_dir_name(args: argparse.Namespace) -> str:
    name = (
        f"{format_number(args.link_gbps)}G-"
        f"{format_duration_us(args.input_bin_us)}-{format_duration_us(trace_duration_us(args))}"
    )
    if hash_time_slice_us_for(args):
        name += f"-timeslice-{hash_time_slice_us_for(args)}us"
    if args.aggregate:
        name += "-aggregate"
    return name


def log_context(args: argparse.Namespace) -> str:
    views = ",".join(name for name, _ in plot_views_for(args)) or "unified"
    return f"views={views} scenario={scenario_dir_name(args)}"


def print_stage(
    args: argparse.Namespace,
    stage: str,
    status: str,
    **details: object,
) -> None:
    fields = [
        f"[stage:{stage}]",
        f"views={','.join(name for name, _ in plot_views_for(args)) or 'unified'}",
        f"scenario={scenario_dir_name(args)}",
        f"status={status}",
    ]
    fields.extend(f"{key}={shlex.quote(str(value))}" for key, value in details.items())
    print(" ".join(fields), flush=True)


def elapsed_seconds(started_at: float) -> str:
    return f"{time.monotonic() - started_at:.3f}"


def build_scenario_output_dir(args: argparse.Namespace) -> Path:
    return (
        args.sim_output_root
        / scenario_dir_name(args)
        / format_destination_key(destination_key_for(args), ecmp_width_for(args))
    )


def build_run_data_root(args: argparse.Namespace) -> Path:
    return build_scenario_output_dir(args) / "data" / "runs"


def build_summary_data_root(args: argparse.Namespace) -> Path:
    return build_scenario_output_dir(args) / "data" / "summary"


def build_per_load_summary_data_dir(args: argparse.Namespace) -> Path:
    return build_summary_data_root(args) / "by-load"


def build_per_load_summary_plot_dir(
    args: argparse.Namespace, summary_group: str | None = None
) -> Path:
    view_name = summary_group or "unified"
    return build_scenario_output_dir(args) / "plots" / view_name / "per-load"


def build_across_load_summary_plot_dir(
    args: argparse.Namespace, summary_group: str | None = None
) -> Path:
    view_name = summary_group or "unified"
    return build_scenario_output_dir(args) / "plots" / view_name / "across-load"


def build_plot_view_dir(args: argparse.Namespace, view_name: str) -> Path:
    return build_scenario_output_dir(args) / "plots" / view_name


def build_summary_stage_log_dir(args: argparse.Namespace) -> Path:
    return build_scenario_output_dir(args) / "logs" / "summary"


def build_run_log_path(args: argparse.Namespace, target: LoadTarget, bm: str) -> Path:
    return (
        build_scenario_output_dir(args)
        / "logs"
        / "simulation"
        / bm
        / f"{load_dir_name(target)}.log"
    )


def plot_requested(args: argparse.Namespace) -> bool:
    return bool(
        selected_plot_view_flags(args)
        or args.enable_traffic_analysis_plot
    )


def summary_data_requested(args: argparse.Namespace) -> bool:
    return not getattr(args, "no_summary_data", False)


def uses_legacy_gbps_range(args: argparse.Namespace) -> bool:
    return getattr(args, "start_gbps", None) is not None or getattr(args, "end_gbps", None) is not None or getattr(args, "step_gbps", None) is not None


def infer_test_name(binary: Path) -> str:
    match = re.match(r"ns3\.[^-]+-(.+)-(default|optimized)$", binary.name)
    if match:
        return match.group(1)
    return TEST_NAME


def parse_bm_list(value: str) -> list[str]:
    bms = [normalize_bm_name(item) for item in value.split(",") if item.strip()]
    if not bms:
        raise argparse.ArgumentTypeError("--bm must list at least one BM")
    invalid = [
        bm for bm in bms if bm not in VALID_BMS and not is_themis_sweep_case(bm)
    ]
    if invalid:
        valid_bms = [*VALID_BMS, *THEMIS_SWEEP_CASES]
        raise argparse.ArgumentTypeError(
            f"invalid BM(s): {invalid}; valid options: {valid_bms}"
        )
    seen: set[str] = set()
    deduped: list[str] = []
    for bm in bms:
        if bm in seen:
            continue
        seen.add(bm)
        deduped.append(bm)
    return deduped


def parse_flow_start_mean_us(value: str) -> float:
    if value == "auto":
        return 0.0
    try:
        mean_us = float(value)
    except ValueError as exc:
        raise argparse.ArgumentTypeError(
            "flow-start-mean-us must be auto or a positive number"
        ) from exc
    if not math.isfinite(mean_us) or mean_us <= 0.0:
        raise argparse.ArgumentTypeError("flow-start-mean-us must be auto or a positive number")
    return mean_us

def parse_bm_default_traffic_class(value: str) -> dict[str, int]:
    mapping: dict[str, int] = {}
    if not value:
        return mapping
    for item in value.split(","):
        item = item.strip()
        if not item:
            continue
        if "=" not in item:
            raise argparse.ArgumentTypeError(
                "--bm-default-traffic-class entries must use bm=class"
            )
        bm, traffic_class = item.split("=", 1)
        bm = normalize_bm_name(bm)
        if bm not in VALID_BMS and not is_themis_sweep_case(bm):
            raise argparse.ArgumentTypeError(
                f"invalid BM in --bm-default-traffic-class: {bm}"
            )
        try:
            parsed_class = int(traffic_class)
        except ValueError as exc:
            raise argparse.ArgumentTypeError(
                f"invalid traffic class for {bm}: {traffic_class}"
            ) from exc
        if parsed_class < 0:
            raise argparse.ArgumentTypeError("traffic class must be non-negative")
        mapping[bm] = parsed_class
    return mapping


def ordered_bm_union(*bm_sets: list[str] | tuple[str, ...]) -> list[str]:
    """Merge BM sets in caller order while preserving the first occurrence."""

    result: list[str] = []
    seen: set[str] = set()
    for bm_set in bm_sets:
        for bm in bm_set:
            normalized = normalize_bm_name(bm)
            if normalized in seen:
                continue
            seen.add(normalized)
            result.append(normalized)
    return result


def default_bm_set_for_args(args: argparse.Namespace) -> list[str]:
    """Choose the default ordered BM union from the enable switches."""

    selected_sets: list[list[str] | tuple[str, ...]] = []
    if args.enable_baseline:
        selected_sets.append(args.baseline_bm or BASELINE_BMS)
    if args.enable_ablation:
        selected_sets.append(args.ablation_bm or ABLATION_BMS)
    if args.enable_themis_varients:
        selected_sets.append(args.themis_varients_bm or THEMIS_VARIANTS_BMS)
    if not selected_sets:
        selected_sets.append(args.baseline_bm or BASELINE_BMS)
    return ordered_bm_union(*selected_sets)


def parse_args() -> argparse.Namespace:
    parser = argparse.ArgumentParser(
        description="Generate pcap-trace traces and run star-sim-backbone-trace with bounded parallelism."
    )
    parser.add_argument(
        "--input",
        type=optional_path,
        default=None,
        help=(
            "Input wide CSV override. When omitted, the trace generator infers it from "
            "--packet-input and the destination mapping parameters."
        ),
    )
    parser.add_argument(
        "--packet-input",
        type=Path,
        default=None,
        help="Time-sorted packet CSV containing sip/dip for source-destination mode.",
    )
    parser.add_argument(
        "--traffic-mode",
        choices=TRAFFIC_MODE_CHOICES,
        default=DEFAULT_TRAFFIC_MODE,
        help="Legacy destination-only sampling or SIP/DIP OD generation.",
    )
    parser.add_argument(
        "--destination-key",
        choices=DESTINATION_KEY_CHOICES,
        default=DEFAULT_DESTINATION_KEY,
        help=(
            "Destination port mapping: complete IP, IP prefix, pure five-tuple ECMP, "
            "or prefix-group ECMP."
        ),
    )
    parser.add_argument(
        "--ecmp-width",
        type=int,
        default=DEFAULT_ECMP_WIDTH,
        help=(
            "Candidate port count for --destination-key prefix-ecmp. "
            f"Default: {DEFAULT_ECMP_WIDTH}"
        ),
    )
    parser.add_argument(
        "--hash-time-slice-us",
        type=int,
        default=DEFAULT_HASH_TIME_SLICE_US,
        help=(
            "Hash time-slice duration in microseconds; 0 disables time slicing. "
            f"Default: {DEFAULT_HASH_TIME_SLICE_US}"
        ),
    )
    parser.add_argument(
        "--results-root",
        type=Path,
        default=DEFAULT_RESULTS_ROOT,
        help="Root for generated trace directories",
    )
    parser.add_argument(
        "--sim-output-root",
        type=Path,
        default=DEFAULT_SIM_OUTPUT_ROOT,
        help="Root for per-run simulation outputs",
    )
    parser.add_argument("--binary", type=Path, default=DEFAULT_BINARY, help="Path to the built star-sim binary")
    parser.add_argument("--topology-yaml", type=Path, default=None, help="Topology YAML passed to the trace scenario")
    parser.add_argument("--link-gbps", type=float, default=100.0, help="Fixed link rate in Gbps")
    parser.add_argument("--start-load-percent", type=float, default=20.0, help="Inclusive start offered load percentage")
    parser.add_argument("--end-load-percent", type=float, default=90.0, help="Inclusive end offered load percentage")
    parser.add_argument("--step-load-percent", type=float, default=10.0, help="Offered load percentage step")
    parser.add_argument("--start-gbps", type=float, default=None, help=argparse.SUPPRESS)
    parser.add_argument("--end-gbps", type=float, default=None, help=argparse.SUPPRESS)
    parser.add_argument("--step-gbps", type=float, default=None, help=argparse.SUPPRESS)
    parser.add_argument("--num-segments", type=int, default=32, help="Number of trace files / ports")
    parser.add_argument("--segments-per-trace", type=int, default=1, help="Number of sampled segments concatenated into each trace file")
    parser.add_argument("--segment-us", type=int, default=1000, help="Segment length in microseconds")
    parser.add_argument("--input-bin-us", type=int, default=10, help="Input bin size in microseconds")
    parser.add_argument("--scale-window-us", type=int, default=1000, help="Scaling window in microseconds")
    parser.add_argument("--min-total-bytes", type=int, default=1, help="Minimum total bytes per segment")
    parser.add_argument("--seed", type=int, default=11, help="Random seed")
    parser.add_argument(
        "--parallel",
        type=int,
        default=35,
        help="Maximum number of concurrent simulations across all selected BMs and loads",
    )
    parser.add_argument("--port-count", type=int, default=32, help="Number of ports / hosts")
    parser.add_argument("--link-delay-us", type=int, default=1, help="One-way link delay in microseconds")
    parser.add_argument("--mtu", type=int, default=1000, help="Link MTU in bytes")
    parser.add_argument("--pkt-size", type=int, default=972, help="UDP payload size in bytes")
    parser.add_argument(
        "--flow-start-mode",
        choices=FLOW_START_MODE_CHOICES,
        default="random",
        help=(
            "Flow start offset mode: random, load-aware, load-aware-incast, or zero. "
            "load-aware uses trace duration times the idle fraction as the total idle budget; "
            "load-aware-incast samples one bounded exponential offset per destination in the "
            "safe completion window using a fixed 95% completion target and gives every flow "
            "to one destination a shared start. "
            "Default: random"
        ),
    )
    parser.add_argument(
        "--flow-start-mean-us",
        type=parse_flow_start_mean_us,
        default="auto",
        metavar="US",
        help=(
            "Random-mode exponential mean or load-aware total idle budget in microseconds; "
            "load-aware-incast passes 0 and computes its bounded safe-window mean internally; "
            "or auto. Default: auto"
        ),
    )
    parser.add_argument(
        "--aggregate",
        action="store_true",
        help="Aggregate all trace bins into one finite flow per source/destination",
    )
    parser.add_argument("--host-queue-mb", type=int, default=64, help="Per-host queue size in MiB")
    parser.add_argument("--drain-guard-us", type=int, default=10000, help="Extra drain time after last event")
    parser.add_argument("--enable-8qos", action="store_true", help="Map UDP destination ports across 8 traffic classes")
    parser.add_argument("--default-traffic-class", type=int, default=7, help="Default traffic class when --enable-8qos is not set")
    parser.add_argument(
        "--bm-default-traffic-class",
        type=parse_bm_default_traffic_class,
        default={},
        help="Comma-separated per-BM override list, for example dt=7,bbm=3",
    )
    parser.add_argument(
        "--bm",
        type=parse_bm_list,
        default=None,
        help=(
            "Comma-separated list of buffer management modes. Overrides the mode-specific "
            "default list."
        ),
    )
    parser.add_argument(
        "--baseline-bm",
        type=parse_bm_list,
        default=None,
        help="BM list used by the baseline enable switch when --bm is omitted.",
    )
    parser.add_argument(
        "--ablation-bm",
        type=parse_bm_list,
        default=None,
        help="BM list used by the ablation enable switch when --bm is omitted.",
    )
    parser.add_argument(
        "--themis-varients-bm",
        type=parse_bm_list,
        default=None,
        help=(
            "Themis SBM variant list used by the variants enable switch when --bm "
            "is omitted."
        ),
    )
    parser.add_argument(
        "--enable-baseline",
        action="store_true",
        help="Include the baseline BM set when --bm is omitted.",
    )
    parser.add_argument(
        "--enable-ablation",
        action="store_true",
        help="Include the ablation BM set when --bm is omitted.",
    )
    parser.add_argument(
        "--enable-themis-varients",
        action="store_true",
        help="Include all Themis SBM variants when --bm is omitted.",
    )
    parser.add_argument(
        "--plot-view",
        action="append",
        type=parse_plot_view,
        default=[],
        metavar="NAME=BM1,BM2",
        help=(
            "Named BM selection used only for plotting. May be repeated and may reference "
            "existing results outside the current --bm simulation set."
        ),
    )
    parser.add_argument("--enable-tracing", action="store_true", help="Enable star-sim tracing")
    parser.add_argument(
        "--summary-parallel",
        type=int,
        default=DEFAULT_SUMMARY_PARALLEL,
        help="Worker count for summary data processing. Default: 2",
    )
    parser.add_argument(
        "--plot-parallel",
        type=int,
        default=DEFAULT_PLOT_PARALLEL,
        help="Worker count inside each concurrent plot stage. Default: 2",
    )
    parser.add_argument(
        "--enable-baseline-plot",
        action="store_true",
        help="Render drop-rate, congested-VOQ, and across-load plots for baseline BMs.",
    )
    parser.add_argument(
        "--enable-ablation-plot",
        action="store_true",
        help=(
            "Render the standard ablation plots and six four-BM module-order "
            "comparisons."
        ),
    )
    parser.add_argument(
        "--enable-themis-varients-plot",
        action="store_true",
        help=(
            "Render drop-rate, congested-VOQ, and across-load plots for all "
            "Themis SBM variants."
        ),
    )
    parser.add_argument(
        "--enable-traffic-analysis-plot",
        action="store_true",
        help="Render flow-size CDF, traffic heatmap, and hotspot plots",
    )
    parser.add_argument(
        "--no-summary-data",
        action="store_true",
        help="Skip the default post-simulation summary CSV generation",
    )
    parser.add_argument(
        "--plot-only",
        action="store_true",
        help="Render requested plots from existing summary CSVs without simulation",
    )
    parser.add_argument(
        "--force-rerun",
        action="store_true",
        help="Replace an incomplete BM/load result or one with an invalid completion marker",
    )
    parser.add_argument(
        "--postprocess",
        action="store_true",
        help="Split traces and render per-run plots after simulation completes",
    )
    parser.add_argument("--skip-generate", action="store_true", help="Skip trace generation and only run simulations")
    parser.add_argument("--dry-run", action="store_true", help="Print commands without executing them")
    parser.add_argument("--progress", action="store_true", help="Pass progress through to trace generation")
    args = parser.parse_args()
    if args.bm is None:
        args.bm = default_bm_set_for_args(args)
    return args


def validate_args(args: argparse.Namespace) -> None:
    plot_views_for(args)
    if args.link_gbps <= 0:
        raise ValueError("link-gbps must be positive")
    if uses_legacy_gbps_range(args):
        if args.start_gbps is None or args.end_gbps is None or args.step_gbps is None:
            raise ValueError("legacy --start-gbps/--end-gbps/--step-gbps must be supplied together")
        if args.start_gbps <= 0:
            raise ValueError("start-gbps must be positive")
        if args.end_gbps < args.start_gbps:
            raise ValueError("end-gbps must be greater than or equal to start-gbps")
        if args.step_gbps <= 0:
            raise ValueError("step-gbps must be positive")
    else:
        if args.start_load_percent <= 0:
            raise ValueError("start-load-percent must be positive")
        if args.end_load_percent < args.start_load_percent:
            raise ValueError("end-load-percent must be greater than or equal to start-load-percent")
        if args.step_load_percent <= 0:
            raise ValueError("step-load-percent must be positive")
    if args.parallel <= 0:
        raise ValueError("parallel must be positive")
    if args.summary_parallel <= 0:
        raise ValueError("summary-parallel must be positive")
    if args.plot_parallel <= 0:
        raise ValueError("plot-parallel must be positive")
    if args.flow_start_mode not in FLOW_START_MODE_CHOICES:
        raise ValueError(
            "flow-start-mode must be random, load-aware, load-aware-incast, or zero"
        )
    if not math.isfinite(args.flow_start_mean_us) or args.flow_start_mean_us < 0.0:
        raise ValueError("flow-start-mean-us must be auto or a positive number")
    if args.flow_start_mode in LOAD_AWARE_FLOW_START_MODES:
        if args.flow_start_mean_us != 0.0:
            raise ValueError("flow-start-mean-us must be auto in load-aware modes")
    if args.flow_start_mode in LOAD_AWARE_IDLE_BUDGET_MODES:
        if any(target.load_percent >= 100.0 for target in iter_targets(args)):
            raise ValueError(
                "load-aware flow start mode requires load percentages below 100"
            )
    elif args.flow_start_mode == "load-aware-incast":
        if any(target.load_percent > 100.0 for target in iter_targets(args)):
            raise ValueError(
                "load-aware-incast flow start mode requires load percentages at most 100"
            )
    if destination_key_for(args) not in DESTINATION_KEY_CHOICES:
        raise ValueError(
            f"destination-key must be one of {', '.join(DESTINATION_KEY_CHOICES)}"
        )
    if ecmp_width_for(args) <= 0:
        raise ValueError("ecmp-width must be positive")
    if (
        destination_key_for(args) == "prefix-ecmp"
        and ecmp_width_for(args) > args.port_count
    ):
        raise ValueError("ecmp-width must not exceed port-count")
    if args.num_segments != args.port_count:
        raise ValueError("num-segments must equal port-count so each source has one trace")
    if args.segments_per_trace <= 0:
        raise ValueError("segments-per-trace must be positive")
    if hash_time_slice_us_for(args) < 0:
        raise ValueError("hash-time-slice-us must be non-negative")
    if args.default_traffic_class < 0:
        raise ValueError("default-traffic-class must be non-negative")
    if getattr(args, "plot_only", False) and not plot_requested(args):
        raise ValueError("--plot-only requires at least one plot enable option")
    if (
        getattr(args, "plot_only", False)
        and not args.dry_run
        and not build_per_load_summary_data_dir(args).is_dir()
    ):
        raise ValueError(
            f"summary data directory does not exist: {build_per_load_summary_data_dir(args)}"
        )
    if traffic_mode_for(args) == "source-destination" and not args.skip_generate:
        packet_input = getattr(args, "packet_input", None)
        if packet_input is None:
            raise ValueError("source-destination mode requires --packet-input")
        if not packet_input.exists():
            raise ValueError(f"packet CSV does not exist: {packet_input}")
    if args.input is not None and not args.input.exists() and not args.skip_generate:
        raise ValueError(f"input CSV does not exist: {args.input}")
    if (
        not args.binary.exists()
        and not args.dry_run
        and not getattr(args, "plot_only", False)
    ):
        raise ValueError(f"binary does not exist: {args.binary}")
    if (
        args.topology_yaml is not None
        and not args.topology_yaml.exists()
        and not getattr(args, "plot_only", False)
    ):
        raise ValueError(f"topology YAML does not exist: {args.topology_yaml}")


def iter_targets(args: argparse.Namespace):
    if uses_legacy_gbps_range(args):
        target = args.start_gbps
        assert target is not None and args.end_gbps is not None and args.step_gbps is not None
        while target <= args.end_gbps + 1e-9:
            yield LoadTarget(load_percent=target / args.link_gbps * 100.0, target_gbps=target)
            target += args.step_gbps
        return

    load_percent = args.start_load_percent
    while load_percent <= args.end_load_percent + 1e-9:
        yield LoadTarget(
            load_percent=load_percent,
            target_gbps=args.link_gbps * load_percent / 100.0,
        )
        load_percent += args.step_load_percent


def build_trace_generate_command(args: argparse.Namespace) -> list[str]:
    cmd = [
        sys.executable,
        str(TRACE_BATCH_SCRIPT),
        "--results-root",
        str(args.results_root),
        "--link-gbps",
        format_number(args.link_gbps),
        "--destination-key",
        destination_key_for(args),
        "--ecmp-width",
        str(ecmp_width_for(args)),
        "--hash-time-slice-us",
        str(hash_time_slice_us_for(args)),
    ]
    if args.input is not None:
        cmd.extend(["--input", str(args.input)])
    if args.packet_input is not None:
        cmd.extend(["--packet-input", str(args.packet_input)])
    if traffic_mode_for(args) == "source-destination":
        cmd.extend(["--traffic-mode", "source-destination"])
    if uses_legacy_gbps_range(args):
        cmd.extend([
            "--start-gbps",
            format_number(args.start_gbps),
            "--end-gbps",
            format_number(args.end_gbps),
            "--step-gbps",
            format_number(args.step_gbps),
        ])
    else:
        cmd.extend([
            "--start-load-percent",
            format_number(args.start_load_percent),
            "--end-load-percent",
            format_number(args.end_load_percent),
            "--step-load-percent",
            format_number(args.step_load_percent),
        ])
    cmd.extend([
        "--num-segments",
        str(args.num_segments),
        "--segments-per-trace",
        str(args.segments_per_trace),
        "--segment-us",
        str(args.segment_us),
        "--input-bin-us",
        str(args.input_bin_us),
        "--scale-window-us",
        str(args.scale_window_us),
        "--min-total-bytes",
        str(args.min_total_bytes),
        "--seed",
        str(args.seed),
        "--port-count",
        str(args.port_count),
    ])
    if args.progress:
        cmd.append("--progress")
    return cmd


def load_dir_name(target: LoadTarget) -> str:
    return trace_load_dir_name(target.load_percent)


def build_run_dir(args: argparse.Namespace, target: LoadTarget, bm: str) -> Path:
    return build_run_data_root(args) / bm / load_dir_name(target)


def build_run_grid(args: argparse.Namespace) -> list[tuple[str, LoadTarget]]:
    return [(bm, target) for bm in args.bm for target in iter_targets(args)]


def run_metadata_for_bm(bm: str) -> dict[str, object] | None:
    bm = normalize_bm_name(bm)
    parameters = themis_case_parameters(bm)
    if parameters is None:
        return None
    swap_out_alpha, swap_in_alpha = parameters
    return {
        "case_id": bm,
        "family": "themis-sbm",
        "base_bm": bm,
        "simulator_bm": bm,
        "swap_out_alpha": format_number(swap_out_alpha),
        "swap_in_alpha": format_number(swap_in_alpha),
        "view_hint": "themis-varients",
    }


def build_sim_command(args: argparse.Namespace, target: LoadTarget, bm: str) -> list[str]:
    bm = normalize_bm_name(bm)
    default_traffic_class = args.bm_default_traffic_class.get(bm, args.default_traffic_class)
    test_name = infer_test_name(args.binary)
    flow_start_mode, flow_start_value_us = flow_start_parameters_for(args, target)
    cmd = [
        str(args.binary),
        f"--CsvDir={trace_output_dir_for_args(args, target)}",
        f"--SimName={test_name}",
        f"--OutputDir={build_run_dir(args, target, bm)}",
        f"--PortRateGbps={format_number(args.link_gbps)}",
        f"--PortCount={args.port_count}",
        f"--LinkDelayUs={args.link_delay_us}",
        f"--Mtu={args.mtu}",
        f"--PktSize={args.pkt_size}",
        f"--HostQueueMb={args.host_queue_mb}",
        f"--DrainGuardUs={args.drain_guard_us}",
        f"--Enable8Qos={1 if args.enable_8qos else 0}",
        f"--DefaultTrafficClass={default_traffic_class}",
        f"--FlowStartMode={flow_start_mode}",
        f"--FlowStartMeanUs={format_number(flow_start_value_us)}",
        f"--Aggregate={1 if args.aggregate else 0}",
        f"--bm={bm}",
        f"--EnableTracing={1 if args.enable_tracing else 0}",
    ]
    if args.topology_yaml is not None:
        cmd.append(f"--TopologyYaml={args.topology_yaml}")
    return cmd


@functools.lru_cache(maxsize=None)
def file_sha256(path: Path) -> str:
    digest = hashlib.sha256()
    with path.open("rb") as handle:
        for chunk in iter(lambda: handle.read(1024 * 1024), b""):
            digest.update(chunk)
    return digest.hexdigest()


@functools.lru_cache(maxsize=None)
def directory_sha256(path: Path) -> str:
    digest = hashlib.sha256()
    for candidate in sorted(item for item in path.rglob("*") if item.is_file()):
        digest.update(str(candidate.relative_to(path)).encode("utf-8"))
        digest.update(b"\0")
        digest.update(file_sha256(candidate).encode("ascii"))
        digest.update(b"\0")
    return digest.hexdigest()


def simulation_manifest(
    args: argparse.Namespace, target: LoadTarget, bm: str, cmd: list[str]
) -> dict[str, object]:
    trace_dir = trace_output_dir_for_args(args, target)
    payload: dict[str, object] = {
        "schema": 1,
        "bm": bm,
        "load_percent": target.load_percent,
        "target_gbps": target.target_gbps,
        "command": [part for part in cmd if not part.startswith("--OutputDir=")],
        "binary_sha256": file_sha256(args.binary),
        "trace_dir": str(trace_dir.resolve()),
        "trace_sha256": directory_sha256(trace_dir),
        "topology_sha256": (
            file_sha256(args.topology_yaml) if args.topology_yaml is not None else None
        ),
    }
    encoded = json.dumps(payload, sort_keys=True, separators=(",", ":")).encode("utf-8")
    payload["signature"] = hashlib.sha256(encoded).hexdigest()
    return payload


def completion_marker_path(run_dir: Path) -> Path:
    return run_dir / "run-complete.json"


def prepare_run_target(
    args: argparse.Namespace, target: LoadTarget, bm: str, cmd: list[str]
) -> tuple[dict[str, object], bool]:
    """Return the expected manifest and whether a completed run can be reused."""

    run_dir = build_run_dir(args, target, bm)
    expected = simulation_manifest(args, target, bm, cmd)
    marker = completion_marker_path(run_dir)
    if marker.is_file():
        try:
            existing = json.loads(marker.read_text(encoding="utf-8"))
        except (OSError, json.JSONDecodeError) as error:
            if not getattr(args, "force_rerun", False):
                raise RuntimeError(f"invalid completion marker {marker}: {error}") from error
        else:
            if existing.get("signature") == expected["signature"]:
                return expected, True
            shutil.rmtree(run_dir)
            return expected, False
    elif run_dir.exists() and any(run_dir.iterdir()) and not getattr(args, "force_rerun", False):
        raise RuntimeError(
            f"existing run is incomplete or predates completion markers: {run_dir}; "
            "pass --force-rerun to replace it"
        )

    if run_dir.exists() and getattr(args, "force_rerun", False):
        shutil.rmtree(run_dir)
    return expected, False


def build_summary_data_command(
    args: argparse.Namespace,
    test_name: str,
    bms: list[str] | None = None,
) -> list[str]:
    selected_bms = list(summary_data_bms(args) if bms is None else bms)
    cmd = [
        sys.executable,
        str(SUMMARY_DATA_SCRIPT),
        "--results-root",
        str(build_run_data_root(args)),
        "--output-dir",
        str(build_summary_data_root(args)),
        "--unified-layout",
        "--segment-us",
        str(trace_duration_us(args)),
        "--input-bin-us",
        str(args.input_bin_us),
        "--link-gbps",
        format_number(args.link_gbps),
        "--port-count",
        str(args.port_count),
        "--bm",
        ",".join(selected_bms),
        "--test-name",
        test_name,
        "--parallel",
        str(args.summary_parallel),
        "--log-level",
        "INFO",
    ]
    return cmd


def view_plot_enabled(args: argparse.Namespace, view_name: str) -> bool:
    """Return whether common summary plots are enabled for *view_name*."""

    flag_name = PLOT_VIEW_ENABLE_FLAGS.get(view_name)
    if flag_name is None:
        return False
    return bool(getattr(args, flag_name, False))


def requested_summary_plot_stages(
    args: argparse.Namespace, view_name: str | None = None
) -> list[tuple[str, str]]:
    """Return requested summary stages, optionally for one named view."""

    stages: list[tuple[str, str]] = []
    if args.enable_traffic_analysis_plot and view_name in (
        None,
        TRAFFIC_ANALYSIS_VIEW,
    ):
        stages.append(("flow-size-cdf", "--flow-size-cdf"))
        stages.append(("heatmap", "--heatmap"))
    common_enabled = (
        bool(selected_plot_view_flags(args))
        if view_name is None
        else view_plot_enabled(args, view_name)
    )
    if common_enabled:
        stages.extend(
            [
                ("drop-rate", "--drop-rate"),
                ("congested-voq", "--congested-voq"),
                ("across-load", "--across-load"),
            ]
        )
    if args.enable_ablation_plot and view_name in (None, "ablation"):
        stages.append(("ablation-comparisons", "--ablation-comparisons"))
    return stages


def build_summary_plot_jobs(
    args: argparse.Namespace,
) -> list[tuple[str, list[str], str | None]]:
    """Build plot jobs for algorithm views and one traffic-analysis view."""

    jobs: list[tuple[str, list[str], str | None]] = []
    views = plot_views_for(args)
    for view_name, selected_bms in views:
        for stage_name, stage_flag in requested_summary_plot_stages(args, view_name):
            if stage_name.startswith("ablation-") and view_name != "ablation":
                continue
            plot_stage_name = (
                stage_name
                if view_name == "unified" or stage_name.startswith(f"{view_name}-")
                else f"{view_name}-{stage_name}"
            )
            jobs.append(
                (
                    plot_stage_name,
                    build_summary_plot_command(
                        args,
                        stage_flag,
                        selected_bms,
                        view_name,
                    ),
                    view_name,
                )
            )

    if args.enable_traffic_analysis_plot:
        traffic_analysis_bms = summary_data_bms(args)
        for stage_name, stage_flag in requested_summary_plot_stages(
            args, TRAFFIC_ANALYSIS_VIEW
        ):
            jobs.append(
                (
                    f"{TRAFFIC_ANALYSIS_VIEW}-{stage_name}",
                    build_summary_plot_command(
                        args,
                        stage_flag,
                        traffic_analysis_bms,
                        TRAFFIC_ANALYSIS_VIEW,
                    ),
                    TRAFFIC_ANALYSIS_VIEW,
                )
            )
    return jobs


def build_summary_plot_command(
    args: argparse.Namespace,
    stage_flag: str,
    bms: list[str] | None = None,
    summary_group: str | None = None,
) -> list[str]:
    valid_flags = {flag for _, flag in requested_summary_plot_stages(args)}
    if stage_flag not in valid_flags:
        raise ValueError(f"summary plot stage is not requested: {stage_flag}")
    selected_bms = args.bm if bms is None else bms
    view_name = summary_group or "unified"
    cmd = [
        sys.executable,
        str(SUMMARY_OUTPUT_PLOT_SCRIPT),
        "--data-dir",
        str(build_per_load_summary_data_dir(args)),
        "--image-root",
        str(build_plot_view_dir(args, view_name)),
        "--parallel",
        str(args.plot_parallel),
        "--bm",
        ",".join(selected_bms),
        "--group",
        view_name,
        "--scenario",
        scenario_dir_name(args),
        stage_flag,
    ]
    return cmd


def run_command(
    cmd: list[str],
    log_path: Path | None = None,
    metadata: Mapping[str, object] | None = None,
) -> None:
    if log_path is None:
        subprocess.run(cmd, check=True, cwd=REPO_ROOT)
        return

    log_path.parent.mkdir(parents=True, exist_ok=True)
    with log_path.open("w", encoding="utf-8") as handle:
        if metadata:
            handle.write("[metadata]\n")
            for key, value in metadata.items():
                handle.write(f"{key}={value}\n")
            handle.write("\n")
        handle.write("[command]\n")
        handle.write(" ".join(shlex.quote(part) for part in cmd))
        handle.write("\n\n")
        handle.write(f"[cwd]\n{REPO_ROOT}\n\n")
        handle.write("[output]\n")
        handle.flush()
        try:
            subprocess.run(
                cmd,
                check=True,
                cwd=REPO_ROOT,
                stdout=handle,
                stderr=subprocess.STDOUT,
            )
        except subprocess.CalledProcessError as exc:
            handle.write("\n[failed]\n")
            handle.write(f"returncode={exc.returncode}\n")
            handle.flush()
            raise


def run_command_forwarding_stages(cmd: list[str], log_path: Path) -> None:
    log_path.parent.mkdir(parents=True, exist_ok=True)
    with log_path.open("w", encoding="utf-8") as handle:
        handle.write("[command]\n")
        handle.write(" ".join(shlex.quote(part) for part in cmd))
        handle.write("\n\n")
        handle.write(f"[cwd]\n{REPO_ROOT}\n\n")
        handle.write("[output]\n")
        handle.flush()

        process = subprocess.Popen(
            cmd,
            cwd=REPO_ROOT,
            stdout=subprocess.PIPE,
            stderr=subprocess.STDOUT,
            text=True,
        )
        assert process.stdout is not None
        for line in process.stdout:
            handle.write(line)
            handle.flush()
            if line.startswith("[stage:"):
                print(line, end="", flush=True)

        returncode = process.wait()
        if returncode != 0:
            handle.write("\n[failed]\n")
            handle.write(f"returncode={returncode}\n")
            handle.flush()
            raise subprocess.CalledProcessError(returncode, cmd)


def append_log(log_path: Path, message: str) -> None:
    log_path.parent.mkdir(parents=True, exist_ok=True)
    with log_path.open("a", encoding="utf-8") as handle:
        handle.write(message)
        if not message.endswith("\n"):
            handle.write("\n")


def plot_if_exists(input_file: Path, output_file: Path, x_axis: str, y_axes: list[str], title: str) -> None:
    if not input_file.is_file():
        return
    output_file.parent.mkdir(parents=True, exist_ok=True)
    subprocess.run(
        [
            sys.executable,
            str(PLOT_SCRIPT),
            "-f",
            str(input_file),
            "-x",
            x_axis,
            "-y",
            *y_axes,
            "-o",
            str(output_file),
            "--title",
            title,
        ],
        check=True,
    )


def split_stats_if_exists(stats_dir: Path, stats_name: str, keys: list[str], test_name: str) -> None:
    input_file = stats_dir / f"{stats_name}-{test_name}.csv"
    if not input_file.is_file():
        return
    subprocess.run(
        [
            sys.executable,
            str(SPLIT_SCRIPT),
            "-t",
            test_name,
            "-s",
            stats_name,
            "-k",
            *keys,
            "-d",
            str(stats_dir),
        ],
        check=True,
    )


def postprocess_run(run_dir: Path, test_name: str, plots_dir: Path | None = None) -> None:
    plots_dir = plots_dir or run_dir / "plots"
    stats_dir = run_dir / "stats"
    port_dir = run_dir / "port"
    sram_dir = run_dir / "sram"
    dram_dir = run_dir / "dram"
    wbuffer_dir = run_dir / "wbuffer"

    split_stats_if_exists(stats_dir, "voq-stats", ["port", "priority"], test_name)
    split_stats_if_exists(stats_dir, "packet-read-latency", ["port"], test_name)
    split_stats_if_exists(run_dir, "egress-buffer-usage", ["port"], test_name)

    for file in stats_dir.glob(f"voq-stats-{test_name}-port-*-priority-*.csv"):
        suffix = file.stem.removeprefix(f"voq-stats-{test_name}-")
        plot_if_exists(
            file,
            plots_dir / f"voq-buffered-pkts-{suffix}.png",
            "time",
            ["sram_buffered_pkts", "dram_buffered_pkts", "total_buffered_pkts"],
            f"voq-buffered-pkts-{suffix}",
        )
        plot_if_exists(
            file,
            plots_dir / f"voq-buffered-bytes-{suffix}.png",
            "time",
            ["sram_buffered_bytes", "dram_buffered_bytes", "total_buffered_bytes"],
            f"voq-buffered-bytes-{suffix}",
        )
        plot_if_exists(
            file,
            plots_dir / f"voq-drop-bytes-{suffix}.png",
            "time",
            ["total_dropped_bytes"],
            f"voq-drop-bytes-{suffix}",
        )
        plot_if_exists(
            file,
            plots_dir / f"voq-drop-pkts-{suffix}.png",
            "time",
            ["total_dropped_pkts"],
            f"voq-drop-pkts-{suffix}",
        )

    plot_if_exists(
        run_dir / f"tm-stats-{test_name}.csv",
        plots_dir / "tm-buffer-bytes.png",
        "time",
        ["sram_buffered_bytes", "dram_buffered_bytes", "total_buffered_bytes"],
        "tm-buffer-bytes",
    )
    plot_if_exists(
        run_dir / f"tm-stats-{test_name}.csv",
        plots_dir / "tm-buffer-pkts.png",
        "time",
        ["sram_buffered_pkts", "dram_buffered_pkts", "total_buffered_pkts"],
        "tm-buffer-pkts",
    )
    plot_if_exists(
        run_dir / f"tm-stats-{test_name}.csv",
        plots_dir / "tm-drop-bytes.png",
        "time",
        ["total_dropped_bytes"],
        "tm-drop-bytes",
    )
    plot_if_exists(
        run_dir / f"tm-stats-{test_name}.csv",
        plots_dir / "tm-drop-pkts.png",
        "time",
        ["total_dropped_pkts"],
        "tm-drop-pkts",
    )

    plot_if_exists(
        sram_dir / f"sram-buffer-usage-{test_name}.csv",
        plots_dir / "sram-usage.png",
        "time",
        ["allocated_sram_bytes"],
        "sram-usage",
    )
    plot_if_exists(
        sram_dir / f"sram-throughput-{test_name}.csv",
        plots_dir / "sram-throughput.png",
        "end",
        ["read_rate", "write_rate", "total_rate"],
        "sram-throughput",
    )
    plot_if_exists(
        dram_dir / f"dram-buffer-usage-{test_name}.csv",
        plots_dir / "dram-usage.png",
        "time",
        ["allocated_dram_bytes"],
        "dram-usage",
    )
    plot_if_exists(
        dram_dir / f"dram-throughput-{test_name}.csv",
        plots_dir / "dram-throughput.png",
        "end",
        ["read_rate", "write_rate", "total_rate"],
        "dram-throughput",
    )
    plot_if_exists(
        wbuffer_dir / f"wcache-usage-{test_name}.csv",
        plots_dir / "wcache-usage.png",
        "time",
        ["allocated_wbuffer_bytes"],
        "wcache-usage",
    )
    plot_if_exists(
        wbuffer_dir / f"wcache-throughput-{test_name}.csv",
        plots_dir / "wcache-throughput.png",
        "end",
        ["read_rate", "write_rate", "total_rate"],
        "wcache-throughput",
    )

    for file in port_dir.glob(f"port-throughput-{test_name}-port-*.csv"):
        port = file.stem.rsplit("-port-", 1)[-1]
        plot_if_exists(
            file,
            plots_dir / f"port-{port}-throughput.png",
            "end",
            ["send_rate"],
            f"port-{port}-throughput",
        )

    for file in stats_dir.glob(f"packet-read-latency-{test_name}-port-*.csv"):
        port = file.stem.rsplit("-port-", 1)[-1]
        plot_if_exists(
            file,
            plots_dir / f"packet-read-latency-port-{port}.png",
            "time",
            ["delay", "queuing_delay", "memory_delay", "actual_delay"],
            f"packet-read-latency-port-{port}",
        )

    plot_if_exists(
        stats_dir / f"dram-scheduler-stats-{test_name}.csv",
        plots_dir / "dram-scheduler-stats.png",
        "time",
        [
            "recv_write_bytes",
            "recv_write_pkts",
            "issue_write_bytes",
            "issue_write_pkts",
            "cancel_write_bytes",
            "cancel_write_pkts",
            "recv_read_bytes",
            "recv_read_pkts",
            "issue_read_bytes",
            "issue_read_pkts",
            "forward_read_bytes",
            "forward_read_pkts",
        ],
        "dram-scheduler-stats",
    )

    for file in run_dir.glob(f"egress-buffer-usage-{test_name}-port-*.csv"):
        port = file.stem.rsplit("-port-", 1)[-1]
        plot_if_exists(
            file,
            plots_dir / f"egress-buffer-usage-port-{port}.png",
            "time",
            ["egress_buffer_usage"],
            f"egress-buffer-usage-port-{port}",
        )


def run_one_target(
    cmd: list[str],
    log_path: Path,
    metadata: Mapping[str, object] | None = None,
    completion_marker: Path | None = None,
) -> None:
    run_command(cmd, log_path, metadata)
    if completion_marker is not None and metadata is not None:
        completed = dict(metadata)
        completed["completed_at"] = datetime.now(timezone.utc).isoformat()
        completion_marker.parent.mkdir(parents=True, exist_ok=True)
        temporary = completion_marker.with_suffix(".tmp")
        temporary.write_text(
            json.dumps(completed, indent=2, sort_keys=True) + "\n", encoding="utf-8"
        )
        temporary.replace(completion_marker)


def postprocess_one_run(
    run_dir: Path, test_name: str, log_path: Path, plot_dir: Path
) -> None:
    append_log(log_path, "[postprocess] splitting and plotting traces")
    postprocess_run(run_dir, test_name, plot_dir)


def run_summary_pipeline(
    args: argparse.Namespace, test_name: str, process_data: bool = True
) -> None:
    log_dir = build_summary_stage_log_dir(args)
    data_output_dir = build_summary_data_root(args)
    data_log = log_dir / "data-processing.log"
    if process_data and summary_data_requested(args):
        data_cmd = build_summary_data_command(args, test_name)
        data_started_at = time.monotonic()
        print_stage(
            args,
            "summary-data-processing",
            "start",
            workers=args.summary_parallel,
            output=data_output_dir,
            log=data_log,
        )
        print(" ".join(data_cmd), flush=True)
        try:
            run_command(data_cmd, data_log)
        except Exception:
            print_stage(
                args,
                "summary-data-processing",
                "failed",
                elapsed_s=elapsed_seconds(data_started_at),
                output=data_output_dir,
                log=data_log,
            )
            raise
        print_stage(
            args,
            "summary-data-processing",
            "done",
            elapsed_s=elapsed_seconds(data_started_at),
            output=data_output_dir,
            log=data_log,
        )

    if not plot_requested(args):
        return
    if not process_data and not build_per_load_summary_data_dir(args).is_dir():
        raise RuntimeError(
            f"summary data directory does not exist: {build_per_load_summary_data_dir(args)}"
        )

    plot_jobs = [
        (
            plot_stage_name,
            plot_cmd,
            log_dir / f"plot-{plot_stage_name}.log",
        )
        for plot_stage_name, plot_cmd, _ in build_summary_plot_jobs(args)
    ]
    plot_root = build_scenario_output_dir(args) / "plots"
    plotting_started_at = time.monotonic()
    print_stage(
        args,
        "summary-plotting",
        "start",
        workers=args.plot_parallel,
        parallel_stages=len(plot_jobs),
        stages=",".join(stage_name for stage_name, _, _ in plot_jobs),
        output=plot_root,
        log_dir=log_dir,
    )
    for stage_name, plot_cmd, plot_log in plot_jobs:
        print(
            f"[plot-stage] name={stage_name} log={plot_log}",
            flush=True,
        )
        print(" ".join(plot_cmd), flush=True)

    failures: list[tuple[str, Path]] = []
    with ThreadPoolExecutor(max_workers=len(plot_jobs)) as executor:
        in_flight = {
            executor.submit(run_command_forwarding_stages, plot_cmd, plot_log): (
                stage_name,
                plot_log,
            )
            for stage_name, plot_cmd, plot_log in plot_jobs
        }
        done, _ = wait(in_flight)
        for future in done:
            stage_name, plot_log = in_flight[future]
            try:
                future.result()
            except Exception:
                failures.append((stage_name, plot_log))

    if failures:
        failed_stages = ",".join(stage_name for stage_name, _ in sorted(failures))
        print_stage(
            args,
            "summary-plotting",
            "failed",
            elapsed_s=elapsed_seconds(plotting_started_at),
            failed_stages=failed_stages,
            output=plot_root,
            log_dir=log_dir,
        )
        raise RuntimeError(f"summary plot stages failed: {failed_stages}")
    print_stage(
        args,
        "summary-plotting",
        "done",
        elapsed_s=elapsed_seconds(plotting_started_at),
        output=plot_root,
        log_dir=log_dir,
    )


def postprocess_all_runs(args: argparse.Namespace, grid: list[tuple[str, LoadTarget]], test_name: str) -> None:
    if not args.enable_tracing or not args.postprocess:
        return

    started_at = time.monotonic()
    print_stage(
        args,
        "postprocess",
        "start",
        runs=len(grid),
        parallel=args.parallel,
        output=build_scenario_output_dir(args),
    )
    failures: list[tuple[str, LoadTarget]] = []
    with ThreadPoolExecutor(max_workers=args.parallel) as executor:
        in_flight: dict = {}
        grid_iter = iter(grid)

        while True:
            while len(in_flight) < args.parallel:
                try:
                    bm, target = next(grid_iter)
                except StopIteration:
                    break
                run_dir = build_run_dir(args, target, bm)
                print(f"[postprocess] {log_context(args)} bm={bm} load={format_number(target.load_percent)}% target={format_number(target.target_gbps)}Gbps", flush=True)
                future = executor.submit(
                    postprocess_one_run,
                    run_dir,
                    test_name,
                    build_run_log_path(args, target, bm),
                    build_scenario_output_dir(args)
                    / "plots"
                    / "per-run"
                    / bm
                    / load_dir_name(target),
                )
                in_flight[future] = (bm, target)

            if not in_flight:
                break

            done, _ = wait(in_flight.keys(), return_when=FIRST_COMPLETED)
            for future in done:
                bm, target = in_flight.pop(future)
                try:
                    future.result()
                    print(f"[postprocess-done] {log_context(args)} bm={bm} load={format_number(target.load_percent)}% target={format_number(target.target_gbps)}Gbps", flush=True)
                except Exception:
                    failures.append((bm, target))
                    print(f"[postprocess-failed] {log_context(args)} bm={bm} load={format_number(target.load_percent)}% target={format_number(target.target_gbps)}Gbps", file=sys.stderr, flush=True)

    if failures:
        formatted = ", ".join(f"{bm}@{format_number(target.load_percent)}%/{format_number(target.target_gbps)}Gbps" for bm, target in sorted(failures, key=lambda item: (item[0], item[1].target_gbps)))
        print_stage(
            args,
            "postprocess",
            "failed",
            elapsed_s=elapsed_seconds(started_at),
            runs=len(grid),
            failures=len(failures),
            failed_runs=formatted,
        )
        raise RuntimeError(f"postprocess failed for: {formatted}")

    print_stage(
        args,
        "postprocess",
        "done",
        elapsed_s=elapsed_seconds(started_at),
        runs=len(grid),
        output=build_scenario_output_dir(args),
    )


def run_simulations(args: argparse.Namespace, grid: list[tuple[str, LoadTarget]], test_name: str) -> None:
    started_at = time.monotonic()
    output_dir = build_scenario_output_dir(args)
    output_dir.mkdir(parents=True, exist_ok=True)
    print_stage(
        args,
        "simulation",
        "start",
        runs=len(grid),
        parallel=args.parallel,
        output=output_dir,
        dry_run=int(args.dry_run),
    )

    if args.dry_run:
        for bm, target in grid:
            cmd = build_sim_command(args, target, bm)
            print(f"[run] {log_context(args)} bm={bm} link={format_number(args.link_gbps)}Gbps load={format_number(target.load_percent)}% target={format_number(target.target_gbps)}Gbps", flush=True)
            print(" ".join(cmd), flush=True)
        if summary_data_requested(args):
            print_stage(
                args,
                "summary-data-processing",
                "planned",
                workers=args.summary_parallel,
                output=build_summary_data_root(args),
            )
            print(" ".join(build_summary_data_command(args, test_name)), flush=True)
        if plot_requested(args):
            plot_jobs = [
                (
                    plot_stage_name,
                    plot_cmd,
                    build_summary_stage_log_dir(args)
                    / f"plot-{plot_stage_name}.log",
                )
                for plot_stage_name, plot_cmd, _ in build_summary_plot_jobs(args)
            ]
            print_stage(
                args,
                "summary-plotting",
                "planned",
                workers=args.plot_parallel,
                parallel_stages=len(plot_jobs),
                stages=",".join(stage_name for stage_name, _, _ in plot_jobs),
                output=build_scenario_output_dir(args) / "plots",
                log_dir=build_summary_stage_log_dir(args),
            )
            for stage_name, plot_cmd, plot_log in plot_jobs:
                print_stage(
                    args,
                    f"summary-plot-{stage_name}",
                    "planned",
                    log=plot_log,
                )
                print(" ".join(plot_cmd), flush=True)
        if args.enable_tracing and args.postprocess:
            print_stage(
                args,
                "postprocess",
                "planned",
                runs=len(grid),
                parallel=args.parallel,
                output=output_dir,
            )
            for bm, target in grid:
                print(f"[postprocess] {log_context(args)} bm={bm} load={format_number(target.load_percent)}% target={format_number(target.target_gbps)}Gbps", flush=True)
        print_stage(
            args,
            "simulation",
            "done",
            elapsed_s=elapsed_seconds(started_at),
            runs=len(grid),
            output=output_dir,
            dry_run=1,
        )
        return

    failures: list[tuple[str, LoadTarget]] = []
    with ThreadPoolExecutor(max_workers=args.parallel) as executor:
        in_flight: dict = {}
        grid_iter = iter(grid)

        while True:
            while len(in_flight) < args.parallel:
                try:
                    bm, target = next(grid_iter)
                except StopIteration:
                    break
                run_dir = build_run_dir(args, target, bm)
                cmd = build_sim_command(args, target, bm)
                manifest, reused = prepare_run_target(args, target, bm, cmd)
                if reused:
                    print(
                        f"[reused] {log_context(args)} bm={bm} "
                        f"load={format_number(target.load_percent)}% "
                        f"target={format_number(target.target_gbps)}Gbps",
                        flush=True,
                    )
                    continue
                print(f"[run] {log_context(args)} bm={bm} link={format_number(args.link_gbps)}Gbps load={format_number(target.load_percent)}% target={format_number(target.target_gbps)}Gbps", flush=True)
                print(" ".join(cmd), flush=True)
                metadata = dict(manifest)
                bm_metadata = run_metadata_for_bm(bm)
                if bm_metadata:
                    metadata.update(bm_metadata)
                future = executor.submit(
                    run_one_target,
                    cmd,
                    build_run_log_path(args, target, bm),
                    metadata,
                    completion_marker_path(run_dir),
                )
                in_flight[future] = (bm, target)

            if not in_flight:
                break

            done, _ = wait(in_flight.keys(), return_when=FIRST_COMPLETED)
            for future in done:
                bm, target = in_flight.pop(future)
                try:
                    future.result()
                    print(f"[done] {log_context(args)} bm={bm} load={format_number(target.load_percent)}% target={format_number(target.target_gbps)}Gbps", flush=True)
                except Exception:
                    failures.append((bm, target))
                    run_dir = build_run_dir(args, target, bm)
                    print(
                        f"[failed] {log_context(args)} bm={bm} load={format_number(target.load_percent)}% "
                        f"target={format_number(target.target_gbps)}Gbps "
                        f"log={build_run_log_path(args, target, bm)}",
                        file=sys.stderr,
                        flush=True,
                    )

    if failures:
        formatted = ", ".join(f"{bm}@{format_number(target.load_percent)}%/{format_number(target.target_gbps)}Gbps" for bm, target in sorted(failures, key=lambda item: (item[0], item[1].target_gbps)))
        print_stage(
            args,
            "simulation",
            "failed",
            elapsed_s=elapsed_seconds(started_at),
            runs=len(grid),
            failures=len(failures),
            failed_runs=formatted,
            output=output_dir,
        )
        raise RuntimeError(f"simulations failed for: {formatted}")

    print_stage(
        args,
        "simulation",
        "done",
        elapsed_s=elapsed_seconds(started_at),
        runs=len(grid),
        output=output_dir,
    )


def main() -> int:
    pipeline_started_at = time.monotonic()
    args = parse_args()
    validate_args(args)
    test_name = infer_test_name(args.binary)
    grid = [] if args.plot_only else build_run_grid(args)
    print_stage(
        args,
        "pipeline",
        "start",
        bms=",".join(args.bm),
        runs=len(grid),
        parallel=args.parallel,
        summary_parallel=args.summary_parallel,
        plot_parallel=args.plot_parallel,
        output=build_scenario_output_dir(args),
        tracing=int(args.enable_tracing),
        postprocess=int(args.postprocess),
        enable_baseline=int(args.enable_baseline),
        enable_ablation=int(args.enable_ablation),
        enable_themis_varients=int(args.enable_themis_varients),
        enable_baseline_plot=int(args.enable_baseline_plot),
        enable_ablation_plot=int(args.enable_ablation_plot),
        enable_themis_varients_plot=int(args.enable_themis_varients_plot),
        enable_traffic_analysis_plot=int(args.enable_traffic_analysis_plot),
        dry_run=int(args.dry_run),
    )

    if getattr(args, "plot_only", False):
        if args.dry_run:
            for stage_name, plot_cmd, _ in build_summary_plot_jobs(args):
                print_stage(args, f"summary-plot-{stage_name}", "planned")
                print(" ".join(plot_cmd), flush=True)
        else:
            run_summary_pipeline(args, test_name, process_data=False)
        print_stage(
            args,
            "pipeline",
            "done",
            elapsed_s=elapsed_seconds(pipeline_started_at),
            runs=0,
            output=build_scenario_output_dir(args) / "plots",
        )
        return 0

    if not args.skip_generate:
        trace_started_at = time.monotonic()
        generate_cmd = build_trace_generate_command(args)
        print_stage(
            args,
            "trace-generation",
            "start",
            input=args.input if args.input is not None else "auto",
            output=args.results_root,
        )
        print(" ".join(generate_cmd), flush=True)
        try:
            if not args.dry_run:
                run_command(generate_cmd)
        except Exception:
            print_stage(
                args,
                "trace-generation",
                "failed",
                elapsed_s=elapsed_seconds(trace_started_at),
                output=args.results_root,
            )
            raise
        print_stage(
            args,
            "trace-generation",
            "done",
            elapsed_s=elapsed_seconds(trace_started_at),
            output=args.results_root,
        )

    run_simulations(args, grid, test_name)
    if not args.dry_run:
        run_summary_pipeline(args, test_name)
        postprocess_all_runs(args, grid, test_name)
    print_stage(
        args,
        "pipeline",
        "done",
        elapsed_s=elapsed_seconds(pipeline_started_at),
        runs=len(grid),
        output=build_scenario_output_dir(args),
    )
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
