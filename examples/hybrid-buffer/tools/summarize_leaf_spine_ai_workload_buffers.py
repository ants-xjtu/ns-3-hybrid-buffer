#!/usr/bin/env python3

import argparse
import csv
import math
import os
import re
import time
from concurrent.futures import ProcessPoolExecutor
from dataclasses import dataclass
from pathlib import Path
from typing import Any


MMU_TRACE_PATTERN = re.compile(
    r"^mmu-stats-(?P<sim_name>.+)-(?P<role>leaf|spine)-(?P<index>\d+)\.csv$"
)
MESSAGE_SIZE_PATTERN = re.compile(r"(?:^|-)(?:rx|msg)(?P<message_size>\d+)mb(?:$|-)")
SKEW_PATTERN = re.compile(r"(?:^|-)skew(?P<skew>[0-9A-Za-z.]+)(?:$|-)")
GROUP_PATTERN = re.compile(
    r"(?:^|-)(?P<group>leaf-balanced\d+|contiguous\d+|stride16|stride)(?:$|-)"
)
WORKLOAD_PATTERN = re.compile(r"^(?P<workload>alltoallv|alltoall|ring)(?:-|$)")


@dataclass(frozen=True)
class MmuTrace:
    topology: str
    scenario: str
    bm: str
    workload: str
    group_mode: str
    message_size_mb: str
    rx_mb: str
    skew: str
    sim_name: str
    role: str
    index: int
    run_dir: Path
    path: Path


def parse_args(argv: list[str] | None = None) -> argparse.Namespace:
    parser = argparse.ArgumentParser(
        description=(
            "Summarize leaf-spine AI workload MMU buffer peaks, averages, and drops from results/."
        )
    )
    parser.add_argument(
        "results_dir",
        nargs="?",
        type=Path,
        default=Path("results"),
        help="Root result directory to scan. Default: results.",
    )
    parser.add_argument(
        "--output-dir",
        type=Path,
        default=None,
        help="Directory for summary CSV files. Defaults to <results_dir>/analysis.",
    )
    parser.add_argument(
        "--name-filter",
        default="leaf-spine-ai",
        help=(
            "Only include run directories or trace names containing this text. "
            "Use an empty string to disable. Default: leaf-spine-ai."
        ),
    )
    parser.add_argument(
        "--topology-regex",
        default=None,
        help="Only include topology directory names matching this regular expression.",
    )
    parser.add_argument(
        "--scenario-regex",
        default=None,
        help="Only include scenario directory names matching this regular expression.",
    )
    parser.add_argument(
        "--workers",
        type=int,
        default=max(1, min(os.cpu_count() or 1, 8)),
        help=(
            "Number of worker processes. Each task scans one complete scenario/run_dir. "
            "Default: min(cpu, 8)."
        ),
    )
    parser.add_argument(
        "--scenario-output-dir",
        type=Path,
        default=None,
        help=(
            "Directory for per-scenario switch CSV files. "
            "Defaults to <output-dir>/scenarios."
        ),
    )
    parser.add_argument(
        "--summary-csv",
        default="leaf-spine-ai-workload-buffer-summary.csv",
        help="Per-scenario output CSV filename.",
    )
    return parser.parse_args(argv)


def natural_sort_key(value: str) -> list[int | str]:
    key: list[int | str] = []
    for part in re.split(r"(\d+)", value):
        if not part:
            continue
        key.append(int(part) if part.isdigit() else part.lower())
    return key


def sanitize_filename(value: str) -> str:
    return re.sub(r"[^0-9A-Za-z_.-]+", "-", value).strip("-")


def role_sort_key(role: str) -> tuple[int, str]:
    order = {"leaf": 0, "spine": 1}
    return (order.get(role, len(order)), role)


def parse_scenario_name(scenario: str) -> dict[str, str]:
    workload = ""
    group_mode = ""
    message_size_mb = ""
    skew = ""

    if match := WORKLOAD_PATTERN.search(scenario):
        workload = match.group("workload")
    if match := GROUP_PATTERN.search(scenario):
        group_mode = match.group("group")
    if match := MESSAGE_SIZE_PATTERN.search(scenario):
        message_size_mb = match.group("message_size")
    if match := SKEW_PATTERN.search(scenario):
        skew = match.group("skew")

    return {
        "workload": workload,
        "group_mode": group_mode,
        "message_size_mb": message_size_mb,
        "rx_mb": message_size_mb,
        "skew": skew,
    }


