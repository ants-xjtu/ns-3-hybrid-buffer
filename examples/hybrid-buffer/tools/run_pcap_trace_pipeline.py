#!/usr/bin/env python3

import argparse
import math
import re
import shlex
import subprocess
import sys
import time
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

# Must stay in sync with ConfigBufferManagement() in
# examples/hybrid-buffer/star-sim-backbone-tests/star-sim-backbone-trace.cc
VALID_BMS = ("dt-sram", "dt", "bbm", "occamy", "pushout", "themis", "themis-portwise", "dt-spill", "dt-bandwidth-aware", "dt-proactive", "bbm-reactive", "bbm-pushout", "bbm-bandwidth-agnostic")
LEGACY_BM_ALIASES = {
    "bbm-no-bandwidth": "bbm-bandwidth-agnostic",
    "dt-evict": "dt",
}
COMPARISON_BMS = ("dt", "bbm", "occamy", "pushout", "themis", "themis-portwise")
# The sweep labels are result-directory labels, not additional simulator BMs.
# Keep the exact pairs here so both the command builder and the summary stages
# use a stable, human-readable name without relying on floating-point parsing.
THEMIS_SWEEP_CASES = {
    "pw-o8-i1": (8.0, 1.0),
    "pw-o8-i0p5": (8.0, 0.5),
    "pw-o8-i0p25": (8.0, 0.25),
    "pw-o8-i0p125": (8.0, 0.125),
    "pw-o4-i1": (4.0, 1.0),
    "pw-o4-i0p5": (4.0, 0.5),
    "pw-o4-i0p25": (4.0, 0.25),
    "pw-o4-i0p125": (4.0, 0.125),
    "pw-o2-i1": (2.0, 1.0),
    "pw-o2-i0p5": (2.0, 0.5),
    "pw-o2-i0p25": (2.0, 0.25),
    "pw-o2-i0p125": (2.0, 0.125),
}
THEMIS_SWEEP_GROUPS = {
    "fixed-out-o8": ("pw-o8-i1", "pw-o8-i0p5", "pw-o8-i0p25", "pw-o8-i0p125"),
    "fixed-out-o4": ("pw-o4-i1", "pw-o4-i0p5", "pw-o4-i0p25", "pw-o4-i0p125"),
    "fixed-out-o2": ("pw-o2-i1", "pw-o2-i0p5", "pw-o2-i0p25", "pw-o2-i0p125"),
}
THEMIS_SWEEP_BMS = tuple(THEMIS_SWEEP_CASES) + ("themis",)
GLOBAL_SUMMARY_PLOT_STAGES = frozenset(("drop-rate",))
DEFAULT_TRAFFIC_MODE = "destination-only"
TRAFFIC_MODE_CHOICES = ("destination-only", "source-destination")
DEFAULT_DESTINATION_KEY = "ip"
DESTINATION_KEY_CHOICES = ("ip", "prefix", "pure-ecmp", "prefix-ecmp")
DEFAULT_ECMP_WIDTH = 8
DEFAULT_HASH_TIME_SLICE_US = 0
DEFAULT_SUMMARY_PARALLEL = 2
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

    return value in THEMIS_SWEEP_CASES


def themis_case_parameters(value: str) -> tuple[float, float] | None:
    """Return (swap-out alpha, swap-in alpha) for a sweep label."""

    return THEMIS_SWEEP_CASES.get(value)


def summary_bm_groups(args: argparse.Namespace) -> list[tuple[str | None, list[str]]]:
    """Return the BM filters used by summary plots.

    The data stage collects all sweep cases once. Plot stages then reuse that
    data for each controlled comparison group, including legacy Themis in
    every group.
    """

    if run_group_name(args) != "themis-sweep":
        return [(None, list(args.bm))]
    return [
        (group_name, [*group_bms, "themis"])
        for group_name, group_bms in THEMIS_SWEEP_GROUPS.items()
    ]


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


def run_group_name(args: argparse.Namespace) -> str:
    return args.run_group if args.run_group is not None else "standalone"


