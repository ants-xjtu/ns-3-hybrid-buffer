#!/usr/bin/env python3

import argparse
import importlib.util
import subprocess
import sys
import tempfile
import traceback
from contextlib import redirect_stderr, redirect_stdout
from pathlib import Path
from typing import NamedTuple


REPO_ROOT = Path(__file__).resolve().parents[3]
DEFAULT_INPUT = REPO_ROOT / "202604111400.single-node-backbone-10us.csv"
DEFAULT_RESULTS_ROOT = REPO_ROOT / "results"
SCALE_SCRIPT = REPO_ROOT / "examples/hybrid-buffer/tools/scale_single_node_backbone_csv.py"
PACKET_CONVERTER_SCRIPT = (
    REPO_ROOT / "examples/hybrid-buffer/tools/packet_csv_to_single_node_backbone.py"
)
DEFAULT_TRAFFIC_MODE = "destination-only"
TRAFFIC_MODE_CHOICES = ("destination-only", "source-destination")
DEFAULT_DESTINATION_KEY = "ip"
DESTINATION_KEY_CHOICES = ("ip", "prefix", "pure-ecmp", "prefix-ecmp")
DEFAULT_ECMP_WIDTH = 8
DEFAULT_HASH_TIME_SLICE_US = 0
DETAIL_LOG_NAME = "trace-generation.log"


class LoadTarget(NamedTuple):
    load_percent: float
    target_gbps: float


def format_number(value: float) -> str:
    return f"{value:g}"


def trace_duration_us(segment_us: int, segments_per_trace: int) -> int:
    return segment_us * segments_per_trace


def trace_duration_ms(segment_us: int, segments_per_trace: int) -> int:
    return trace_duration_us(segment_us, segments_per_trace) // 1000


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


def hash_time_slice_us_for(args: argparse.Namespace) -> int:
    return getattr(args, "hash_time_slice_us", DEFAULT_HASH_TIME_SLICE_US)


def optional_path(value: str) -> Path | None:
    """Treat an empty wrapper argument as an omitted optional path."""
    return Path(value) if value else None


def infer_input_path(args: argparse.Namespace) -> Path:
    """Resolve the wide input CSV from an override or the packet conversion parameters."""
    input_path = getattr(args, "input", None)
    if input_path is not None:
        return input_path

    packet_input = getattr(args, "packet_input", None)
    if packet_input is None:
        return DEFAULT_INPUT

    packet_converter = _load_packet_converter_module()
    return packet_converter.default_backbone_csv_path(
        packet_csv=packet_input,
        bin_size_us=args.input_bin_us,
        port_count=args.port_count,
        destination_key=destination_key_for(args),
        ecmp_width=ecmp_width_for(args),
        hash_time_slice_us=hash_time_slice_us_for(args),
    )


def link_feature_name(
    link_gbps: float,
    input_bin_us: int,
    total_us: int,
) -> str:
    """Return the shared trace feature name used by every load in a batch."""
    return (
        f"{format_number(link_gbps)}G-{format_input_bin_us(input_bin_us)}-"
        f"{format_duration_us(total_us)}"
    )


def variant_dir_name(
    destination_key: str = DEFAULT_DESTINATION_KEY,
    hash_time_slice_us: int = DEFAULT_HASH_TIME_SLICE_US,
    ecmp_width: int = DEFAULT_ECMP_WIDTH,
) -> str:
    name = format_destination_key(destination_key, ecmp_width)
    if hash_time_slice_us:
        name += f"-timeslice-{hash_time_slice_us}us"
    return name


def load_dir_name(load_percent: float) -> str:
    return f"{format_number(load_percent)}%"


def build_link_feature_root(
    results_root: Path,
    link_gbps: float,
    input_bin_us: int,
    total_us: int,
) -> Path:
    return results_root / link_feature_name(link_gbps, input_bin_us, total_us)


def build_variant_root(
    results_root: Path,
    link_gbps: float,
    input_bin_us: int,
    total_us: int,
    destination_key: str,
    hash_time_slice_us: int = DEFAULT_HASH_TIME_SLICE_US,
    ecmp_width: int = DEFAULT_ECMP_WIDTH,
) -> Path:
    return build_link_feature_root(
        results_root,
        link_gbps,
        input_bin_us,
        total_us,
    ) / variant_dir_name(
        destination_key,
        hash_time_slice_us,
        ecmp_width,
    )