def discover_traces(
    results_dir: Path,
    name_filter: str,
    topology_regex: str | None,
    scenario_regex: str | None,
) -> list[MmuTrace]:
    topology_re = re.compile(topology_regex) if topology_regex else None
    scenario_re = re.compile(scenario_regex) if scenario_regex else None
    traces: list[MmuTrace] = []

    for mmu_dir in sorted(results_dir.rglob("mmu")):
        if not mmu_dir.is_dir():
            continue
        run_dir = mmu_dir.parent
        scenario_dir = run_dir.parent
        topology_dir = scenario_dir.parent
        topology = topology_dir.name
        scenario = scenario_dir.name
        bm = run_dir.name

        if name_filter and name_filter not in str(run_dir):
            continue
        if topology_re and topology_re.search(topology) is None:
            continue
        if scenario_re and scenario_re.search(scenario) is None:
            continue

        scenario_fields = parse_scenario_name(scenario)
        for path in sorted(mmu_dir.glob("mmu-stats-*.csv")):
            match = MMU_TRACE_PATTERN.fullmatch(path.name)
            if match is None:
                continue
            if name_filter and name_filter not in path.name and name_filter not in str(run_dir):
                continue
            traces.append(
                MmuTrace(
                    topology=topology,
                    scenario=scenario,
                    bm=bm,
                    workload=scenario_fields["workload"],
                    group_mode=scenario_fields["group_mode"],
                    message_size_mb=scenario_fields["message_size_mb"],
                    rx_mb=scenario_fields["rx_mb"],
                    skew=scenario_fields["skew"],
                    sim_name=match.group("sim_name"),
                    role=match.group("role"),
                    index=int(match.group("index")),
                    run_dir=run_dir,
                    path=path,
                )
            )

    return traces


def parse_int_field(field: bytes) -> int:
    if not field:
        return 0
    value = 0
    for char in field:
        if 48 <= char <= 57:
            value = value * 10 + (char - 48)
        elif char == 46:
            break
        else:
            break
    return value


def parse_float_field(field: bytes) -> float:
    if not field:
        return 0.0
    return float(field)