def log_context(args: argparse.Namespace) -> str:
    return f"group={run_group_name(args)} scenario={scenario_dir_name(args)}"


def print_stage(
    args: argparse.Namespace,
    stage: str,
    status: str,
    **details: object,
) -> None:
    fields = [
        f"[stage:{stage}]",
        f"group={run_group_name(args)}",
        f"scenario={scenario_dir_name(args)}",
        f"status={status}",
    ]
    fields.extend(f"{key}={shlex.quote(str(value))}" for key, value in details.items())
    print(" ".join(fields), flush=True)


def elapsed_seconds(started_at: float) -> str:
    return f"{time.monotonic() - started_at:.3f}"


def build_scenario_output_dir(args: argparse.Namespace) -> Path:
    output_dir = (
        args.sim_output_root
        / scenario_dir_name(args)
        / format_destination_key(destination_key_for(args), ecmp_width_for(args))
    )
    if args.run_group is not None:
        output_dir /= args.run_group
    return output_dir


def build_per_load_summary_data_dir(args: argparse.Namespace) -> Path:
    return build_scenario_output_dir(args) / "per-load-summary-data"


def build_per_load_summary_plot_dir(
    args: argparse.Namespace, summary_group: str | None = None
) -> Path:
    output_dir = build_scenario_output_dir(args) / "per-load-summary-plot"
    if summary_group is not None:
        output_dir /= summary_group
    return output_dir


def build_across_load_summary_plot_dir(
    args: argparse.Namespace, summary_group: str | None = None
) -> Path:
    output_dir = build_scenario_output_dir(args) / "across-load-summary-plot"
    if summary_group is not None:
        output_dir /= summary_group
    return output_dir


def build_summary_stage_log_dir(args: argparse.Namespace) -> Path:
    return build_scenario_output_dir(args) / "summary-stage-logs"


def summary_requested(args: argparse.Namespace) -> bool:
    return args.auto_summary or args.auto_flow_size_cdf or args.auto_heatmap


def uses_legacy_gbps_range(args: argparse.Namespace) -> bool:
    return getattr(args, "start_gbps", None) is not None or getattr(args, "end_gbps", None) is not None or getattr(args, "step_gbps", None) is not None


def infer_test_name(binary: Path) -> str:
    match = re.match(r"ns3\.[^-]+-(.+)-(default|optimized)$", binary.name)
    if match:
        return match.group(1)
    return TEST_NAME


