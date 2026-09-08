#!/usr/bin/env python3
"""Process PCAP trace summary data without rendering plots.

The plotting scripts in this directory intentionally mix data collection and
matplotlib rendering.  This stage keeps the expensive, independent
``(load, BM)`` reads in worker processes and leaves all CSV writing to the
parent process.  Consequently no worker shares a matplotlib figure, cache, or
output file with another worker.
The default ``legacy`` layout writes the per-load CSV files directly
under ``output-dir/<load>/``.  The ``unified`` layout is intended for the
shared simulation/plotting pipeline and writes the same files under
``output-dir/by-load/<load>/`` plus one merged BM summary at
``output-dir/across-load/bm-summary.csv``.  The latter is generated only from
the successfully processed loads and is kept deterministic by sorting loads
numerically when load metadata is available.
"""

from __future__ import annotations

import argparse
import csv
import logging
import re
import shlex
import sys
from concurrent.futures import ProcessPoolExecutor, as_completed
from pathlib import Path
from typing import Any, Iterable, NamedTuple


SCRIPT_DIR = Path(__file__).resolve().parent
if str(SCRIPT_DIR) not in sys.path:
    sys.path.insert(0, str(SCRIPT_DIR))

import plot_pcap_trace_drop_summary as common
import voq_hit_rate_summary as hit_rate


LOGGER = logging.getLogger("pcap_trace_summary_data")
DEFAULT_PARALLEL = 2
FLOW_CSV_NAME = "generated-traffic-flows.csv"
LAYOUT_LEGACY = "legacy"
LAYOUT_UNIFIED = "unified"
LAYOUTS = (LAYOUT_LEGACY, LAYOUT_UNIFIED)

SUMMARY_FIELDS = (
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
    *hit_rate.SUMMARY_FIELDS,
)
USAGE_FIELDS = ("bm", "usage_key", "time", "value")
VOQ_FIELDS = ("bm", "time", "congested_voq_count")
HIT_RATE_VOQ_FIELDS = ("bm", "run_name", *hit_rate.VOQ_FIELDS)
FLOW_CDF_FIELDS = ("flow_size_bytes", "cdf_percent")
FLOW_SUMMARY_FIELDS = (
    "rate_load",
    "flow_count",
    "avg_flow_size_bytes",
    "p99_flow_size_bytes",
)
MATRIX_FIELDS = ("src_port", "dst_port", "demand_bytes")
HOTSPOT_FIELDS = (
    "rank",
    "port_index",
    "ingress_bytes",
    "average_ingress_gbps",
    "port_egress_rate_gbps",
    "egress_load_percent",
)


class RunTask(NamedTuple):
    """One independent load/BM unit sent to a process worker."""

    load_label: str
    bm: str
    run_dir: Path
    run_name: str
    gbps: float
    segment_ms: float
    link_gbps: float | None
    load_percent: float | None
    total_us: int
    test_name: str | None
    port_count: int | None


class TaskResult(NamedTuple):
    """Pickle-friendly data returned by one worker.

    Flow sizes themselves are deliberately not returned.  A load can have a
    very large generated-flow CSV and only one deterministic representative is
    needed.  Workers validate and aggregate their own CSV; the parent rereads
    the selected representative once to form its CDF.
    """

    load_label: str
    bm: str
    flow_csv: str | None
    summary_row: dict[str, Any] | None
    usage_rows: list[dict[str, Any]]
    voq_rows: list[dict[str, Any]]
    demand_matrix: list[list[int]]
    port_rate_gbps: float
    hit_rate_rows: list[dict[str, Any]] = []


def _parse_number(value: str) -> float:
    return float(value)


def _format_number(value: float) -> str:
    return f"{value:.12g}"


def _duration_us(args: argparse.Namespace) -> int:
    if args.total_us is not None:
        total_us = args.total_us
    elif args.segment_ms is not None:
        total_us = args.segment_ms * 1000
    else:
        # The existing summary scripts default to a one millisecond segment.
        total_us = 1000
    if total_us <= 0:
        raise ValueError("total/segment duration must be positive")
    return int(total_us)