def scan_mmu_csv(path: Path) -> dict[str, int | float]:
    row_count = 0
    first_time: float | None = None
    previous_time: float | None = None
    previous_total = 0
    previous_sram = 0
    previous_dram = 0
    weighted_total_sum = 0.0
    weighted_sram_sum = 0.0
    weighted_dram_sum = 0.0
    sample_total_sum = 0
    sample_sram_sum = 0
    sample_dram_sum = 0
    weighted_duration = 0.0

    peak_total_bytes = 0
    peak_sram_bytes = 0
    peak_dram_bytes = 0
    peak_total_pkts = 0
    peak_sram_pkts = 0
    peak_dram_pkts = 0
    total_dropped_bytes = 0
    total_dropped_pkts = 0
    sram_dropped_bytes = 0
    sram_dropped_pkts = 0
    dram_dropped_bytes = 0
    dram_dropped_pkts = 0
    aqm_dropped_bytes = 0
    aqm_dropped_pkts = 0

    with path.open("rb") as handle:
        header = handle.readline()
        if not header:
            return {}

        for line in handle:
            fields = line.rstrip(b"\r\n").split(b",")
            if len(fields) < 15:
                continue

            time_s = parse_float_field(fields[0])
            sram_bytes = parse_int_field(fields[1])
            sram_pkts = parse_int_field(fields[2])
            dram_bytes = parse_int_field(fields[3])
            dram_pkts = parse_int_field(fields[4])
            total_bytes = parse_int_field(fields[5])
            total_pkts = parse_int_field(fields[6])
            row_total_dropped_bytes = parse_int_field(fields[7])
            row_total_dropped_pkts = parse_int_field(fields[8])
            row_sram_dropped_pkts = parse_int_field(fields[9])
            row_sram_dropped_bytes = parse_int_field(fields[10])
            row_dram_dropped_pkts = parse_int_field(fields[11])
            row_dram_dropped_bytes = parse_int_field(fields[12])
            row_aqm_dropped_pkts = parse_int_field(fields[13])
            row_aqm_dropped_bytes = parse_int_field(fields[14])

            if previous_time is not None and time_s >= previous_time:
                delta = time_s - previous_time
                weighted_total_sum += previous_total * delta
                weighted_sram_sum += previous_sram * delta
                weighted_dram_sum += previous_dram * delta
                weighted_duration += delta

            if first_time is None:
                first_time = time_s
            previous_time = time_s
            previous_total = total_bytes
            previous_sram = sram_bytes
            previous_dram = dram_bytes
            row_count += 1

            sample_total_sum += total_bytes
            sample_sram_sum += sram_bytes
            sample_dram_sum += dram_bytes
            peak_total_bytes = max(peak_total_bytes, total_bytes)
            peak_sram_bytes = max(peak_sram_bytes, sram_bytes)
            peak_dram_bytes = max(peak_dram_bytes, dram_bytes)
            peak_total_pkts = max(peak_total_pkts, total_pkts)
            peak_sram_pkts = max(peak_sram_pkts, sram_pkts)
            peak_dram_pkts = max(peak_dram_pkts, dram_pkts)
            total_dropped_bytes = max(total_dropped_bytes, row_total_dropped_bytes)
            total_dropped_pkts = max(total_dropped_pkts, row_total_dropped_pkts)
            sram_dropped_bytes = max(sram_dropped_bytes, row_sram_dropped_bytes)
            sram_dropped_pkts = max(sram_dropped_pkts, row_sram_dropped_pkts)
            dram_dropped_bytes = max(dram_dropped_bytes, row_dram_dropped_bytes)
            dram_dropped_pkts = max(dram_dropped_pkts, row_dram_dropped_pkts)
            aqm_dropped_bytes = max(aqm_dropped_bytes, row_aqm_dropped_bytes)
            aqm_dropped_pkts = max(aqm_dropped_pkts, row_aqm_dropped_pkts)

    if row_count == 0:
        return {}

    trace_start = first_time if first_time is not None else 0.0
    trace_end = previous_time if previous_time is not None else trace_start
    sample_count = float(row_count)
    if weighted_duration > 0:
        avg_total_time = weighted_total_sum / weighted_duration
        avg_sram_time = weighted_sram_sum / weighted_duration
        avg_dram_time = weighted_dram_sum / weighted_duration
    else:
        avg_total_time = sample_total_sum / sample_count
        avg_sram_time = sample_sram_sum / sample_count
        avg_dram_time = sample_dram_sum / sample_count

    return {
        "row_count": row_count,
        "trace_start_s": trace_start,
        "trace_end_s": trace_end,
        "trace_duration_s": trace_end - trace_start,
        "weighted_duration_s": weighted_duration,
        "peak_total_buffered_bytes": peak_total_bytes,
        "peak_sram_buffered_bytes": peak_sram_bytes,
        "peak_dram_buffered_bytes": peak_dram_bytes,
        "peak_total_buffered_pkts": peak_total_pkts,
        "peak_sram_buffered_pkts": peak_sram_pkts,
        "peak_dram_buffered_pkts": peak_dram_pkts,
        "avg_total_buffered_bytes_time_weighted": avg_total_time,
        "avg_sram_buffered_bytes_time_weighted": avg_sram_time,
        "avg_dram_buffered_bytes_time_weighted": avg_dram_time,
        "avg_total_buffered_bytes_sample": sample_total_sum / sample_count,
        "avg_sram_buffered_bytes_sample": sample_sram_sum / sample_count,
        "avg_dram_buffered_bytes_sample": sample_dram_sum / sample_count,
        "total_dropped_bytes": total_dropped_bytes,
        "total_dropped_pkts": total_dropped_pkts,
        "sram_dropped_bytes": sram_dropped_bytes,
        "sram_dropped_pkts": sram_dropped_pkts,
        "dram_dropped_bytes": dram_dropped_bytes,
        "dram_dropped_pkts": dram_dropped_pkts,
        "aqm_dropped_bytes": aqm_dropped_bytes,
        "aqm_dropped_pkts": aqm_dropped_pkts,
    }