def build_output_dir(
    results_root: Path,
    link_gbps: float,
    load_percent: float,
    segment_us: int,
    segments_per_trace: int = 1,
    input_bin_us: int = 10,
    traffic_mode: str = DEFAULT_TRAFFIC_MODE,
    destination_key: str = DEFAULT_DESTINATION_KEY,
    hash_time_slice_us: int = DEFAULT_HASH_TIME_SLICE_US,
    ecmp_width: int = DEFAULT_ECMP_WIDTH,
) -> Path:
    variant_root = build_variant_root(
        results_root,
        link_gbps,
        input_bin_us,
        trace_duration_us(segment_us, segments_per_trace),
        destination_key,
        hash_time_slice_us,
        ecmp_width,
    )
    # ``traffic_mode`` remains an argument for callers that construct this
    # path positionally, but it does not create another output namespace.
    del traffic_mode
    return variant_root / load_dir_name(load_percent)


def build_command(args: argparse.Namespace, target: LoadTarget) -> list[str]:
    cmd = [
        sys.executable,
        str(SCALE_SCRIPT),
        "--sample-segments",
        "--input",
        str(args.input),
        "--output-dir",
        str(
            build_output_dir(
                args.results_root,
                args.link_gbps,
                target.load_percent,
                args.segment_us,
                args.segments_per_trace,
                args.input_bin_us,
                traffic_mode_for(args),
                destination_key_for(args),
                hash_time_slice_us_for(args),
                ecmp_width_for(args),
            )
        ),
        "--num-segments",
        str(args.num_segments),
        "--segments-per-trace",
        str(args.segments_per_trace),
        "--segment-us",
        str(args.segment_us),
        "--input-bin-us",
        str(args.input_bin_us),
        "--target-gbps",
        format_number(target.target_gbps),
        "--port-count",
        str(args.port_count),
        "--scale-window-us",
        str(args.scale_window_us),
        "--min-total-bytes",
        str(args.min_total_bytes),
        "--seed",
        str(args.seed),
    ]
    if args.progress:
        cmd.append("--progress")
    return cmd


def parse_args() -> argparse.Namespace:
    parser = argparse.ArgumentParser(
        description=(
            "Batch-run sampled single-node backbone trace generation across a fixed "
            "link rate and load-percent range."
        )
    )
    parser.add_argument(
        "--input",
        type=optional_path,
        default=None,
        help=(
            "Input wide CSV override. When omitted, infer the path from --packet-input, "
            "--input-bin-us, --port-count, --destination-key, --ecmp-width, and "
            "--hash-time-slice-us. "
            f"Without --packet-input, use the legacy default: {DEFAULT_INPUT}"
        ),
    )
    parser.add_argument(
        "--packet-input",
        type=Path,
        default=None,
        help=(
            "Time-sorted packet CSV containing sip/dip. Required by "
            "--traffic-mode source-destination."
        ),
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
        help="Root directory under which per-load output directories are created",
    )
    parser.add_argument("--link-gbps", type=float, default=100.0, help="Fixed link rate in Gbps")
    parser.add_argument(
        "--start-load-percent",
        type=float,
        default=20.0,
        help="Inclusive starting offered load percentage of --link-gbps",
    )
    parser.add_argument(
        "--end-load-percent",
        type=float,
        default=90.0,
        help="Inclusive ending offered load percentage of --link-gbps",
    )
    parser.add_argument(
        "--step-load-percent",
        type=float,
        default=10.0,
        help="Load percentage step",
    )
    parser.add_argument(
        "--start-gbps",
        type=float,
        default=None,
        help=argparse.SUPPRESS,
    )
    parser.add_argument(
        "--end-gbps",
        type=float,
        default=None,
        help=argparse.SUPPRESS,
    )
    parser.add_argument(
        "--step-gbps",
        type=float,
        default=None,
        help=argparse.SUPPRESS,
    )
    parser.add_argument("--num-segments", type=int, default=32, help="Number of trace files to generate")
    parser.add_argument("--segments-per-trace", type=int, default=1, help="Number of sampled segments concatenated into each trace file")
    parser.add_argument(
        "--port-count",
        type=int,
        default=32,
        help="Number of switch ports. Input/output has one absolute destination column per port.",
    )
    parser.add_argument("--segment-us", type=int, default=1000, help="Segment length in microseconds")
    parser.add_argument("--input-bin-us", type=int, default=10, help="Input bin size in microseconds")
    parser.add_argument("--scale-window-us", type=int, default=1000, help="Scaling window in microseconds")
    parser.add_argument("--min-total-bytes", type=int, default=1, help="Minimum total bytes per segment")
    parser.add_argument("--seed", type=int, default=11, help="Random seed passed to the sampler")
    parser.add_argument(
        "--progress",
        action="store_true",
        help="Include detailed conversion progress in trace-generation.log",
    )
    parser.add_argument(
        "--dry-run",
        action="store_true",
        help="Record planned commands without executing them",
    )
    parser.add_argument(
        "--legacy-per-target-subprocess",
        action="store_true",
        help=(
            "Force the old behavior of invoking scale_single_node_backbone_csv.py once per "
            "target. The default fixed-bin fast path extracts segments once and reuses them."
        ),
    )
    return parser.parse_args()


