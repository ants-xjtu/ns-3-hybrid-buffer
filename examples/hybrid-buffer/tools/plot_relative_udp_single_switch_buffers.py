#!/usr/bin/env python3
"""Batch entrypoint for relative-UDP single-switch buffer/VOQ plots."""

from __future__ import annotations

import argparse
import csv
import re
import subprocess
import sys
import traceback
from concurrent.futures import ThreadPoolExecutor
from concurrent.futures import as_completed
from dataclasses import dataclass
from pathlib import Path


REPO_ROOT = Path(__file__).resolve().parents[3]
DEFAULT_RUNS_ROOT = (
    REPO_ROOT / "results" / "star-sim-backbone-tests" / "relative-udp-variants" / "runs"
)
DEFAULT_TRACE_ROOT = REPO_ROOT / "examples" / "hybrid-buffer" / "star-sim-backbone-tests" / "traces"
DEFAULT_TEST_NAME = "star-sim-backbone-trace"
SINGLE_SWITCH_SCRIPT = Path(__file__).resolve().with_name("plot_single_switch_buffer.py")
LOAD_RE = re.compile(
    r"^(?:[0-9]+(?:\.[0-9]+)?g|[0-9]+(?:\.[0-9]+)?G-[0-9]+(?:\.[0-9]+)?%)-"
    r"(?:[0-9]+(?:\.[0-9]+)?(?:us|ms)-)?[0-9]+ms$",
    re.IGNORECASE,
)


@dataclass
class RunTarget:
    scenario: str
    bm: str
    load: str
    run_dir: Path
    output_dir: Path
    trace_dir: Path | None


def parse_args() -> argparse.Namespace:
    parser = argparse.ArgumentParser(
        description="Generate per-run single-switch buffer/VOQ plots for relative UDP result trees."
    )
    parser.add_argument("--runs-root", type=Path, default=DEFAULT_RUNS_ROOT, help=f"Default: {DEFAULT_RUNS_ROOT}")
    parser.add_argument(
        "--scenario",
        action="append",
        default=None,
        help="Scenario name. May be repeated or comma-separated. Default: all scenarios.",
    )
    parser.add_argument("--bms", default=None, help="Comma-separated BM names. Default: all BMs.")
    parser.add_argument("--loads", default=None, help="Comma-separated load directories. Default: all loads.")
    parser.add_argument("--trace-root", type=Path, default=DEFAULT_TRACE_ROOT, help=f"Default: {DEFAULT_TRACE_ROOT}")
    parser.add_argument("--test-name", default=DEFAULT_TEST_NAME, help=f"Default: {DEFAULT_TEST_NAME}")
    parser.add_argument("--bin-us", type=int, default=10, help="VOQ bandwidth bin in microseconds")
    parser.add_argument("--port-count", type=int, default=32, help="Port count for relative trace reconstruction")
    parser.add_argument("--default-traffic-class", type=int, default=7, help="Default traffic class")
    parser.add_argument("--enable-8qos", action="store_true", help="Map relative UDP flows to TC=dport%%8")
    parser.add_argument("--top-voq", type=int, default=0, help="Plot top N VOQs by peak total bytes; 0 plots all")
    parser.add_argument("--summary-only", action="store_true", help="Write CSVs but skip PNG/PDF plots")
    parser.add_argument("--jobs", type=int, default=32, help="Number of parallel plotting workers. Default: 1")
    return parser.parse_args()


def split_filter(values: list[str] | str | None) -> set[str] | None:
    if values is None:
        return None
    if isinstance(values, str):
        raw_values = [values]
    else:
        raw_values = values
    result = {part.strip() for value in raw_values for part in value.split(",") if part.strip()}
    return result or None


def warn(message: str) -> None:
    print(f"WARNING: {message}", file=sys.stderr)