def parse_bm_list(value: str) -> list[str]:
    bms = [
        LEGACY_BM_ALIASES.get(item.strip().lower(), item.strip().lower())
        for item in value.split(",")
        if item.strip()
    ]
    if not bms:
        raise argparse.ArgumentTypeError("--bm must list at least one BM")
    invalid = [
        bm for bm in bms if bm not in VALID_BMS and not is_themis_sweep_case(bm)
    ]
    if invalid:
        raise argparse.ArgumentTypeError(
            f"invalid BM(s): {invalid}; valid options: {list(VALID_BMS)}"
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
        bm = LEGACY_BM_ALIASES.get(bm.strip().lower(), bm.strip().lower())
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
    parser.add_argument(
        "--run-group",
        choices=("comparison", "ablation", "themis-sweep"),
        default=None,
        help=argparse.SUPPRESS,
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
    parser.add_argument("--enable-tracing", action="store_true", help="Enable star-sim tracing")
    parser.add_argument(
        "--summary-parallel",
        type=int,
        default=DEFAULT_SUMMARY_PARALLEL,
        help="Worker count for summary data and for each concurrent plot stage. Default: 2",
    )
    parser.add_argument(
        "--auto-summary",
        action="store_true",
        help="Automatically render summary plots after simulations complete",
    )
    parser.add_argument(
        "--ablation-groups",
        action="store_true",
        help="Generate controlled ablation-group plots from the collected summary rows",
    )
    parser.add_argument(
        "--ablation-stacked-area",
        action="store_true",
        help="Generate incremental stacked-area ablation plots from the collected summary rows",
    )
    parser.add_argument(
        "--auto-flow-size-cdf",
        action="store_true",
        help="Automatically render the flow-size CDF after simulations complete",
    )
    parser.add_argument(
        "--auto-heatmap",
        action="store_true",
        help="Automatically render traffic heatmaps after simulations complete",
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
        args.bm = list(THEMIS_SWEEP_BMS if args.run_group == "themis-sweep" else COMPARISON_BMS)
    return args


def validate_args(args: argparse.Namespace) -> None:
    sweep_cases = [bm for bm in args.bm if is_themis_sweep_case(bm)]
    if run_group_name(args) == "themis-sweep":
        invalid_sweep_bms = [
            bm for bm in args.bm if bm != "themis" and not is_themis_sweep_case(bm)
        ]
        if invalid_sweep_bms:
            raise ValueError(
                "themis-sweep accepts only configured portwise cases and themis: "
                + ", ".join(invalid_sweep_bms)
            )
        if not sweep_cases:
            raise ValueError("themis-sweep requires at least one portwise case")
    elif sweep_cases:
        raise ValueError("portwise sweep cases require --run-group themis-sweep")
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
    if args.ablation_groups and not args.auto_summary:
        raise ValueError("--ablation-groups requires --auto-summary")
    if args.ablation_stacked_area and not args.auto_summary:
        raise ValueError("--ablation-stacked-area requires --auto-summary")
    if traffic_mode_for(args) == "source-destination" and not args.skip_generate:
        packet_input = getattr(args, "packet_input", None)
        if packet_input is None:
            raise ValueError("source-destination mode requires --packet-input")
        if not packet_input.exists():
            raise ValueError(f"packet CSV does not exist: {packet_input}")
    if args.input is not None and not args.input.exists() and not args.skip_generate:
        raise ValueError(f"input CSV does not exist: {args.input}")
    if not args.binary.exists() and not args.dry_run:
        raise ValueError(f"binary does not exist: {args.binary}")
    if args.topology_yaml is not None and not args.topology_yaml.exists():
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
    return build_scenario_output_dir(args) / bm / load_dir_name(target)


def build_run_grid(args: argparse.Namespace) -> list[tuple[str, LoadTarget]]:
    return [(bm, target) for bm in args.bm for target in iter_targets(args)]


def simulator_bm_and_parameters(
    args: argparse.Namespace, bm: str
) -> tuple[str, tuple[float, float] | None]:
    """Map a result label to the simulator BM and optional Themis alphas."""

    del args
    parameters = themis_case_parameters(bm)
    if parameters is not None:
        return "themis-portwise", parameters
    return bm, None


def run_metadata_for_bm(bm: str) -> dict[str, object] | None:
    parameters = themis_case_parameters(bm)
    if parameters is None:
        return None
    swap_out_alpha, swap_in_alpha = parameters
    groups = [
        group_name for group_name, group_bms in THEMIS_SWEEP_GROUPS.items() if bm in group_bms
    ]
    return {
        "case_id": bm,
        "base_bm": "themis-portwise",
        "swap_out_alpha": format_number(swap_out_alpha),
        "swap_in_alpha": format_number(swap_in_alpha),
        "groups": ",".join(groups),
    }


def build_sim_command(args: argparse.Namespace, target: LoadTarget, bm: str) -> list[str]:
    default_traffic_class = args.bm_default_traffic_class.get(bm, args.default_traffic_class)
    test_name = infer_test_name(args.binary)
    flow_start_mode, flow_start_value_us = flow_start_parameters_for(args, target)
    simulator_bm, themis_parameters = simulator_bm_and_parameters(args, bm)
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
        f"--bm={simulator_bm}",
        f"--EnableTracing={1 if args.enable_tracing else 0}",
    ]
    if themis_parameters is not None:
        swap_out_alpha, swap_in_alpha = themis_parameters
        cmd.extend(
            [
                f"--ThemisPortwiseSwapOutAlpha={format_number(swap_out_alpha)}",
                f"--ThemisPortwiseSwapInAlpha={format_number(swap_in_alpha)}",
            ]
        )
    if args.topology_yaml is not None:
        cmd.append(f"--TopologyYaml={args.topology_yaml}")
    return cmd


def build_summary_data_command(
    args: argparse.Namespace,
    test_name: str,
    bms: list[str] | None = None,
) -> list[str]:
    selected_bms = args.bm if bms is None else bms
    cmd = [
        sys.executable,
        str(SUMMARY_DATA_SCRIPT),
        "--results-root",
        str(build_scenario_output_dir(args)),
        "--output-dir",
        str(build_per_load_summary_data_dir(args)),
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


def requested_summary_plot_stages(args: argparse.Namespace) -> list[tuple[str, str]]:
    stages: list[tuple[str, str]] = []
    if args.auto_flow_size_cdf:
        stages.append(("flow-size-cdf", "--flow-size-cdf"))
    if args.auto_heatmap:
        stages.append(("heatmap", "--heatmap"))
    if args.auto_summary:
        stages.extend(
            [
                ("drop-rate", "--drop-rate"),
                ("congested-voq", "--congested-voq"),
                ("across-load", "--across-load"),
            ]
        )
    if args.ablation_groups:
        stages.append(("ablation-groups", "--ablation-groups"))
    if args.ablation_stacked_area:
        stages.append(("ablation-stacked-area", "--ablation-stacked-area"))
    return stages


def build_summary_plot_jobs(
    args: argparse.Namespace,
) -> list[tuple[str, list[str], str | None]]:
    """Build summary plot commands, keeping global stages outside sweep groups."""

    stages = requested_summary_plot_stages(args)
    jobs: list[tuple[str, list[str], str | None]] = []
    for stage_name, stage_flag in stages:
        if stage_name not in GLOBAL_SUMMARY_PLOT_STAGES:
            continue
        jobs.append(
            (
                stage_name,
                build_summary_plot_command(args, stage_flag, list(args.bm)),
                None,
            )
        )

    for summary_group, selected_bms in summary_bm_groups(args):
        for stage_name, stage_flag in stages:
            if stage_name in GLOBAL_SUMMARY_PLOT_STAGES:
                continue
            plot_stage_name = (
                stage_name
                if summary_group is None
                else f"{summary_group}-{stage_name}"
            )
            jobs.append(
                (
                    plot_stage_name,
                    build_summary_plot_command(
                        args,
                        stage_flag,
                        selected_bms,
                        summary_group,
                    ),
                    summary_group,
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
    cmd = [
        sys.executable,
        str(SUMMARY_OUTPUT_PLOT_SCRIPT),
        "--data-dir",
        str(build_per_load_summary_data_dir(args)),
        "--per-load-output-dir",
        str(build_per_load_summary_plot_dir(args, summary_group)),
        "--across-load-output-dir",
        str(build_across_load_summary_plot_dir(args, summary_group)),
        "--parallel",
        str(args.summary_parallel),
        "--bm",
        ",".join(selected_bms),
        "--group",
        run_group_name(args),
        "--scenario",
        scenario_dir_name(args),
        stage_flag,
    ]
    if summary_group is not None:
        cmd.extend(["--themis-group", summary_group])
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


def postprocess_run(run_dir: Path, test_name: str) -> None:
    plots_dir = run_dir / "plots"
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
) -> None:
    run_command(cmd, log_path, metadata)


def postprocess_one_run(run_dir: Path, test_name: str) -> None:
    append_log(run_dir / "run.log", "[postprocess] splitting and plotting traces")
    postprocess_run(run_dir, test_name)


def run_summary_pipeline(args: argparse.Namespace, test_name: str) -> None:
    if not summary_requested(args):
        return

    log_dir = build_summary_stage_log_dir(args)
    data_output_dir = build_per_load_summary_data_dir(args)
    data_log = log_dir / "data-processing.log"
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

    summary_groups = summary_bm_groups(args)
    plot_jobs = [
        (
            plot_stage_name,
            plot_cmd,
            log_dir / f"plot-{plot_stage_name}.log",
        )
        for plot_stage_name, plot_cmd, _ in build_summary_plot_jobs(args)
    ]
    if len(summary_groups) == 1 and summary_groups[0][0] is None:
        per_load_plot_dir = build_per_load_summary_plot_dir(args)
        across_load_plot_dir = build_across_load_summary_plot_dir(args)
    else:
        per_load_plot_dir = build_scenario_output_dir(args) / "per-load-summary-plot"
        across_load_plot_dir = build_scenario_output_dir(args) / "across-load-summary-plot"
    plotting_started_at = time.monotonic()
    print_stage(
        args,
        "summary-plotting",
        "start",
        workers=args.summary_parallel,
        parallel_stages=len(plot_jobs),
        stages=",".join(stage_name for stage_name, _, _ in plot_jobs),
        per_load_output=per_load_plot_dir,
        across_load_output=across_load_plot_dir,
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
            per_load_output=per_load_plot_dir,
            across_load_output=across_load_plot_dir,
            log_dir=log_dir,
        )
        raise RuntimeError(f"summary plot stages failed: {failed_stages}")
    print_stage(
        args,
        "summary-plotting",
        "done",
        elapsed_s=elapsed_seconds(plotting_started_at),
        per_load_output=per_load_plot_dir,
        across_load_output=across_load_plot_dir,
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
                future = executor.submit(postprocess_one_run, run_dir, test_name)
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
        if summary_requested(args):
            summary_groups = summary_bm_groups(args)
            print_stage(
                args,
                "summary-data-processing",
                "planned",
                workers=args.summary_parallel,
                output=build_per_load_summary_data_dir(args),
            )
            print(" ".join(build_summary_data_command(args, test_name)), flush=True)
            plot_jobs = [
                (
                    plot_stage_name,
                    plot_cmd,
                    build_summary_stage_log_dir(args)
                    / f"plot-{plot_stage_name}.log",
                )
                for plot_stage_name, plot_cmd, _ in build_summary_plot_jobs(args)
            ]
            if len(summary_groups) == 1 and summary_groups[0][0] is None:
                planned_per_load_dir = build_per_load_summary_plot_dir(args)
                planned_across_load_dir = build_across_load_summary_plot_dir(args)
            else:
                planned_per_load_dir = build_scenario_output_dir(args) / "per-load-summary-plot"
                planned_across_load_dir = build_scenario_output_dir(args) / "across-load-summary-plot"
            print_stage(
                args,
                "summary-plotting",
                "planned",
                workers=args.summary_parallel,
                parallel_stages=len(plot_jobs),
                stages=",".join(stage_name for stage_name, _, _ in plot_jobs),
                per_load_output=planned_per_load_dir,
                across_load_output=planned_across_load_dir,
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
                print(f"[run] {log_context(args)} bm={bm} link={format_number(args.link_gbps)}Gbps load={format_number(target.load_percent)}% target={format_number(target.target_gbps)}Gbps", flush=True)
                print(" ".join(cmd), flush=True)
                future = executor.submit(
                    run_one_target,
                    cmd,
                    run_dir / "run.log",
                    run_metadata_for_bm(bm),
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
                        f"target={format_number(target.target_gbps)}Gbps log={run_dir / 'run.log'}",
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
    grid = build_run_grid(args)
    print_stage(
        args,
        "pipeline",
        "start",
        bms=",".join(args.bm),
        runs=len(grid),
        parallel=args.parallel,
        summary_parallel=args.summary_parallel,
        output=build_scenario_output_dir(args),
        tracing=int(args.enable_tracing),
        postprocess=int(args.postprocess),
        auto_summary=int(args.auto_summary),
        auto_flow_size_cdf=int(args.auto_flow_size_cdf),
        auto_heatmap=int(args.auto_heatmap),
        dry_run=int(args.dry_run),
    )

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