def uses_legacy_gbps_range(args: argparse.Namespace) -> bool:
    return args.start_gbps is not None or args.end_gbps is not None or args.step_gbps is not None


def validate_args(args: argparse.Namespace) -> None:
    if args.link_gbps <= 0:
        raise ValueError("link-gbps must be positive")
    if args.port_count < 2:
        raise ValueError("port-count must be at least 2")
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
    args.input = infer_input_path(args)
    if args.num_segments != args.port_count:
        raise ValueError("num-segments must equal port-count so each source has one trace")
    if args.segments_per_trace <= 0:
        raise ValueError("segments-per-trace must be positive")
    if hash_time_slice_us_for(args) < 0:
        raise ValueError("hash-time-slice-us must be non-negative")
    if not args.input.exists():
        raise ValueError(f"input CSV does not exist: {args.input}")
    if args.traffic_mode == "source-destination":
        if args.packet_input is None:
            raise ValueError("source-destination mode requires --packet-input")
        if not args.packet_input.exists():
            raise ValueError(f"packet CSV does not exist: {args.packet_input}")
        if args.legacy_per_target_subprocess:
            raise ValueError(
                "source-destination mode does not support --legacy-per-target-subprocess"
            )

    if uses_legacy_gbps_range(args):
        if args.start_gbps is None or args.end_gbps is None or args.step_gbps is None:
            raise ValueError("legacy --start-gbps/--end-gbps/--step-gbps must be supplied together")
        if args.start_gbps <= 0:
            raise ValueError("start-gbps must be positive")
        if args.end_gbps < args.start_gbps:
            raise ValueError("end-gbps must be greater than or equal to start-gbps")
        if args.step_gbps <= 0:
            raise ValueError("step-gbps must be positive")
        return

    if args.start_load_percent <= 0:
        raise ValueError("start-load-percent must be positive")
    if args.end_load_percent < args.start_load_percent:
        raise ValueError("end-load-percent must be greater than or equal to start-load-percent")
    if args.step_load_percent <= 0:
        raise ValueError("step-load-percent must be positive")


def iter_targets(args: argparse.Namespace):
    if uses_legacy_gbps_range(args):
        current = args.start_gbps
        assert current is not None and args.end_gbps is not None and args.step_gbps is not None
        while current <= args.end_gbps + 1e-9:
            yield LoadTarget(load_percent=current / args.link_gbps * 100.0, target_gbps=current)
            current += args.step_gbps
        return

    current = args.start_load_percent
    while current <= args.end_load_percent + 1e-9:
        yield LoadTarget(
            load_percent=current,
            target_gbps=args.link_gbps * current / 100.0,
        )
        current += args.step_load_percent


def _load_scale_module():
    spec = importlib.util.spec_from_file_location("scale_single_node_backbone_csv", SCALE_SCRIPT)
    module = importlib.util.module_from_spec(spec)
    assert spec.loader is not None
    spec.loader.exec_module(module)
    return module


