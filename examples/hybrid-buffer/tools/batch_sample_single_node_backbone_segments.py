#!/usr/bin/env python3

import argparse
import importlib.util
import subprocess
import sys
import tempfile
from pathlib import Path


REPO_ROOT = Path(__file__).resolve().parents[3]
DEFAULT_INPUT = REPO_ROOT / "202604111400.single-node-backbone-10us.csv"
DEFAULT_RESULTS_ROOT = REPO_ROOT / "results"
SCALE_SCRIPT = REPO_ROOT / "examples/hybrid-buffer/tools/scale_single_node_backbone_csv.py"


def build_output_dir(results_root: Path, target_gbps: int, segment_us: int) -> Path:
    segment_ms = segment_us // 1000
    return results_root / f"random-segment-traces-{target_gbps}g-{segment_ms}ms"


def build_command(args: argparse.Namespace, target_gbps: int) -> list[str]:
    cmd = [
        sys.executable,
        str(SCALE_SCRIPT),
        "--sample-segments",
        "--input",
        str(args.input),
        "--output-dir",
        str(build_output_dir(args.results_root, target_gbps, args.segment_us)),
        "--num-segments",
        str(args.num_segments),
        "--segment-us",
        str(args.segment_us),
        "--input-bin-us",
        str(args.input_bin_us),
        "--target-gbps",
        str(target_gbps),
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
        description="Batch-run sampled single-node backbone trace generation across a Gbps range."
    )
    parser.add_argument("--input", type=Path, default=DEFAULT_INPUT, help="Input wide CSV")
    parser.add_argument(
        "--results-root",
        type=Path,
        default=DEFAULT_RESULTS_ROOT,
        help="Root directory under which per-bandwidth output directories are created",
    )
    parser.add_argument("--start-gbps", type=int, default=30, help="Inclusive starting target Gbps")
    parser.add_argument("--end-gbps", type=int, default=90, help="Inclusive ending target Gbps")
    parser.add_argument("--step-gbps", type=int, default=10, help="Step size in Gbps")
    parser.add_argument("--num-segments", type=int, default=32, help="Number of sampled segments")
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
            "target Gbps. The default fixed-bin fast path extracts segments once and reuses them."
        ),
    )
    return parser.parse_args()


def validate_args(args: argparse.Namespace) -> None:
    if args.start_gbps <= 0:
        raise ValueError("start-gbps must be positive")
    if args.end_gbps < args.start_gbps:
        raise ValueError("end-gbps must be greater than or equal to start-gbps")
    if args.step_gbps <= 0:
        raise ValueError("step-gbps must be positive")
    if not args.input.exists():
        raise ValueError(f"input CSV does not exist: {args.input}")


def iter_targets(args: argparse.Namespace):
    current = args.start_gbps
    while current <= args.end_gbps:
        yield current
        current += args.step_gbps


def _load_scale_module():
    spec = importlib.util.spec_from_file_location("scale_single_node_backbone_csv", SCALE_SCRIPT)
    module = importlib.util.module_from_spec(spec)
    assert spec.loader is not None
    spec.loader.exec_module(module)
    return module


def run_shared_extract_pipeline(args: argparse.Namespace, targets: list[int]) -> None:
    """Extract once with awk, then scale per target in-process.

    The fixed-bin sampler picks the same row blocks for every target Gbps
    (selection only depends on seed/total_rows/num_segments), so the costly
    awk scan over the wide CSV can be done a single time and the cheap
    per-target scaling reuses the extracted segment files.
    """
    scale = _load_scale_module()

    rows_per_segment = scale.validate_fixed_bin_args(args.segment_us, args.input_bin_us)
    total_rows = scale.count_data_rows(args.input, progress=args.progress)
    segments = scale.sample_fixed_bin_row_blocks(
        total_rows=total_rows,
        rows_per_segment=rows_per_segment,
        input_bin_us=args.input_bin_us,
        num_segments=args.num_segments,
        seed=args.seed,
    )

    args.results_root.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=args.results_root, prefix="shared-extract-") as tmpdir:
        temp_dir = Path(tmpdir)
        temp_paths = scale.extract_fixed_bin_segments_with_awk(
            input_csv=args.input,
            segments=segments,
            output_dir=temp_dir,
            input_bin_us=args.input_bin_us,
            progress=args.progress,
        )

        for target_gbps in targets:
            output_dir = build_output_dir(args.results_root, target_gbps, args.segment_us)
            print(f"[scale] target={target_gbps}Gbps output={output_dir}")
            scale.scale_extracted_segments(
                temp_paths=temp_paths,
                output_dir=output_dir,
                target_gbps=float(target_gbps),
                scale_window_us=args.scale_window_us,
                zero_base_time=True,
                progress=args.progress,
            )


def main() -> int:
    args = parse_args()
    validate_args(args)

    targets = list(iter_targets(args))
    args.results_root.mkdir(parents=True, exist_ok=True)

    if args.dry_run or args.legacy_per_target_subprocess:
        for target_gbps in targets:
            cmd = build_command(args, target_gbps)
            print(f"[run] target={target_gbps}Gbps output={build_output_dir(args.results_root, target_gbps, args.segment_us)}")
            print(" ".join(cmd))
            if args.dry_run:
                continue
            subprocess.run(cmd, check=True)
        return 0

    run_shared_extract_pipeline(args, targets)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