def _normalise_bms(values: Iterable[str] | None, results_root: Path) -> list[str]:
    if values is None:
        # Discover all BM directories by default.  This keeps newly added BMs
        # visible without requiring this data-only stage to duplicate a list
        # owned by the simulator.
        if not results_root.is_dir():
            return []
        values = (path.name for path in results_root.iterdir() if path.is_dir())

    selected: set[str] = set()
    for value in values:
        for bm in str(value).split(","):
            bm = bm.strip()
            if bm:
                selected.add(bm)
    return sorted(selected)


def _scenario_for_dir(
    run_dir: Path,
    total_us: int,
    link_gbps: float | None,
    input_bin_us: int | None,
) -> common.RunScenario | None:
    """Parse current names and pipeline names with optional trace suffixes."""

    scenario = common.parse_run_scenario(run_dir, total_us, link_gbps, input_bin_us)
    if scenario is not None:
        return scenario

    # Newer trace-generation modes append these metadata suffixes to a run
    # directory.  The common parser intentionally remains strict for the
    # legacy plot scripts, so parse the stable prefix here and retain the full
    # directory name as the load label.
    suffix_match = re.search(r"-(?:sip-dip-|timeslice-|aggregate|ablation)", run_dir.name)
    if suffix_match is None:
        return None
    base_name = run_dir.name[: suffix_match.start()]
    base = common.parse_run_scenario(run_dir.with_name(
        base_name), total_us, link_gbps, input_bin_us)
    if base is None:
        return None
    return base._replace(run_dir=run_dir, run_name=run_dir.name)


def discover_tasks(
    results_root: Path,
    total_us: int,
    input_bin_us: int | None = None,
    link_gbps: float | None = None,
    bms: Iterable[str] | None = None,
    test_name: str | None = None,
    port_count: int | None = None,
) -> list[RunTask]:
    """Find every selected BM/load run in deterministic order."""

    tasks: list[RunTask] = []
    for bm in _normalise_bms(bms, results_root):
        bm_dir = results_root / bm
        if not bm_dir.is_dir():
            continue
        for run_dir in sorted(path for path in bm_dir.iterdir() if path.is_dir()):
            scenario = _scenario_for_dir(run_dir, total_us, link_gbps, input_bin_us)
            if scenario is None:
                continue
            if link_gbps is not None and (
                scenario.link_gbps is None
                or abs(scenario.link_gbps - link_gbps) > 1e-9
            ):
                continue
            if input_bin_us is not None and scenario.bin_us != input_bin_us:
                continue
            tasks.append(
                RunTask(
                    load_label=scenario.run_name,
                    bm=bm,
                    run_dir=scenario.run_dir,
                    run_name=scenario.run_name,
                    gbps=scenario.gbps,
                    segment_ms=scenario.segment_ms,
                    link_gbps=scenario.link_gbps,
                    load_percent=scenario.load_percent,
                    total_us=total_us,
                    test_name=test_name,
                    port_count=port_count,
                )
            )
    return sorted(tasks, key=lambda task: (task.load_label, task.bm, str(task.run_dir)))


def _safe_series(
    rows: list[dict[str, str]],
    value_key: str,
) -> list[tuple[float, int]]:
    if not rows or value_key not in rows[0]:
        return []
    return common.read_time_series_from_rows(rows, value_key)