def infer_trace_dir(trace_root: Path, load: str) -> Path | None:
    direct = trace_root / load
    if direct.is_dir():
        return direct

    new_match = re.match(
        r"^([0-9]+(?:\.[0-9]+)?)G-([0-9]+(?:\.[0-9]+)?)%-"
        r"(?:[0-9]+(?:\.[0-9]+)?(?:us|ms)-)?([0-9]+)ms$",
        load,
        re.IGNORECASE,
    )
    if new_match:
        return None

    match = re.match(r"^([0-9]+(?:\.[0-9]+)?)g-([0-9]+)ms$", load, re.IGNORECASE)
    if not match:
        return None
    target_gbps = float(match.group(1))
    ms = match.group(2)
    pattern = re.compile(
        rf"^([0-9]+(?:\.[0-9]+)?)G-([0-9]+(?:\.[0-9]+)?)%-"
        rf"(?:(?:[0-9]+(?:\.[0-9]+)?)(?:us|ms)-)?{ms}ms$",
        re.IGNORECASE,
    )
    candidates = []
    for path in trace_root.iterdir() if trace_root.is_dir() else []:
        dir_match = pattern.match(path.name)
        if not dir_match or not path.is_dir():
            continue
        link_gbps = float(dir_match.group(1))
        load_percent = float(dir_match.group(2))
        if abs(link_gbps * load_percent / 100.0 - target_gbps) <= 1e-6:
            candidates.append(path)
    if candidates:
        return sorted(candidates)[0]
    rate = match.group(1)
    rate_name = rate[:-2] if rate.endswith(".0") else rate
    path = trace_root / f"random-segment-traces-{rate_name}g-{ms}ms"
    return path if path.is_dir() else None


def discover_targets(
    runs_root: Path,
    trace_root: Path,
    scenario_filter: set[str] | None,
    bm_filter: set[str] | None,
    load_filter: set[str] | None,
) -> tuple[list[RunTarget], list[str]]:
    warnings: list[str] = []
    targets: list[RunTarget] = []

    if not runs_root.is_dir():
        raise FileNotFoundError(f"runs root does not exist: {runs_root}")

    scenarios = [path for path in sorted(runs_root.iterdir()) if path.is_dir()]
    if scenario_filter is not None:
        existing = {path.name for path in scenarios}
        for scenario in sorted(scenario_filter - existing):
            warnings.append(f"scenario not found: {scenario}")
        scenarios = [path for path in scenarios if path.name in scenario_filter]
        if not scenarios:
            raise FileNotFoundError(f"no matching scenario directories under {runs_root}")

    for scenario_dir in scenarios:
        bm_dirs = [
            path
            for path in sorted(scenario_dir.iterdir())
            if path.is_dir() and path.name not in {"summary", "analysis-timeseries"}
        ]
        if bm_filter is not None:
            existing = {path.name for path in bm_dirs}
            for bm in sorted(bm_filter - existing):
                warnings.append(f"BM not found under {scenario_dir.name}: {bm}")
            bm_dirs = [path for path in bm_dirs if path.name in bm_filter]
        for bm_dir in bm_dirs:
            load_dirs = [path for path in sorted(bm_dir.iterdir()) if path.is_dir() and LOAD_RE.match(path.name)]
            if load_filter is not None:
                existing = {path.name for path in load_dirs}
                for load in sorted(load_filter - existing):
                    warnings.append(f"load not found under {scenario_dir.name}/{bm_dir.name}: {load}")
                load_dirs = [path for path in load_dirs if path.name in load_filter]
            for load_dir in load_dirs:
                trace_dir = infer_trace_dir(trace_root, load_dir.name)
                if trace_dir is None:
                    warnings.append(f"trace not found for {scenario_dir.name}/{bm_dir.name}/{load_dir.name}; offered enqueue skipped")
                targets.append(
                    RunTarget(
                        scenario=scenario_dir.name,
                        bm=bm_dir.name,
                        load=load_dir.name,
                        run_dir=load_dir,
                        output_dir=scenario_dir / "analysis-timeseries" / bm_dir.name / load_dir.name,
                        trace_dir=trace_dir,
                    )
                )

    return targets, warnings


def write_errors(path: Path, errors: list[dict[str, str]]) -> None:
    if not errors:
        return
    path.parent.mkdir(parents=True, exist_ok=True)
    with path.open("w", newline="", encoding="ascii") as handle:
        fieldnames = ["scenario", "bm", "load", "run_dir", "error_type", "message"]
        writer = csv.DictWriter(handle, fieldnames=fieldnames)
        writer.writeheader()
        writer.writerows(errors)


