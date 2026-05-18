#!/usr/bin/env python3

import argparse
import csv
import math
import os
import re
from concurrent.futures import ThreadPoolExecutor
from dataclasses import dataclass
from pathlib import Path

import matplotlib

matplotlib.use("Agg")
import matplotlib.pyplot as plt


SRAM_USAGE_TRACE_PATTERN = re.compile(
    r"^sram-buffer-usage-(?P<sim_name>.+)-(?P<role>leaf|spine)-(?P<index>\d+)\.csv$"
)
MMU_STATS_TRACE_PATTERN = re.compile(
    r"^mmu-stats-(?P<sim_name>.+)-(?P<role>leaf|spine)-(?P<index>\d+)\.csv$"
)
VALUE_SCALES = {
    "bytes": (1.0, "Bytes"),
    "kib": (1024.0, "KiB"),
    "mib": (1024.0 * 1024.0, "MiB"),
    "gib": (1024.0 * 1024.0 * 1024.0, "GiB"),
}


@dataclass(frozen=True)
class UsageTrace:
    sim_name: str
    role: str
    index: int
    path: Path


@dataclass(frozen=True)
class PlotJob:
    traces: list[UsageTrace]
    output_dir: Path
    sim_name: str
    role: str
    column: str
    time_unit: str
    value_unit: str


def parse_args(argv: list[str] | None = None) -> argparse.Namespace:
    parser = argparse.ArgumentParser(
        description="Plot per-MMU SRAM usage over time for hybrid-buffer leaf-spine results."
    )
    parser.add_argument(
        "--results-dir",
        type=Path,
        default="results/leaf-spine-ai-workload/16x16x16-400g",
        help="Result directory to scan recursively for sram-buffer-usage CSV files.",
    )
    parser.add_argument(
        "--output-dir",
        type=Path,
        default=None,
        help="Directory for generated plots. Defaults to <results_dir>/analysis.",
    )
    parser.add_argument(
        "--sim-name",
        default=None,
        help="Only plot traces for this simulation name. Defaults to all discovered runs.",
    )
    parser.add_argument(
        "--column",
        default="allocated_sram_bytes",
        choices=[
            "allocated_sram_bytes",
            "free_sram_bytes",
            "allocated_sram_buffers",
            "free_sram_buffers",
        ],
        help="CSV column to plot.",
    )
    parser.add_argument(
        "--value-unit",
        default="mib",
        choices=sorted(VALUE_SCALES.keys()),
        help="Unit used on the y-axis.",
    )
    parser.add_argument(
        "--time-unit",
        default="s",
        choices=["s", "ms", "us"],
        help="Unit used on the x-axis.",
    )
    parser.add_argument(
        "--workers",
        type=int,
        default=max(1, os.cpu_count() or 1),
        help="Number of worker threads used to render plots in parallel.",
    )
    return parser.parse_args(argv)


def discover_usage_traces(results_dir: Path, sim_name: str | None = None) -> dict[str, dict[str, list[UsageTrace]]]:
    grouped: dict[str, dict[str, list[UsageTrace]]] = {}
    candidates = sorted(results_dir.rglob("sram-buffer-usage-*.csv"))
    candidates.extend(sorted(results_dir.rglob("mmu-stats-*.csv")))
    for path in candidates:
        match = SRAM_USAGE_TRACE_PATTERN.fullmatch(path.name)
        if match is None:
            match = MMU_STATS_TRACE_PATTERN.fullmatch(path.name)
        if match is None:
            continue
        trace = UsageTrace(
            sim_name=match.group("sim_name"),
            role=match.group("role"),
            index=int(match.group("index")),
            path=path,
        )
        if sim_name is not None and trace.sim_name != sim_name:
            continue
        grouped.setdefault(trace.sim_name, {}).setdefault(trace.role, []).append(trace)

    for per_role in grouped.values():
        for role in per_role:
            per_role[role].sort(key=lambda item: item.index)

    return grouped


def load_series(csv_path: Path, column: str, time_scale: float, value_scale: float) -> tuple[list[float], list[float]]:
    times: list[float] = []
    values: list[float] = []
    with csv_path.open(newline="", encoding="ascii") as handle:
        reader = csv.DictReader(handle)
        if reader.fieldnames is None:
            raise ValueError(f"{csv_path} is missing a CSV header")
        resolved_column = column
        if resolved_column not in reader.fieldnames:
            # Current leaf-spine experiment outputs mmu-stats-*.csv, which reports
            # instantaneous SRAM occupancy under sram_buffered_bytes instead of
            # allocated_sram_bytes.
            if resolved_column == "allocated_sram_bytes" and "sram_buffered_bytes" in reader.fieldnames:
                resolved_column = "sram_buffered_bytes"
            else:
                raise ValueError(f"{csv_path} does not contain column '{column}'")
        if "time" not in reader.fieldnames:
            raise ValueError(f"{csv_path} does not contain column 'time'")
        for row in reader:
            times.append(float(row["time"]) * time_scale)
            values.append(float(row[resolved_column]) / value_scale)
    return times, values