def summarize_trace(trace: MmuTrace) -> dict[str, Any] | None:
    summary = scan_mmu_csv(trace.path)
    if not summary:
        return None
    return {
        "topology": trace.topology,
        "scenario": trace.scenario,
        "bm": trace.bm,
        "workload": trace.workload,
        "group_mode": trace.group_mode,
        "message_size_mb": trace.message_size_mb,
        "rx_mb": trace.rx_mb,
        "skew": trace.skew,
        "sim_name": trace.sim_name,
        "role": trace.role,
        "index": trace.index,
        "run_dir": str(trace.run_dir),
        "trace_path": str(trace.path),
        **summary,
    }


def group_traces_by_scenario(traces: list[MmuTrace]) -> list[list[MmuTrace]]:
    grouped: dict[tuple[str, str, str, str], list[MmuTrace]] = {}
    for trace in traces:
        grouped.setdefault(
            (trace.topology, trace.scenario, trace.bm, str(trace.run_dir)),
            [],
        ).append(trace)

    scenario_traces: list[list[MmuTrace]] = []
    for key in sorted(
        grouped,
        key=lambda item: (natural_sort_key(item[0]), natural_sort_key(item[1]), item[2], item[3]),
    ):
        scenario_traces.append(
            sorted(grouped[key], key=lambda trace: (role_sort_key(trace.role), trace.index))
        )
    return scenario_traces


def summarize_scenario_traces(traces: list[MmuTrace]) -> list[dict[str, Any]]:
    if not traces:
        return []

    first = traces[0]
    label = f"{first.topology}/{first.scenario}/{first.bm}"
    start = time.monotonic()
    print(f"[worker {os.getpid()}] start {label}: {len(traces)} MMU traces", flush=True)

    rows: list[dict[str, Any]] = []
    for trace in traces:
        row = summarize_trace(trace)
        if row is not None:
            rows.append(row)

    elapsed = time.monotonic() - start
    print(
        f"[worker {os.getpid()}] done  {label}: {len(rows)} switches in {elapsed:.1f}s",
        flush=True,
    )
    return rows


def percentile_nearest_rank(values: list[float], fraction: float) -> float:
    if not values:
        return 0.0
    ordered = sorted(values)
    index = min(len(ordered) - 1, max(0, math.ceil(fraction * len(ordered)) - 1))
    return ordered[index]


def average(values: list[float]) -> float:
    return sum(values) / len(values) if values else 0.0


def read_drop_stats(run_dir: Path) -> dict[str, int]:
    packets = 0
    bytes_ = 0
    drop_dir = run_dir / "drop"
    if not drop_dir.is_dir():
        return {"drop_stats_pkts": 0, "drop_stats_bytes": 0}

    for path in drop_dir.glob("drop-stats-*.csv"):
        with path.open(newline="", encoding="ascii") as handle:
            reader = csv.DictReader(handle)
            for row in reader:
                packets += int(float(row.get("packets") or 0))
                bytes_ += int(float(row.get("bytes") or 0))
    return {"drop_stats_pkts": packets, "drop_stats_bytes": bytes_}


def load_metric_values(path: Path, field: str) -> list[int]:
    if not path.is_file():
        return []
    values: list[int] = []
    with path.open(newline="", encoding="ascii") as handle:
        reader = csv.DictReader(handle)
        if reader.fieldnames is None or field not in reader.fieldnames:
            return []
        for row in reader:
            values.append(int(float(row[field])))
    return values