def _read_flow_data(
    run_dir: Path,
    port_count: int | None,
) -> tuple[str | None, list[list[int]]]:
    candidates = sorted(run_dir.rglob(FLOW_CSV_NAME))
    if not candidates:
        return None, []

    flow_csv = candidates[0]
    with flow_csv.open(newline="", encoding="ascii") as handle:
        reader = csv.DictReader(handle)
        fields = set(reader.fieldnames or ())
        required = {"src_port", "dst_port", "flow_size_bytes"}
        if not required.issubset(fields):
            missing = ", ".join(sorted(required - fields))
            raise ValueError(f"missing required flow columns ({missing}) in {flow_csv}")
        records = [
            (
                int(row["src_port"]),
                int(row["dst_port"]),
                int(row["flow_size_bytes"]),
            )
            for row in reader
        ]

    if not records:
        raise ValueError(f"no generated flows in {flow_csv}")
    inferred_port_count = max(max(src, dst) for src, dst, _ in records) + 1
    matrix_size = port_count if port_count is not None else inferred_port_count
    if matrix_size < inferred_port_count:
        raise ValueError(
            f"--port-count {matrix_size} is smaller than a port index in {flow_csv}"
        )
    matrix = [[0 for _ in range(matrix_size)] for _ in range(matrix_size)]
    for src, dst, flow_size_bytes in records:
        matrix[src][dst] += flow_size_bytes
    return str(flow_csv), matrix


def _worker(task: RunTask) -> TaskResult:
    """Read one BM/load run; this function must remain top-level for pickling."""

    try:
        run_test_name = common.infer_test_name(task.run_dir, task.test_name)
    except ValueError:
        # Generated-flow-only runs still provide CDF/matrix data even when no
        # simulator statistic identifies a test name.
        run_test_name = task.test_name or ""
    hit_rate_rows = hit_rate.read_voq_hit_rates(
        task.run_dir,
        run_test_name or task.test_name,
        task.bm,
    )
    hit_rate_summary = hit_rate.summarize_hit_rates(hit_rate_rows, task.bm)
    tm_stats_path = task.run_dir / f"tm-stats-{run_test_name}.csv"
    tm_stats_rows: list[dict[str, str]] = []
    if tm_stats_path.is_file():
        tm_stats_rows = common.read_csv_rows(tm_stats_path)

    flow_monitor_path = common.build_flow_monitor_path(task.run_dir, run_test_name)
    if flow_monitor_path.is_file():
        flow_totals = common.summarize_flow_monitor(flow_monitor_path)
    elif tm_stats_rows:
        flow_totals = {
            "tx_packets": 0,
            "rx_packets": 0,
            "tx_bytes": 0,
            "rx_bytes": 0,
            "xml_lost_packets": 0,
            "total_dropped_pkts": common.read_last_counter(
                tm_stats_rows, "total_dropped_pkts"
            ),
            "total_dropped_bytes": common.read_last_counter(
                tm_stats_rows, "total_dropped_bytes"
            ),
            "delivery_ratio": 0.0,
            "drop_rate": 0.0,
        }
    elif not tm_stats_rows:
        # Match collect_rows: a run without either source is skipped rather
        # than turning an otherwise valid multi-load batch into a failure. A
        # VOQ-only run is still retained so its hit-rate data is not lost.
        summary_row = None
        if hit_rate_rows:
            summary_row = {
                "bm": task.bm,
                "run_name": task.run_name,
                **hit_rate_summary,
            }
        flow_csv, demand_matrix = _read_flow_data(task.run_dir, task.port_count)
        port_rate = task.link_gbps if task.link_gbps is not None else task.gbps
        return TaskResult(
            task.load_label,
            task.bm,
            flow_csv,
            summary_row,
            [],
            [],
            demand_matrix,
            port_rate,
            hit_rate_rows,
        )
    else:
        raise AssertionError("unreachable source selection")

    row: dict[str, Any] = {
        "bm": task.bm,
        "run_name": task.run_name,
        "gbps": task.gbps,
        "link_gbps": task.link_gbps if task.link_gbps is not None else "",
        "load_percent": task.load_percent if task.load_percent is not None else "",
        "segment_ms": task.segment_ms,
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
        **hit_rate_summary,
    }
    if tm_stats_rows:
        row["sram_dropped_pkts"] = common.read_last_counter(
            tm_stats_rows, "sram_dropped_pkts"
        )
        row["dram_dropped_pkts"] = common.read_last_counter(
            tm_stats_rows, "dram_dropped_pkts"
        )
        total_series = _safe_series(tm_stats_rows, "total_buffered_bytes")
        if total_series:
            row["avg_total_buffered_bytes"] = common.compute_average(total_series)
            row["peak_total_buffered_bytes"] = max(value for _, value in total_series)

    usage_rows: list[dict[str, Any]] = []
    for usage_key, spec in common.USAGE_SPECS.items():
        usage_path = common.build_usage_path(task.run_dir, run_test_name, usage_key)
        if not usage_path.is_file():
            continue
        source_rows = (
            tm_stats_rows
            if spec["source"] == "tm-stats"
            else common.read_csv_rows(usage_path)
        )
        series = _safe_series(source_rows, spec["column"])
        if not series:
            continue
        usage_rows.extend(
            {
                "bm": task.bm,
                "usage_key": usage_key,
                "time": time_value,
                "value": value,
            }
            for time_value, value in series
        )
        row[spec["peak_field"]] = max(value for _, value in series)
        row[spec["avg_field"]] = common.compute_average(series)

    voq_rows: list[dict[str, Any]] = []
    voq_path = task.run_dir / f"tm-congested-voq-{run_test_name}.csv"
    if voq_path.is_file():
        series = common.normalize_congested_voq_series(common.read_csv_rows(voq_path))
        voq_rows = [
            {
                "bm": task.bm,
                "time": time_value,
                "congested_voq_count": value,
            }
            for time_value, value in series
        ]

    flow_csv, demand_matrix = _read_flow_data(task.run_dir, task.port_count)
    port_rate = task.link_gbps if task.link_gbps is not None else task.gbps
    return TaskResult(
        task.load_label,
        task.bm,
        flow_csv,
        row,
        usage_rows,
        voq_rows,
        demand_matrix,
        port_rate,
        hit_rate_rows,
    )