def extract_temp_path_groups(
    args: argparse.Namespace,
    scale,
    segments: list[dict[str, int]],
    segment_groups,
    temp_dir: Path,
) -> list[list[Path]]:
    if args.traffic_mode == "source-destination":
        packet_converter = _load_packet_converter_module()
        assert args.packet_input is not None
        return packet_converter.extract_source_destination_segment_groups(
            path=args.packet_input,
            segments=segments,
            output_dir=temp_dir,
            bin_size_us=args.input_bin_us,
            port_count=args.port_count,
            destination_key=destination_key_for(args),
            ecmp_width=ecmp_width_for(args),
            sort_by_time=False,
            progress=args.progress,
            hash_time_slice_us=hash_time_slice_us_for(args),
        )

    assert segment_groups is not None
    return scale.extract_fixed_bin_segment_groups_with_awk(
        input_csv=args.input,
        segment_groups=segment_groups,
        output_dir=temp_dir,
        input_bin_us=args.input_bin_us,
        progress=args.progress,
    )


def _load_packet_converter_module():
    spec = importlib.util.spec_from_file_location(
        "packet_csv_to_single_node_backbone", PACKET_CONVERTER_SCRIPT
    )
    module = importlib.util.module_from_spec(spec)
    assert spec.loader is not None
    spec.loader.exec_module(module)
    return module


def _output_dir_for_target(args: argparse.Namespace, target: LoadTarget) -> Path:
    return build_output_dir(
        args.results_root,
        args.link_gbps,
        target.load_percent,
        args.segment_us,
        args.segments_per_trace,
        args.input_bin_us,
        traffic_mode_for(args),
        destination_key_for(args),
        hash_time_slice_us_for(args),
        ecmp_width_for(args),
    )


def _variant_root_for_args(args: argparse.Namespace) -> Path:
    return build_variant_root(
        args.results_root,
        args.link_gbps,
        args.input_bin_us,
        trace_duration_us(args.segment_us, args.segments_per_trace),
        destination_key_for(args),
        hash_time_slice_us_for(args),
        ecmp_width_for(args),
    )


def _detail_log_path(args: argparse.Namespace) -> Path:
    return _variant_root_for_args(args) / DETAIL_LOG_NAME


def _emit_to_terminal_and_log(line: str, terminal, detail_log) -> None:
    print(line, file=terminal, flush=True)
    if detail_log is not terminal:
        print(line, file=detail_log, flush=True)


def _emit_load_progress(
    terminal,
    detail_log,
    index: int,
    total: int,
    target: LoadTarget,
    status: str,
    output_dir: Path,
) -> None:
    line = (
        f"[load] {index}/{total} status={status} "
        f"load={format_number(target.load_percent)}% "
        f"target={format_number(target.target_gbps)}Gbps "
        f"write={output_dir}"
    )
    if status == "done":
        print(line, file=terminal, flush=True)
    if detail_log is not terminal:
        print(line, file=detail_log, flush=True)


def run_shared_extract_pipeline(
    args: argparse.Namespace,
    targets: list[LoadTarget],
    terminal=None,
    detail_log=None,
) -> None:
    """Extract once, then scale each load while keeping verbose output in the detail log."""
    if terminal is None:
        terminal = sys.stdout
    if detail_log is None:
        detail_log = terminal

    scale = _load_scale_module()
    rows_per_segment = scale.validate_fixed_bin_args(args.segment_us, args.input_bin_us)
    total_rows = scale.count_data_rows(
        args.input,
        progress=args.progress,
        port_count=args.port_count,
    )
    sample_count = (
        args.segments_per_trace
        if args.traffic_mode == "source-destination"
        else args.num_segments * args.segments_per_trace
    )
    segments = scale.sample_fixed_bin_row_blocks(
        total_rows=total_rows,
        rows_per_segment=rows_per_segment,
        input_bin_us=args.input_bin_us,
        num_segments=sample_count,
        seed=args.seed,
    )
    segment_groups = None
    if args.traffic_mode == "destination-only":
        segment_groups = scale.group_segments_for_traces(
            segments,
            num_traces=args.num_segments,
            segments_per_trace=args.segments_per_trace,
            seed=args.seed,
        )

    variant_root = _variant_root_for_args(args)
    variant_root.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(
        dir=variant_root,
        prefix="shared-extract-",
    ) as tmpdir:
        temp_dir = Path(tmpdir)
        print(f"[prepare] temporary-directory={temp_dir}")
        temp_path_groups = extract_temp_path_groups(
            args=args,
            scale=scale,
            segments=segments,
            segment_groups=segment_groups,
            temp_dir=temp_dir,
        )

        total_targets = len(targets)
        for index, target in enumerate(targets, start=1):
            output_dir = _output_dir_for_target(args, target)
            _emit_load_progress(
                terminal,
                detail_log,
                index,
                total_targets,
                target,
                "start",
                output_dir,
            )
            print(
                f"[scale] link={format_number(args.link_gbps)}Gbps "
                f"load={format_number(target.load_percent)}% "
                f"target={format_number(target.target_gbps)}Gbps output={output_dir}"
            )
            try:
                output_paths = scale.scale_extracted_segment_groups(
                    temp_path_groups=temp_path_groups,
                    output_dir=output_dir,
                    target_gbps=float(target.target_gbps),
                    scale_window_us=args.scale_window_us,
                    segment_us=args.segment_us,
                    progress=args.progress,
                    port_count=args.port_count,
                )
            except Exception:
                _emit_load_progress(
                    terminal,
                    detail_log,
                    index,
                    total_targets,
                    target,
                    "failed",
                    output_dir,
                )
                raise
            for output_path in output_paths:
                print(f"[write] {output_path}")
            _emit_load_progress(
                terminal,
                detail_log,
                index,
                total_targets,
                target,
                "done",
                output_dir,
            )