def read_run_metrics(run_dir: Path) -> dict[str, int | float]:
    jct_values: list[int] = []
    fct_values: list[int] = []
    for path in run_dir.glob("ai-jct-*.csv"):
        jct_values.extend(load_metric_values(path, "jct_ns"))
    rdma_dir = run_dir / "rdma"
    if rdma_dir.is_dir():
        for path in rdma_dir.glob("rdma-fct-*.csv"):
            fct_values.extend(load_metric_values(path, "fct_ns"))

    metrics: dict[str, int | float] = {
        "job_count": len(jct_values),
        "flow_count": len(fct_values),
        "max_jct_ns": max(jct_values) if jct_values else 0,
        "avg_jct_ns": average([float(value) for value in jct_values]),
        "p99_jct_ns": percentile_nearest_rank([float(value) for value in jct_values], 0.99),
        "max_fct_ns": max(fct_values) if fct_values else 0,
        "avg_fct_ns": average([float(value) for value in fct_values]),
        "p99_fct_ns": percentile_nearest_rank([float(value) for value in fct_values], 0.99),
    }
    metrics.update(read_drop_stats(run_dir))
    return metrics


def build_role_summary(switch_rows: list[dict[str, Any]]) -> list[dict[str, Any]]:
    grouped: dict[tuple[str, str, str, str], list[dict[str, Any]]] = {}
    for row in switch_rows:
        grouped.setdefault(
            (row["topology"], row["scenario"], row["bm"], row["role"]),
            [],
        ).append(row)

    rows: list[dict[str, Any]] = []
    run_metric_cache: dict[str, dict[str, int | float]] = {}
    for key in sorted(
        grouped,
        key=lambda item: (
            natural_sort_key(item[0]),
            natural_sort_key(item[1]),
            item[2],
            role_sort_key(item[3]),
        ),
    ):
        group_rows = sorted(grouped[key], key=lambda row: int(row["index"]))
        first = group_rows[0]
        run_dir = first["run_dir"]
        if run_dir not in run_metric_cache:
            run_metric_cache[run_dir] = read_run_metrics(Path(run_dir))
        run_metrics = run_metric_cache[run_dir]

        peak_total_values = [int(row["peak_total_buffered_bytes"]) for row in group_rows]
        peak_sram_values = [int(row["peak_sram_buffered_bytes"]) for row in group_rows]
        peak_dram_values = [int(row["peak_dram_buffered_bytes"]) for row in group_rows]
        avg_total_values = [
            float(row["avg_total_buffered_bytes_time_weighted"]) for row in group_rows
        ]
        avg_sram_values = [
            float(row["avg_sram_buffered_bytes_time_weighted"]) for row in group_rows
        ]
        avg_dram_values = [
            float(row["avg_dram_buffered_bytes_time_weighted"]) for row in group_rows
        ]
        peak_row = max(group_rows, key=lambda row: float(row["peak_total_buffered_bytes"]))

        rows.append(
            {
                "topology": first["topology"],
                "scenario": first["scenario"],
                "bm": first["bm"],
                "workload": first["workload"],
                "group_mode": first["group_mode"],
                "message_size_mb": first["message_size_mb"],
                "rx_mb": first["rx_mb"],
                "skew": first["skew"],
                "sim_name": first["sim_name"],
                "role": first["role"],
                "switch_count": len(group_rows),
                "peak_switch_index": peak_row["index"],
                "peak_total_buffered_bytes": max(peak_total_values),
                "peak_sram_buffered_bytes": max(peak_sram_values),
                "peak_dram_buffered_bytes": max(peak_dram_values),
                "p50_switch_peak_total_buffered_bytes": percentile_nearest_rank(
                    peak_total_values, 0.50
                ),
                "p90_switch_peak_total_buffered_bytes": percentile_nearest_rank(
                    peak_total_values, 0.90
                ),
                "p95_switch_peak_total_buffered_bytes": percentile_nearest_rank(
                    peak_total_values, 0.95
                ),
                "avg_switch_peak_total_buffered_bytes": average(peak_total_values),
                "avg_total_buffered_bytes_time_weighted": average(avg_total_values),
                "avg_sram_buffered_bytes_time_weighted": average(avg_sram_values),
                "avg_dram_buffered_bytes_time_weighted": average(avg_dram_values),
                "max_switch_avg_total_buffered_bytes_time_weighted": max(avg_total_values),
                "sum_total_dropped_pkts_from_mmu": sum(
                    int(row["total_dropped_pkts"]) for row in group_rows
                ),
                "sum_total_dropped_bytes_from_mmu": sum(
                    int(row["total_dropped_bytes"]) for row in group_rows
                ),
                "sum_sram_dropped_pkts_from_mmu": sum(
                    int(row["sram_dropped_pkts"]) for row in group_rows
                ),
                "sum_sram_dropped_bytes_from_mmu": sum(
                    int(row["sram_dropped_bytes"]) for row in group_rows
                ),
                "sum_dram_dropped_pkts_from_mmu": sum(
                    int(row["dram_dropped_pkts"]) for row in group_rows
                ),
                "sum_dram_dropped_bytes_from_mmu": sum(
                    int(row["dram_dropped_bytes"]) for row in group_rows
                ),
                "sum_aqm_dropped_pkts_from_mmu": sum(
                    int(row["aqm_dropped_pkts"]) for row in group_rows
                ),
                "sum_aqm_dropped_bytes_from_mmu": sum(
                    int(row["aqm_dropped_bytes"]) for row in group_rows
                ),
                **run_metrics,
                "run_dir": run_dir,
            }
        )
    return rows