def _read_flow_sizes(flow_csv: str | None) -> list[int]:
    if flow_csv is None:
        return []
    path = Path(flow_csv)
    with path.open(newline="", encoding="ascii") as handle:
        reader = csv.DictReader(handle)
        if "flow_size_bytes" not in (reader.fieldnames or []):
            raise ValueError(f"missing flow_size_bytes column in {path}")
        values = [int(row["flow_size_bytes"]) for row in reader]
    if not values:
        raise ValueError(f"no generated flows in {path}")
    return values


def _percentile_99(values: list[int]) -> int:
    if not values:
        return 0
    ordered = sorted(values)
    return ordered[max(0, (99 * len(ordered) + 99) // 100 - 1)]


def _write_dict_csv(path: Path, fieldnames: Iterable[str], rows: Iterable[dict[str, Any]]) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    with path.open("w", newline="", encoding="ascii") as handle:
        writer = csv.DictWriter(
            handle,
            fieldnames=list(fieldnames),
            extrasaction="ignore",
        )
        writer.writeheader()
        writer.writerows(rows)


def _write_matrix_csv(path: Path, matrix: list[list[int]]) -> None:
    rows = (
        {
            "src_port": src,
            "dst_port": dst,
            "demand_bytes": _format_number(matrix[src][dst]),
        }
        for src in range(len(matrix))
        for dst in range(len(matrix))
    )
    _write_dict_csv(path, MATRIX_FIELDS, rows)


def _write_hotspot_csv(
    path: Path, matrix: list[list[int]], total_us: int, port_rate: float
) -> None:
    if not matrix:
        _write_dict_csv(path, HOTSPOT_FIELDS, ())
        return
    if total_us <= 0:
        raise ValueError("trace duration must be positive")
    if port_rate <= 0.0:
        raise ValueError("port egress rate must be positive")
    ingress = [sum(matrix[src][dst] for src in range(len(matrix))) for dst in range(len(matrix))]
    average_gbps = [value * 8.0 / (total_us * 1000.0) for value in ingress]
    load_percent = [value * 100.0 / port_rate for value in average_gbps]
    order = sorted(range(len(matrix)), key=lambda index: (-load_percent[index], index))
    rows = (
        {
            "rank": rank,
            "port_index": port,
            "ingress_bytes": _format_number(ingress[port]),
            "average_ingress_gbps": _format_number(average_gbps[port]),
            "port_egress_rate_gbps": _format_number(port_rate),
            "egress_load_percent": _format_number(load_percent[port]),
        }
        for rank, port in enumerate(order, start=1)
    )
    _write_dict_csv(path, HOTSPOT_FIELDS, rows)


def _write_hit_rate_csv(
    path: Path,
    load_label: str,
    results: list[TaskResult],
) -> None:
    rows = [
        {
            "bm": result.bm,
            "run_name": (
                result.summary_row.get("run_name", load_label)
                if result.summary_row is not None
                else load_label
            ),
            **row,
        }
        for result in sorted(results, key=lambda value: value.bm)
        for row in result.hit_rate_rows
    ]
    rows.sort(
        key=lambda row: (
            str(row["bm"]),
            int(row["port"]),
            int(row["priority"]),
            str(row["voq_id"]),
        )
    )
    _write_dict_csv(path, HIT_RATE_VOQ_FIELDS, rows)


def _write_load_outputs(
    output_dir: Path,
    load_label: str,
    results: list[TaskResult],
    total_us: int,
) -> None:
    load_dir = output_dir / load_label
    load_dir.mkdir(parents=True, exist_ok=True)
    ordered = sorted(results, key=lambda result: result.bm)
    summary_rows = [result.summary_row for result in ordered if result.summary_row is not None]
    _write_dict_csv(load_dir / "bm-summary.csv", SUMMARY_FIELDS, summary_rows)

    usage_rows = sorted(
        (row for result in ordered for row in result.usage_rows),
        key=lambda row: (str(row["bm"]), str(row["usage_key"]), float(row["time"])),
    )
    _write_dict_csv(load_dir / "buffer-usage-timeseries.csv", USAGE_FIELDS, usage_rows)

    voq_rows = sorted(
        (row for result in ordered for row in result.voq_rows),
        key=lambda row: (str(row["bm"]), float(row["time"])),
    )
    _write_dict_csv(load_dir / "congested-voq-timeseries.csv", VOQ_FIELDS, voq_rows)
    _write_hit_rate_csv(load_dir / "voq-hit-rate-summary.csv", load_label, ordered)

    representatives = [result for result in ordered if result.flow_csv is not None]
    representative = min(representatives, key=lambda result: str(
        result.flow_csv)) if representatives else None
    flow_sizes = _read_flow_sizes(representative.flow_csv if representative else None)
    ordered_sizes = sorted(flow_sizes)
    cdf_rows = (
        {
            "flow_size_bytes": value,
            "cdf_percent": 100.0 * index / len(ordered_sizes),
        }
        for index, value in enumerate(ordered_sizes, start=1)
    )
    _write_dict_csv(load_dir / "flow-size-cdf.csv", FLOW_CDF_FIELDS, cdf_rows)
    summary_flow_rows = ()
    if flow_sizes:
        summary_flow_rows = (
            {
                "rate_load": load_label,
                "flow_count": len(flow_sizes),
                "avg_flow_size_bytes": sum(flow_sizes) / len(flow_sizes),
                "p99_flow_size_bytes": _percentile_99(flow_sizes),
            },
        )
    _write_dict_csv(load_dir / "flow-size-summary.csv", FLOW_SUMMARY_FIELDS, summary_flow_rows)

    if representative is None:
        matrix: list[list[int]] = []
        port_rate = 0.0
    else:
        matrix = representative.demand_matrix
        port_rate = representative.port_rate_gbps
    _write_matrix_csv(load_dir / "traffic-demand-matrix.csv", matrix)
    _write_hotspot_csv(
        load_dir / "hotspot-share-distribution.csv",
        matrix,
        total_us,
        port_rate,
    )


def _load_sort_key(load_label: str) -> tuple[int, float, str]:
    """Return a deterministic numeric-first key for a load directory label."""

    match = re.search(r"(?P<load>[0-9]+(?:\.[0-9]+)?)%", load_label)
    if match is None:
        return (1, float("inf"), load_label)
    return (0, float(match.group("load")), load_label)


def _summary_row_sort_key(
    item: tuple[str, dict[str, Any]],
) -> tuple[int, float, str, str, str]:
    """Sort an across-load row by load, then BM and stable row metadata."""

    load_label, row = item
    raw_load = row.get("load_percent", "")
    try:
        load = float(raw_load)
    except (TypeError, ValueError):
        load = None
    if load is None:
        load_key = _load_sort_key(load_label)
        load_rank, load_value, load_name = load_key
    else:
        load_rank, load_value, load_name = 0, load, load_label
    return (
        load_rank,
        load_value,
        load_name,
        str(row.get("bm", "")),
        str(row.get("run_name", "")),
    )


def _write_across_load_summary(
    output_dir: Path,
    results_by_load: dict[str, list[TaskResult]],
) -> None:
    """Write all BM summary rows in stable load/BM order.

    The rows intentionally use ``SUMMARY_FIELDS`` unchanged from each
    per-load ``bm-summary.csv``.  ``load_percent`` and ``run_name`` retain the
    load identity for consumers that read this merged file directly.
    """

    rows_with_load = [
        (load_label, result.summary_row)
        for load_label in sorted(results_by_load, key=_load_sort_key)
        for result in sorted(results_by_load[load_label], key=lambda value: value.bm)
        if result.summary_row is not None
    ]
    rows_with_load.sort(key=_summary_row_sort_key)
    _write_dict_csv(
        output_dir / "across-load" / "bm-summary.csv",
        SUMMARY_FIELDS,
        (row for _, row in rows_with_load),
    )


def _task_label(task: RunTask) -> str:
    return f"load={shlex.quote(task.load_label)} bm={shlex.quote(task.bm)}"


def run_data_stage(
    results_root: Path,
    output_dir: Path,
    total_us: int = 1000,
    input_bin_us: int | None = None,
    link_gbps: float | None = None,
    bms: Iterable[str] | None = None,
    test_name: str | None = None,
    port_count: int | None = None,
    parallel: int = DEFAULT_PARALLEL,
    layout: str = LAYOUT_LEGACY,
) -> int:
    """Run the data stage and return a shell-style status code."""

    results_root = Path(results_root)
    output_dir = Path(output_dir)
    if total_us <= 0:
        raise ValueError("total/segment duration must be positive")
    if input_bin_us is not None and input_bin_us <= 0:
        raise ValueError("input-bin-us must be positive")
    if link_gbps is not None and link_gbps <= 0.0:
        raise ValueError("link-gbps must be positive")
    if port_count is not None and port_count <= 0:
        raise ValueError("port-count must be positive")
    if parallel <= 0:
        raise ValueError("parallel must be positive")
    if layout not in LAYOUTS:
        raise ValueError(f"layout must be one of: {', '.join(LAYOUTS)}")

    per_load_output_dir = output_dir / "by-load" if layout == LAYOUT_UNIFIED else output_dir

    tasks = discover_tasks(
        results_root,
        total_us,
        input_bin_us,
        link_gbps,
        bms,
        test_name,
        port_count,
    )
    if not tasks:
        print(
            f"[data-summary] status=failed reason=no-runs results_root={
                shlex.quote(str(results_root))}",
            flush=True,
        )
        return 1

    for task in tasks:
        print(f"[data-task] {_task_label(task)} status=start", flush=True)

    results_by_load: dict[str, list[TaskResult]] = {}
    failed_tasks: list[tuple[RunTask, str]] = []
    with ProcessPoolExecutor(max_workers=parallel) as executor:
        futures = {executor.submit(_worker, task): task for task in tasks}
        for future in as_completed(futures):
            task = futures[future]
            try:
                result = future.result()
            except Exception as exc:  # noqa: BLE001 - aggregate every worker failure
                message = str(exc).replace("\n", " ")
                failed_tasks.append((task, message))
                print(
                    f"[data-task] {_task_label(task)} status=failed error={shlex.quote(message)}",
                    flush=True,
                )
                continue
            results_by_load.setdefault(result.load_label, []).append(result)
            print(f"[data-task] {_task_label(task)} status=done", flush=True)

    failed_loads = {task.load_label for task, _ in failed_tasks}
    merge_failures = 0
    for load_label in sorted(results_by_load, key=_load_sort_key):
        if load_label in failed_loads:
            continue
        try:
            _write_load_outputs(
                per_load_output_dir,
                load_label,
                results_by_load[load_label],
                total_us,
            )
        except Exception as exc:  # noqa: BLE001 - report merge failures uniformly
            merge_failures += 1
            message = str(exc).replace("\n", " ")
            representative_task = sorted(
                (task for task in tasks if task.load_label == load_label),
                key=lambda task: task.bm,
            )[0]
            print(
                f"[data-task] {_task_label(representative_task)} status=failed "
                f"phase=merge error={shlex.quote(message)}",
                flush=True,
            )

    failure_count = len(failed_tasks) + merge_failures
    if failure_count:
        print(
            f"[data-summary] status=failed tasks={failure_count} loads={
                len(failed_loads) + merge_failures}",
            flush=True,
        )
        return 1

    if layout == LAYOUT_UNIFIED:
        _write_across_load_summary(output_dir, results_by_load)

    written_loads = len(results_by_load)
    print(
        f"[data-summary] status=done tasks={len(tasks)} loads={written_loads} "
        f"output={shlex.quote(str(output_dir))}",
        flush=True,
    )
    return 0


