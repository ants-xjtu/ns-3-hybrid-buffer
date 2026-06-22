#!/usr/bin/env python3

import argparse
import importlib.util
import subprocess
import sys
import tempfile
from pathlib import Path
from typing import NamedTuple


REPO_ROOT = Path(__file__).resolve().parents[3]
DEFAULT_INPUT = REPO_ROOT / "202604111400.single-node-backbone-10us.csv"
DEFAULT_RESULTS_ROOT = REPO_ROOT / "results"
SCALE_SCRIPT = REPO_ROOT / "examples/hybrid-buffer/tools/scale_single_node_backbone_csv.py"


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


def trace_dir_name(
    link_gbps: float,
    load_percent: float,
    input_bin_us: int,
    total_us: int,
) -> str:
    return (
        f"{format_number(link_gbps)}G-{format_number(load_percent)}%-"
        f"{format_input_bin_us(input_bin_us)}-{format_duration_us(total_us)}"
    )


def build_output_dir(
    results_root: Path,
    link_gbps: float,
    load_percent: float,
    segment_us: int,
    segments_per_trace: int = 1,
    input_bin_us: int = 10,
) -> Path:
    return results_root / trace_dir_name(
        link_gbps,
        load_percent,
        input_bin_us,
        trace_duration_us(segment_us, segments_per_trace),
    )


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
    parser.add_argument("--input", type=Path, default=DEFAULT_INPUT, help="Input wide CSV")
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
        help="Number of switch ports. Input/output has port-count - 1 relative destination columns.",
    )
    parser.add_argument("--segment-us", type=int, default=1000, help="Segment length in microseconds")
    parser.add_argument("--input-bin-us", type=int, default=10, help="Input bin size in microseconds")
    parser.add_argument("--scale-window-us", type=int, default=1000, help="Scaling window in microseconds")
    parser.add_argument("--min-total-bytes", type=int, default=1, help="Minimum total bytes per segment")
    parser.add_argument("--seed", type=int, default=11, help="Random seed passed to the sampler")
    parser.add_argument("--progress", action="store_true", help="Pass through progress output")
    parser.add_argument(
        "--dry-run",
        action="store_true",
        help="Print commands without executing them",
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
    if args.segments_per_trace <= 0:
        raise ValueError("segments-per-trace must be positive")
    if not args.input.exists():
        raise ValueError(f"input CSV does not exist: {args.input}")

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


def run_shared_extract_pipeline(args: argparse.Namespace, targets: list[LoadTarget]) -> None:
    """Extract once with awk, then scale per load target in-process.

    The fixed-bin sampler picks the same row blocks for every target
    (selection only depends on seed/total_rows/num_segments), so the costly
    awk scan over the wide CSV can be done a single time and the cheap
    per-target scaling reuses the extracted segment files.
    """
    scale = _load_scale_module()

    rows_per_segment = scale.validate_fixed_bin_args(args.segment_us, args.input_bin_us)
    total_rows = scale.count_data_rows(args.input, progress=args.progress, port_count=args.port_count)
    segments = scale.sample_fixed_bin_row_blocks(
        total_rows=total_rows,
        rows_per_segment=rows_per_segment,
        input_bin_us=args.input_bin_us,
        num_segments=args.num_segments * args.segments_per_trace,
        seed=args.seed,
    )
    segment_groups = scale.group_segments_for_traces(
        segments,
        num_traces=args.num_segments,
        segments_per_trace=args.segments_per_trace,
        seed=args.seed,
    )

    args.results_root.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=args.results_root, prefix="shared-extract-") as tmpdir:
        temp_dir = Path(tmpdir)
        temp_path_groups = scale.extract_fixed_bin_segment_groups_with_awk(
            input_csv=args.input,
            segment_groups=segment_groups,
            output_dir=temp_dir,
            input_bin_us=args.input_bin_us,
            progress=args.progress,
        )

        for target in targets:
            output_dir = build_output_dir(
                args.results_root,
                args.link_gbps,
                target.load_percent,
                args.segment_us,
                args.segments_per_trace,
                args.input_bin_us,
            )
            print(
                f"[scale] link={format_number(args.link_gbps)}Gbps "
                f"load={format_number(target.load_percent)}% "
                f"target={format_number(target.target_gbps)}Gbps output={output_dir}"
            )
            scale.scale_extracted_segment_groups(
                temp_path_groups=temp_path_groups,
                output_dir=output_dir,
                target_gbps=float(target.target_gbps),
                scale_window_us=args.scale_window_us,
                segment_us=args.segment_us,
                progress=args.progress,
                port_count=args.port_count,
            )


def main() -> int:
    args = parse_args()
    validate_args(args)

    targets = list(iter_targets(args))
    args.results_root.mkdir(parents=True, exist_ok=True)

    if args.dry_run or args.legacy_per_target_subprocess:
        for target in targets:
            cmd = build_command(args, target)
            output_dir = build_output_dir(
                args.results_root,
                args.link_gbps,
                target.load_percent,
                args.segment_us,
                args.segments_per_trace,
                args.input_bin_us,
            )
            print(
                f"[run] link={format_number(args.link_gbps)}Gbps "
                f"load={format_number(target.load_percent)}% "
                f"target={format_number(target.target_gbps)}Gbps "
                f"output={output_dir}"
            )
            print(" ".join(cmd))
            if args.dry_run:
                continue
            subprocess.run(cmd, check=True)
        return 0

    run_shared_extract_pipeline(args, targets)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