def get_grid_shape(count: int) -> tuple[int, int]:
    if count <= 0:
        raise ValueError("count must be positive")
    if count == 1:
        return 1, 1
    if count == 2:
        return 1, 2
    if count == 4:
        return 2, 2
    cols = min(4, count)
    rows = math.ceil(count / cols)
    return rows, cols


def role_label(role: str) -> str:
    return "Leaf" if role == "leaf" else "Spine"


def build_plot_jobs(
    grouped: dict[str, dict[str, list[UsageTrace]]],
    output_dir: Path,
    column: str,
    time_unit: str,
    value_unit: str,
) -> list[PlotJob]:
    jobs: list[PlotJob] = []
    for sim_name in sorted(grouped):
        per_role = grouped[sim_name]
        for role in ("spine", "leaf"):
            traces = per_role.get(role, [])
            if not traces:
                continue
            jobs.append(
                PlotJob(
                    traces=traces,
                    output_dir=output_dir,
                    sim_name=sim_name,
                    role=role,
                    column=column,
                    time_unit=time_unit,
                    value_unit=value_unit,
                )
            )
    return jobs


def plot_role(
    traces: list[UsageTrace],
    output_dir: Path,
    sim_name: str,
    role: str,
    column: str,
    time_unit: str,
    value_unit: str,
) -> Path:
    if not traces:
        raise ValueError(f"No traces supplied for role {role}")

    time_scale = {"s": 1.0, "ms": 1000.0, "us": 1_000_000.0}[time_unit]
    value_scale, value_unit_label = VALUE_SCALES[value_unit]
    rows, cols = get_grid_shape(len(traces))
    fig, axes = plt.subplots(rows, cols, figsize=(4.0 * cols, 2.8 * rows), sharex=True)
    axes_list = axes.flatten().tolist() if hasattr(axes, "flatten") else [axes]

    for axis, trace in zip(axes_list, traces, strict=True):
        times, values = load_series(trace.path, column, time_scale, value_scale)
        axis.plot(times, values, linewidth=1.5, color="#1f77b4")
        axis.set_title(f"{role_label(role)} {trace.index}")
        axis.grid(True, linestyle=":", linewidth=0.8, alpha=0.7)
        if not times:
            axis.text(0.5, 0.5, "no data", ha="center", va="center", transform=axis.transAxes)

    for axis in axes_list[len(traces) :]:
        axis.set_visible(False)

    for row in range(rows):
        axes_list[row * cols].set_ylabel(value_unit_label)
    for axis in axes_list[max(0, (rows - 1) * cols) : rows * cols]:
        if axis.get_visible():
            axis.set_xlabel(f"Time ({time_unit})")

    fig.suptitle(f"{sim_name} {role_label(role)} MMU {column}")
    fig.tight_layout(rect=(0, 0, 1, 0.97))

    output_dir.mkdir(parents=True, exist_ok=True)
    output_png = output_dir / f"mmu-sram-usage-{sim_name}-{role}.png"
    output_pdf = output_png.with_suffix(".pdf")
    fig.savefig(output_png, dpi=300)
    fig.savefig(output_pdf)
    plt.close(fig)
    return output_png


def run_plot_job(job: PlotJob) -> Path:
    return plot_role(
        traces=job.traces,
        output_dir=job.output_dir,
        sim_name=job.sim_name,
        role=job.role,
        column=job.column,
        time_unit=job.time_unit,
        value_unit=job.value_unit,
    )


def main(argv: list[str] | None = None) -> int:
    args = parse_args(argv)
    output_dir = args.output_dir if args.output_dir is not None else args.results_dir / "analysis"
    grouped = discover_usage_traces(args.results_dir, args.sim_name)
    if not grouped:
        raise SystemExit(
            "No leaf-spine SRAM usage traces found. Re-run the simulation with "
            "EnableSramBufferUsageTracing() enabled."
        )

    if args.workers < 1:
        raise SystemExit("--workers must be at least 1")

    jobs = build_plot_jobs(grouped, output_dir, args.column, args.time_unit, args.value_unit)
    if args.workers == 1 or len(jobs) <= 1:
        output_paths = [run_plot_job(job) for job in jobs]
    else:
        with ThreadPoolExecutor(max_workers=min(args.workers, len(jobs))) as executor:
            output_paths = list(executor.map(run_plot_job, jobs))

    for output_path in output_paths:
        print(f"[plot] {output_path}")

    return 0


if __name__ == "__main__":
    raise SystemExit(main())