def _run_logged(
    args: argparse.Namespace,
    targets: list[LoadTarget],
    terminal,
    detail_log,
) -> int:
    total_targets = len(targets)

    if args.dry_run and args.traffic_mode == "source-destination":
        for index, target in enumerate(targets, start=1):
            output_dir = _output_dir_for_target(args, target)
            print(
                f"[plan] source-destination packet={args.packet_input} "
                f"target={format_number(target.target_gbps)}Gbps output={output_dir}"
            )
            _emit_load_progress(
                terminal,
                detail_log,
                index,
                total_targets,
                target,
                "planned",
                output_dir,
            )
        return 0

    if args.dry_run or args.legacy_per_target_subprocess:
        for index, target in enumerate(targets, start=1):
            cmd = build_command(args, target)
            output_dir = _output_dir_for_target(args, target)
            print(
                f"[command] link={format_number(args.link_gbps)}Gbps "
                f"load={format_number(target.load_percent)}% "
                f"target={format_number(target.target_gbps)}Gbps "
                f"output={output_dir}"
            )
            print(" ".join(cmd))
            if args.dry_run:
                _emit_load_progress(
                    terminal,
                    detail_log,
                    index,
                    total_targets,
                    target,
                    "planned",
                    output_dir,
                )
                continue

            _emit_load_progress(
                terminal,
                detail_log,
                index,
                total_targets,
                target,
                "start",
                output_dir,
            )
            try:
                subprocess.run(
                    cmd,
                    check=True,
                    stdout=detail_log,
                    stderr=subprocess.STDOUT,
                )
            except Exception:
                _emit_load_progress(
                    terminal,
                    detail_log,
                    index,
                    total_targets,
                    target,
                    "failed",
                    output_dir,
                )
                raise
            _emit_load_progress(
                terminal,
                detail_log,
                index,
                total_targets,
                target,
                "done",
                output_dir,
            )
        return 0

    run_shared_extract_pipeline(
        args,
        targets,
        terminal=terminal,
        detail_log=detail_log,
    )
    return 0


def main() -> int:
    args = parse_args()
    validate_args(args)
    targets = list(iter_targets(args))

    detail_log_path = _detail_log_path(args)
    detail_log_path.parent.mkdir(parents=True, exist_ok=True)
    terminal = sys.stdout

    with detail_log_path.open("w", encoding="utf-8", buffering=1) as detail_log:
        input_paths = [args.input]
        if args.packet_input is not None:
            input_paths.append(args.packet_input)
        for input_path in input_paths:
            _emit_to_terminal_and_log(f"[io] read={input_path}", terminal, detail_log)
        _emit_to_terminal_and_log(
            f"[io] write={detail_log_path}",
            terminal,
            detail_log,
        )

        try:
            with redirect_stdout(detail_log), redirect_stderr(detail_log):
                return _run_logged(args, targets, terminal, detail_log)
        except Exception:
            traceback.print_exc(file=detail_log)
            print(
                f"[error] trace generation failed; details={detail_log_path}",
                file=sys.stderr,
                flush=True,
            )
            return 1


if __name__ == "__main__":
    raise SystemExit(main())