def write_warnings(path: Path, warnings: list[str]) -> None:
    if not warnings:
        return
    path.parent.mkdir(parents=True, exist_ok=True)
    with path.open("w", encoding="ascii") as handle:
        for warning in warnings:
            handle.write(warning + "\n")


def build_single_switch_command(target: RunTarget, args: argparse.Namespace) -> list[str]:
    command = [
        sys.executable,
        str(SINGLE_SWITCH_SCRIPT),
        "--run-dir",
        str(target.run_dir),
        "--output-dir",
        str(target.output_dir),
        "--test-name",
        args.test_name,
        "--bin-us",
        str(args.bin_us),
        "--port-count",
        str(args.port_count),
        "--default-traffic-class",
        str(args.default_traffic_class),
        "--top-voq",
        str(args.top_voq),
    ]
    if target.trace_dir is not None:
        command.extend(["--trace-dir", str(target.trace_dir)])
    if args.enable_8qos:
        command.append("--enable-8qos")
    if args.summary_only:
        command.append("--summary-only")
    return command


def run_target(index: int, total: int, target: RunTarget, args: argparse.Namespace) -> dict[str, str]:
    label = f"{target.scenario}/{target.bm}/{target.load}"
    print(f"[{index}/{total}] start {label}", flush=True)
    completed = subprocess.run(
        build_single_switch_command(target, args),
        text=True,
        capture_output=True,
        check=False,
    )
    if completed.returncode != 0:
        message = completed.stderr.strip() or completed.stdout.strip() or f"exit code {completed.returncode}"
        return {
            "scenario": target.scenario,
            "bm": target.bm,
            "load": target.load,
            "run_dir": str(target.run_dir),
            "error_type": f"exit_{completed.returncode}",
            "message": message,
        }
    if completed.stderr.strip():
        print(completed.stderr.strip(), file=sys.stderr)
    print(f"[{index}/{total}] done {label}", flush=True)
    return {}


def main() -> int:
    args = parse_args()
    scenario_filter = split_filter(args.scenario)
    bm_filter = split_filter(args.bms)
    load_filter = split_filter(args.loads)

    try:
        targets, warnings = discover_targets(
            args.runs_root,
            args.trace_root,
            scenario_filter,
            bm_filter,
            load_filter,
        )
    except FileNotFoundError as exc:
        print(f"ERROR: {exc}", file=sys.stderr)
        return 2

    for warning in warnings:
        warn(warning)
    if not targets:
        print("ERROR: no matching relative UDP runs found", file=sys.stderr)
        return 2

    jobs = max(1, args.jobs)
    errors: list[dict[str, str]] = []
    completed = 0
    with ThreadPoolExecutor(max_workers=jobs) as executor:
        futures = {
            executor.submit(run_target, index, len(targets), target, args): target
            for index, target in enumerate(targets, start=1)
        }
        for future in as_completed(futures):
            target = futures[future]
            try:
                error = future.result()
            except Exception as exc:  # noqa: BLE001
                error = {
                    "scenario": target.scenario,
                    "bm": target.bm,
                    "load": target.load,
                    "run_dir": str(target.run_dir),
                    "error_type": type(exc).__name__,
                    "message": str(exc),
                }
                traceback.print_exc(file=sys.stderr)
            if error:
                errors.append(error)
                warn(f"failed {target.scenario}/{target.bm}/{target.load}: {error['message']}")
            else:
                completed += 1

    scenarios = sorted({target.run_dir.parents[1] for target in targets})
    for scenario_dir in scenarios:
        scenario_warnings = [warning for warning in warnings if scenario_dir.name in warning]
        scenario_errors = [error for error in errors if error["scenario"] == scenario_dir.name]
        write_warnings(scenario_dir / "analysis-timeseries" / "warnings.log", scenario_warnings)
        write_errors(scenario_dir / "analysis-timeseries" / "errors.csv", scenario_errors)

    print(f"Completed {completed}/{len(targets)} run(s)")
    if errors:
        print(f"Completed with {len(errors)} failed run(s); see analysis-timeseries/errors.csv", file=sys.stderr)
        return 1 if completed == 0 else 0
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