def write_csv(path: Path, rows: list[dict[str, Any]]) -> None:
    if not rows:
        path.write_text("", encoding="ascii")
        return
    fieldnames = list(rows[0].keys())
    with path.open("w", newline="", encoding="ascii") as handle:
        writer = csv.DictWriter(handle, fieldnames=fieldnames, extrasaction="ignore")
        writer.writeheader()
        writer.writerows(rows)



def write_per_scenario_switch_csvs(
    output_dir: Path,
    switch_rows: list[dict[str, Any]],
) -> list[Path]:
    grouped: dict[tuple[str, str, str], list[dict[str, Any]]] = {}
    for row in switch_rows:
        grouped.setdefault((row["topology"], row["scenario"], row["bm"]), []).append(row)

    output_dir.mkdir(parents=True, exist_ok=True)
    written: list[Path] = []
    for topology, scenario, bm in sorted(
        grouped,
        key=lambda item: (natural_sort_key(item[0]), natural_sort_key(item[1]), item[2]),
    ):
        rows = sorted(
            grouped[(topology, scenario, bm)],
            key=lambda row: (role_sort_key(row["role"]), int(row["index"])),
        )
        filename = sanitize_filename(f"{topology}__{scenario}__{bm}__switch-buffer-summary.csv")
        path = output_dir / filename
        write_csv(path, rows)
        written.append(path)
    return written


def main(argv: list[str] | None = None) -> int:
    args = parse_args(argv)
    output_dir = args.output_dir or (args.results_dir / "analysis")
    output_dir.mkdir(parents=True, exist_ok=True)
    scenario_output_dir = args.scenario_output_dir or (output_dir / "scenarios")

    traces = discover_traces(
        args.results_dir,
        args.name_filter,
        args.topology_regex,
        args.scenario_regex,
    )
    if not traces:
        raise SystemExit(f"No leaf-spine AI workload MMU traces found under {args.results_dir}")

    scenario_traces = group_traces_by_scenario(traces)
    switch_rows: list[dict[str, Any]] = []
    with ProcessPoolExecutor(max_workers=args.workers) as executor:
        for scenario_rows in executor.map(summarize_scenario_traces, scenario_traces, chunksize=1):
            switch_rows.extend(scenario_rows)

    switch_rows.sort(
        key=lambda row: (
            natural_sort_key(row["topology"]),
            natural_sort_key(row["scenario"]),
            row["bm"],
            role_sort_key(row["role"]),
            int(row["index"]),
        )
    )
    role_rows = build_role_summary(switch_rows)

    summary_csv = output_dir / args.summary_csv
    scenario_csvs = write_per_scenario_switch_csvs(scenario_output_dir, switch_rows)
    write_csv(summary_csv, role_rows)

    print(f"Scanned {len(switch_rows)} MMU traces across {len(scenario_traces)} scenarios")
    print(f"Wrote {len(scenario_csvs)} per-scenario switch CSV files: {scenario_output_dir}")
    print(f"Wrote per-scenario summary: {summary_csv}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