def build_parser() -> argparse.ArgumentParser:
    parser = argparse.ArgumentParser(
        description="Process PCAP trace summary data into per-load CSV files."
    )
    parser.add_argument(
        "--results-root",
        type=Path,
        default=common.DEFAULT_RESULTS_ROOT,
    )
    parser.add_argument("--output-dir", type=Path, default=common.DEFAULT_OUTPUT_DIR / "data")
    duration = parser.add_mutually_exclusive_group()
    duration.add_argument("--total-us", "--segment-us", dest="total_us", type=int, default=None)
    duration.add_argument("--segment-ms", type=float, default=None)
    parser.add_argument("--input-bin-us", type=int, default=10)
    parser.add_argument("--link-gbps", type=float, default=None)
    parser.add_argument("--bm", nargs="+", default=None,
                        help="BM names, separated by spaces or commas")
    parser.add_argument("--test-name", default=None)
    parser.add_argument("--port-count", type=int, default=None)
    parser.add_argument("--parallel", type=int, default=DEFAULT_PARALLEL)
    parser.add_argument(
        "--layout",
        choices=LAYOUTS,
        default=LAYOUT_LEGACY,
        help=(
            "Output layout: legacy writes <output-dir>/<load>; unified writes "
            "by-load/<load> and across-load/bm-summary.csv"
        ),
    )
    parser.add_argument(
        "--unified-layout",
        dest="layout",
        action="store_const",
        const=LAYOUT_UNIFIED,
        help="Shortcut for --layout unified",
    )
    parser.add_argument(
        "--log-level",
        choices=("DEBUG", "INFO", "WARNING", "ERROR", "CRITICAL"),
        default="INFO",
    )
    return parser


def parse_args(argv: list[str] | None = None) -> argparse.Namespace:
    return build_parser().parse_args(argv)


def main(argv: list[str] | None = None) -> int:
    args = parse_args(argv)
    logging.basicConfig(
        level=getattr(logging, args.log_level),
        format="%(asctime)s %(levelname)s %(message)s",
        datefmt="%H:%M:%S",
    )
    try:
        total_us = _duration_us(args)
        return run_data_stage(
            results_root=args.results_root,
            output_dir=args.output_dir,
            total_us=total_us,
            input_bin_us=args.input_bin_us,
            link_gbps=args.link_gbps,
            bms=args.bm,
            test_name=args.test_name,
            port_count=args.port_count,
            parallel=args.parallel,
            layout=args.layout,
        )
    except Exception as exc:  # noqa: BLE001 - CLI must return a nonzero aggregate status
        message = str(exc).replace("\n", " ")
        print(f"[data-summary] status=failed error={shlex.quote(message)}", flush=True)
        return 2


if __name__ == "__main__":
    raise SystemExit(main())
