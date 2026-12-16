#!/usr/bin/env python3
"""Collect MAWI trace and SNDlib traffic-matrix summaries without plots.

A worker reads one BM/load, streaming long time series into private fragments.
The coordinator merges them in a stable order and publishes by-load tables and
across-load/bm-summary.csv after all workers and load merges have succeeded.
With --paper-summary, workers skip the time series and only bm-summary.csv is written.
"""

from __future__ import annotations

import argparse
import csv
import logging
import math
import re
import shlex
import shutil
import sys
import tempfile
import xml.etree.ElementTree as ET
from concurrent.futures import ProcessPoolExecutor, as_completed
from contextlib import ExitStack
from pathlib import Path
from typing import Any, Callable, Iterable, NamedTuple


SCRIPT_DIR = Path(__file__).resolve().parent
if str(SCRIPT_DIR) not in sys.path:
    sys.path.insert(0, str(SCRIPT_DIR))

from voq_hit_rate_summary import (  # noqa: E402
    SUMMARY_FIELDS as HIT_RATE_SUMMARY_FIELDS,
    VOQ_FIELDS as HIT_RATE_VOQ_FIELDS,
    read_voq_hit_rates,
    summarize_hit_rates,
    summarize_port_hit_rates,
)


LOGGER = logging.getLogger("backbone_summary_data")
DEFAULT_PARALLEL = 2
FLOW_CSV_NAME = "generated-traffic-flows.csv"

SUMMARY_FIELDS = (
    "bm",
    "run_name",
    "load",
    "load_label",
    "load_percent",
    "gbps",
    "link_gbps",
    "segment_ms",
    "epoch_label",
    "sampled_epoch_count",
    "sampled_epochs",
    "input_matrix_source",
    "status",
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
    *HIT_RATE_SUMMARY_FIELDS,
)
PAPER_SUMMARY_FIELDS = (*SUMMARY_FIELDS, "worst_port_hit_rate")
EPOCH_FIELDS = SUMMARY_FIELDS
USAGE_FIELDS = ("bm", "usage_key", "time", "value")
VOQ_FIELDS = ("bm", "time", "congested_voq_count")
VOQ_HIT_RATE_FIELDS = ("bm", "run_name", "epoch_label", *HIT_RATE_VOQ_FIELDS)
FLOW_CDF_FIELDS = ("flow_size_bytes", "cdf_percent")
FLOW_SUMMARY_FIELDS = (
    "rate_load",
    "flow_count",
    "avg_flow_size_bytes",
    "p99_flow_size_bytes",
)
MATRIX_FIELDS = (
    "epoch",
    "variant",
    "src_port",
    "dst_port",
    "demand_gbps",
    "demand_bytes",
    "port_rate_gbps",
    "epoch_duration_us",
    "matrix_file",
)
HOTSPOT_FIELDS = (
    "variant",
    "rank",
    "port_index",
    "ingress_bytes",
    "average_ingress_gbps",
    "port_egress_rate_gbps",
    "egress_load_percent",
    "ingress_share_percent",
)

# The canonical BM list is intentionally only a discovery aid.  Unknown BM
# names are still accepted when explicitly requested; the simulation runner
# owns general BM validation.  Removed Themis aliases are rejected explicitly.
THEMIS_VARIANT_RE = re.compile(
    r"^themis-sbm-o[0-9]+(?:p[0-9]+)?-i[0-9]+(?:p[0-9]+)?$",
    re.IGNORECASE,
)
REMOVED_THEMIS_NAME_RE = re.compile(
    r"^(?:themis-portwise|pw-o[0-9]+(?:p[0-9]+)?-i[0-9]+(?:p[0-9]+)?)$",
    re.IGNORECASE,
)

LOAD_RE = re.compile(
    r"^(?P<rate>[0-9]+(?:\.[0-9]+)?)G-(?P<load>[0-9]+(?:\.[0-9]+)?)%(?:-.+)?$",
    re.IGNORECASE,
)
LOAD_PERCENT_RE = re.compile(r"^(?P<load>[0-9]+(?:\.[0-9]+)?)%$")
LOAD_PREFIX_RE = re.compile(r"^load-(?P<load>[0-9]+(?:\.[0-9]+)?)$", re.IGNORECASE)
AVERAGE_FIELDS = (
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
)
PEAK_FIELDS = (
    "peak_sram_buffered_bytes",
    "peak_dram_buffered_bytes",
    "peak_total_buffered_bytes",
    "peak_wcache_bytes",
)


class ManifestEntry(NamedTuple):
    """One row from selected-epochs-by-load.tsv."""

    load: float
    load_label: str
    epoch: str
    matrix_file: Path


class RunTask(NamedTuple):
    """One independent BM/load unit sent to a process worker."""

    load_label: str
    load: float
    bm: str
    load_dir: Path
    run_dirs: tuple[Path, ...]
    test_name: str | None
    sampled_epochs: tuple[str, ...]
    fragment_dir: Path
    segment_us: int | None
    link_gbps: float | None


class RunResult(NamedTuple):
    row: dict[str, Any]
    hit_rate_rows: tuple[dict[str, Any], ...]
    flow_csvs: tuple[Path, ...]
    matrix_paths: tuple[Path, ...]


class TaskResult(NamedTuple):
    load_label: str
    bm: str
    summary_row: dict[str, Any]
    epoch_rows: list[dict[str, Any]]
    hit_rate_rows: tuple[dict[str, Any], ...]
    flow_csvs: tuple[Path, ...]
    matrix_paths: tuple[Path, ...]
    usage_fragments: tuple[Path, ...]
    voq_fragment: Path | None


class MatrixRecord(NamedTuple):
    """One converted matrix epoch used to build long-form CSV output."""

    epoch: str
    matrix: tuple[tuple[float, ...], ...]
    port_rate_gbps: float
    epoch_duration_us: int
    path: Path


USAGE_KEYS = ("dram", "sram", "total", "wcache")
MATRIX_NAMES = {"input-matrix.txt", "sampled-matrix.txt", "matrix.txt"}


def _csv_number(value: float) -> str:
    """Keep integral counters compact while retaining fractional samples."""

    return str(int(value)) if float(value).is_integer() else f"{value:.12g}"


def _flatten_bm_values(values: Iterable[Any] | None) -> list[str]:
    if values is None:
        return []
    flattened: list[str] = []
    for value in values:
        if isinstance(value, (list, tuple, set)):
            flattened.extend(_flatten_bm_values(value))
        else:
            flattened.extend(str(value).replace(",", " ").split())
    normalized = [value.strip().lower() for value in flattened if value.strip()]
    removed = [value for value in normalized if REMOVED_THEMIS_NAME_RE.fullmatch(value)]
    if removed:
        raise ValueError(
            "legacy Themis BM names are not supported; use canonical "
            "themis-sbm-o<swap-out>-i<swap-in> names: " + ", ".join(removed)
        )
    return normalized


def _normalise_bms(values: Iterable[Any] | None, results_root: Path) -> list[str]:
    requested = _flatten_bm_values(values)
    if requested:
        return list(dict.fromkeys(requested))
    if not results_root.is_dir():
        return []
    return sorted(
        path.name for path in results_root.iterdir()
        if path.is_dir() and not REMOVED_THEMIS_NAME_RE.fullmatch(path.name)
        and (THEMIS_VARIANT_RE.fullmatch(path.name) or any(
            child.is_dir() and _parse_load_dir_name(child.name) for child in path.iterdir()
        ))
    )


def _parse_load_dir_name(name: str) -> tuple[str, float] | None:
    for pattern in (LOAD_RE, LOAD_PERCENT_RE, LOAD_PREFIX_RE):
        match = pattern.fullmatch(name)
        if match:
            return name, float(match["load"])
    return None


def parse_load_dir_name(name: str) -> tuple[str, float]:
    """Return the original directory label and numeric load for AE consumers."""

    parsed = _parse_load_dir_name(name)
    if parsed is None:
        raise ValueError(f"unsupported load directory name: {name}")
    return parsed


def _load_matches(entry: ManifestEntry, load: float, load_label: str) -> bool:
    if abs(entry.load - load) <= 1e-9:
        return True
    # Some old manifests use decimal ratios (0.3) while the run directory
    # uses a percentage (30%).  Match those forms without making a broad
    # string-prefix guess.
    if load > 1.0 and abs(entry.load * 100.0 - load) <= 1e-9:
        return True
    if entry.load > 1.0 and abs(entry.load / 100.0 - load) <= 1e-9:
        return True
    return entry.load_label in {load_label, load_label.removesuffix("%")}


def _read_manifest(results_root: Path) -> list[ManifestEntry]:
    """Read the nearest selected-epochs-by-load.tsv, if one exists."""

    candidates: list[Path] = []
    for base in (results_root, *results_root.parents):
        candidate = base / "selected-epochs-by-load.tsv"
        if candidate.is_file():
            candidates.append(candidate)
    if not candidates and results_root.is_dir():
        candidates = sorted(results_root.rglob("selected-epochs-by-load.tsv"))
    if not candidates:
        return []

    manifest = candidates[0]
    entries: list[ManifestEntry] = []
    with manifest.open(newline="", encoding="utf-8") as handle:
        reader = csv.DictReader(handle, delimiter="\t")
        fields = set(reader.fieldnames or ())
        if not {"load", "epoch", "matrix_file"}.issubset(fields):
            LOGGER.warning("Ignoring malformed manifest %s", manifest)
            return []
        for row in reader:
            try:
                load_label = str(row["load"]).strip()
                load = float(load_label)
                epoch = str(row["epoch"]).strip()
                matrix_text = str(row["matrix_file"]).strip()
            except (TypeError, ValueError):
                LOGGER.warning("Ignoring malformed manifest row in %s: %r", manifest, row)
                continue
            if not epoch or not matrix_text:
                continue
            path = Path(matrix_text)
            if not path.is_absolute():
                path = manifest.parent / path
            if not path.is_file():
                # A relative path written by an older runner may be relative
                # to the invocation directory rather than the results root.
                cwd_path = Path.cwd() / matrix_text
                root_path = results_root / matrix_text
                path = next((candidate for candidate in (cwd_path, root_path) if candidate.is_file()), path)
            entries.append(ManifestEntry(load, load_label, epoch, path.resolve()))
    return sorted(entries, key=lambda item: (item.load, item.load_label, item.epoch, str(item.matrix_file)))


def _has_run_source(path: Path) -> bool:
    if not path.is_dir():
        return False
    prefixes = (
        "tm-stats-", "tm-congested-voq-", "flow-monitor-", "voq-stats-",
        "wcache-usage-", "wbuffer-usage-",
    )
    return any(
        candidate.is_file() and (
            candidate.name == FLOW_CSV_NAME
            or candidate.name.startswith(prefixes)
            or candidate.name in MATRIX_NAMES
        )
        for candidate in path.rglob("*")
    )


def _read_case_status(path: Path) -> str:
    status = path / "case.status"
    if not status.is_file():
        return ""
    return status.read_text(encoding="utf-8").strip().upper()


def discover_run_dirs(load_dir: Path) -> list[Path]:
    """Return direct or completed epoch run directories in stable order."""

    status = _read_case_status(load_dir)
    # A direct run commonly contains flow-monitor/, wbuffer/, and generated/
    # subdirectories.  Their files must never be mistaken for epoch runs.
    if status:
        return [load_dir] if status == "OK" else []

    # Never interpret files inside failed epoch runs as a direct run.
    epochs = sorted(path for path in load_dir.iterdir() if (path / "case.status").is_file())
    if epochs:
        return [path for path in epochs if _read_case_status(path) == "OK"]
    return [load_dir] if _has_run_source(load_dir) else []


def discover_tasks(
    results_root: Path,
    fragment_dir: Path,
    bms: Iterable[Any] | None = None,
    test_name: str | None = None,
    segment_us: int | None = None,
    link_gbps: float | None = None,
) -> list[RunTask]:
    """Discover all completed data/runs/<bm>/<load> runs and their epochs."""

    tasks = []
    for bm in _normalise_bms(bms, results_root):
        bm_dir = results_root / bm
        if not bm_dir.is_dir():
            continue
        for load_dir in bm_dir.iterdir():
            parsed = _parse_load_dir_name(load_dir.name)
            if not parsed or not load_dir.is_dir():
                continue
            run_dirs = tuple(discover_run_dirs(load_dir))
            if run_dirs:
                tasks.append(RunTask(
                    load_dir.name, parsed[1], bm.lower(), load_dir, run_dirs, test_name,
                    tuple(_read_sampled_epochs(load_dir)), fragment_dir, segment_us, link_gbps,
                ))
    return sorted(tasks, key=lambda task: (task.load, task.load_label, task.bm))


def _read_sampled_epochs(path: Path) -> list[str]:
    for filename in ("selected-epochs.txt", "input-epochs.txt"):
        candidate = path / filename
        if candidate.is_file():
            return [line.strip() for line in candidate.read_text(encoding="utf-8").splitlines() if line.strip()]
    return []


def _infer_test_name(run_dir: Path, explicit: str | None) -> str:
    prefixes = (
        ("flow-monitor-", ".xml"),
        ("tm-stats-", ".csv"),
        ("voq-stats-", ".csv"),
        ("wcache-usage-", ".csv"),
        ("wbuffer-usage-", ".csv"),
    )
    if explicit is not None:
        # The runner's executable target is a stable base name, while ns-3
        # output files use the full SimName with strategy/kind/load/BM suffixes.
        # Prefer an exact legacy name, then resolve the unique full SimName.
        for prefix, suffix in prefixes:
            if list(run_dir.rglob(f"{prefix}{explicit}{suffix}")):
                return explicit
        for prefix, suffix in prefixes:
            paths = sorted(
                path
                for path in run_dir.rglob(f"{prefix}{explicit}*{suffix}")
                if path.is_file()
            )
            if paths:
                return paths[0].name.removeprefix(prefix).removesuffix(suffix)
        return explicit
    for prefix, suffix in prefixes:
        paths = sorted(path for path in run_dir.rglob(f"{prefix}*{suffix}") if path.is_file())
        if paths:
            return paths[0].name.removeprefix(prefix).removesuffix(suffix)
    return ""


def _find_flow_monitor(run_dir: Path, test_name: str) -> Path | None:
    names = [f"flow-monitor-{test_name}.xml"] if test_name else []
    if test_name:
        names.append(f"{test_name}.xml")
    paths = sorted(
        path
        for path in run_dir.rglob("*.xml")
        if path.is_file() and (
            not test_name and path.name.startswith("flow-monitor-")
            or path.name in names
        )
    )
    return paths[0] if paths else None


def _find_tm_stats(run_dir: Path, test_name: str) -> Path | None:
    expected = f"tm-stats-{test_name}.csv" if test_name else ""
    paths = sorted(
        path
        for path in run_dir.rglob("*.csv")
        if path.is_file() and (path.name == expected if expected else path.name.startswith("tm-stats-"))
    )
    return paths[0] if paths else None


def _find_usage(run_dir: Path, test_name: str) -> Path | None:
    expected = set()
    if test_name:
        expected = {f"wcache-usage-{test_name}.csv", f"wbuffer-usage-{test_name}.csv"}
    paths = sorted(
        path
        for path in run_dir.rglob("*.csv")
        if path.is_file()
        and (
            path.name in expected
            if expected
            else path.name.startswith(("wcache-usage-", "wbuffer-usage-"))
        )
        and path.name not in {"tm-stats-" + test_name + ".csv"}
    )
    # wcache-usage files are emitted below wbuffer/ by the star helper, while
    # some older runs put the same file directly in the run directory or in
    # wcache/.  rglob above intentionally covers all three variants.
    return paths[0] if paths else None


def _read_csv(path: Path) -> list[dict[str, str]]:
    with path.open(newline="", encoding="ascii") as handle:
        return list(csv.DictReader(handle))


def _summarize_flow_monitor(path: Path) -> dict[str, float]:
    root = ET.parse(path).getroot()
    stats = root.find("FlowStats")
    if stats is None:
        raise ValueError(f"FlowStats section missing in {path}")
    totals = {
        "tx_packets": 0,
        "rx_packets": 0,
        "tx_bytes": 0,
        "rx_bytes": 0,
        "xml_lost_packets": 0,
    }
    for flow in stats:
        lost = int(flow.attrib.get("lostPackets", 0))
        if lost:
            flow_id = flow.attrib.get("flowId", "unknown")
            raise ValueError(f"FlowMonitor lostPackets must be zero: {path} (flowId={flow_id})")
        totals["tx_packets"] += int(flow.attrib.get("txPackets", 0))
        totals["rx_packets"] += int(flow.attrib.get("rxPackets", 0))
        totals["tx_bytes"] += int(flow.attrib.get("txBytes", 0))
        totals["rx_bytes"] += int(flow.attrib.get("rxBytes", 0))
    totals["total_dropped_pkts"] = totals["tx_packets"] - totals["rx_packets"]
    totals["total_dropped_bytes"] = totals["tx_bytes"] - totals["rx_bytes"]
    if totals["total_dropped_pkts"] < 0 or totals["total_dropped_bytes"] < 0:
        raise ValueError(f"flow-monitor totals are inconsistent: {path}")
    totals["delivery_ratio"] = (
        totals["rx_packets"] / totals["tx_packets"] if totals["tx_packets"] else 0.0
    )
    totals["drop_rate"] = (
        totals["total_dropped_pkts"] / totals["tx_packets"] if totals["tx_packets"] else 0.0
    )
    return totals


def _base_row(task: RunTask, run_dir: Path) -> dict[str, Any]:
    rate_match = LOAD_RE.fullmatch(task.load_label)
    rate = float(rate_match["rate"]) if rate_match else task.link_gbps
    sampled = task.sampled_epochs if run_dir == task.load_dir else _read_sampled_epochs(run_dir)
    source_path = run_dir / "input-matrix-source.txt"
    source = source_path.read_text(encoding="utf-8").strip() if source_path.is_file() else ""
    return {
        "bm": task.bm,
        "run_name": run_dir.name,
        "load": task.load,
        "load_label": task.load_label,
        "load_percent": task.load,
        "gbps": rate * task.load / 100.0 if rate is not None else "",
        "link_gbps": rate if rate is not None else "",
        "segment_ms": task.segment_us / 1000.0 if task.segment_us is not None else "",
        "epoch_label": Path(source).stem if source else (
            run_dir.name if run_dir != task.load_dir else ""
        ),
        "sampled_epoch_count": len(sampled),
        "sampled_epochs": " ".join(sampled),
        "input_matrix_source": Path(source).name if source else "",
        "status": "OK",
        **dict.fromkeys(AVERAGE_FIELDS + PEAK_FIELDS, 0),
    }


def _read_buffer_stats(
    row: dict[str, Any],
    tm_path: Path | None,
    wcache_path: Path | None,
    emit: Callable[[str, str, float], None] | None,
) -> None:
    """Compute means and peaks in one pass, emitting the same samples for plots."""

    sums = dict.fromkeys(USAGE_KEYS, 0.0)
    counts = dict.fromkeys(USAGE_KEYS, 0)
    peaks = dict.fromkeys(USAGE_KEYS, 0.0)

    def sample(key: str, time: str, value: float) -> None:
        sums[key] += value
        counts[key] += 1
        peaks[key] = max(peaks[key], value)
        if emit is not None:
            emit(key, time, value)

    if tm_path:
        counters = ("total_dropped_pkts", "total_dropped_bytes", "sram_dropped_pkts",
                    "dram_dropped_pkts")
        with tm_path.open(newline="", encoding="ascii") as handle:
            for source in csv.DictReader(handle):
                for counter in counters:
                    if source.get(counter):
                        row[counter] = source[counter]
                time = source.get("time")
                if not time:
                    continue
                sram = source.get("sram_buffered_bytes")
                dram = source.get("dram_buffered_bytes")
                total = source.get("total_buffered_bytes")
                if sram:
                    sample("sram", time, float(sram))
                if dram:
                    sample("dram", time, float(dram))
                if total or sram or dram:
                    value = float(total) if total else float(sram or 0) + float(dram or 0)
                    sample("total", time, value)
        for counter in counters:
            row[counter] = int(float(row[counter]))

    if wcache_path:
        columns = ("allocated_wbuffer_bytes", "wcache_bytes", "buffered_bytes")
        with wcache_path.open(newline="", encoding="ascii") as handle:
            for source in csv.DictReader(handle):
                value = next((source[key] for key in columns if source.get(key)), None)
                if value and source.get("time"):
                    sample("wcache", source["time"], float(value))

    for key in USAGE_KEYS:
        if not counts[key]:
            continue
        avg_key = "avg_wcache_usage_bytes" if key == "wcache" else f"avg_{key}_buffered_bytes"
        peak_key = "peak_wcache_bytes" if key == "wcache" else f"peak_{key}_buffered_bytes"
        row[avg_key] = sums[key] / counts[key]
        row[peak_key] = peaks[key]


def _read_congested_voq(path: Path, emit: Callable[[str, str, float], None]) -> None:
    """Coalesce consecutive events at a timestamp, retaining the final queue count."""

    time = 0.0
    count = 0.0
    with path.open(newline="", encoding="ascii") as handle:
        for row in csv.DictReader(handle):
            if not row.get("time") or not row.get("congested_voq_count"):
                continue
            next_time = float(row["time"])
            if next_time != time:
                emit("voq", str(time), count)
            time = next_time
            count = float(row["congested_voq_count"])
    emit("voq", str(time), count)


def _summarize_run(
    task: RunTask, run_dir: Path, emit: Callable[[str, str, float], None] | None,
) -> RunResult:
    test_name = _infer_test_name(run_dir, task.test_name)
    row = _base_row(task, run_dir)
    _read_buffer_stats(row, _find_tm_stats(run_dir, test_name), _find_usage(run_dir, test_name), emit)
    flow_path = _find_flow_monitor(run_dir, test_name)
    if flow_path:
        # FlowMonitor provides end-to-end loss. The per-buffer counters come from tm-stats.
        row.update(_summarize_flow_monitor(flow_path))
    if emit is not None:
        voq_paths = sorted(run_dir.rglob(f"tm-congested-voq-{test_name or '*'}.csv"))
        if voq_paths:
            _read_congested_voq(voq_paths[0], emit)

    hits = read_voq_hit_rates(run_dir, test_name, task.bm)
    row.update(summarize_hit_rates(hits, task.bm))
    hit_rows = tuple(
        {"bm": task.bm, "run_name": test_name or run_dir.name,
         "epoch_label": row["epoch_label"], **hit}
        for hit in hits
    )
    if emit is None:
        return RunResult(row, hit_rows, (), ())
    return RunResult(
        row, hit_rows,
        tuple(sorted(run_dir.rglob(FLOW_CSV_NAME))),
        tuple(sorted(path for path in run_dir.rglob("*") if path.name in MATRIX_NAMES)),
    )


def _aggregate_rows(task: RunTask, rows: list[dict[str, Any]]) -> dict[str, Any]:
    result = _base_row(task, task.load_dir)
    result["epoch_label"] = ""
    for field in AVERAGE_FIELDS:
        result[field] = sum(float(row.get(field, 0.0)) for row in rows) / len(rows)
    for field in PEAK_FIELDS:
        result[field] = max(float(row.get(field, 0.0)) for row in rows)
    sampled = set(task.sampled_epochs)
    for row in rows:
        sampled.update(str(row.get("sampled_epochs", "")).split())
    result["sampled_epoch_count"] = len(sampled) if sampled else len(rows)
    result["sampled_epochs"] = " ".join(sorted(sampled))
    return result


def _aggregate_hit_rates(task: RunTask, run_results: list[RunResult]) -> dict[str, Any]:
    """Aggregate epoch counters without averaging their percentages."""

    all_rows = [row for result in run_results for row in result.hit_rate_rows]
    summary = summarize_hit_rates(all_rows, task.bm)
    summary["observed_voq_count"] = len(
        {
            (row.get("port", ""), row.get("priority", ""))
            for row in all_rows
        }
    )
    run_statuses = [
        str(result.row.get("hit_rate_status", "missing"))
        for result in run_results
    ]
    if all_rows and any(status in {"missing", "missing_columns"} for status in run_statuses):
        # Keep any available counters for diagnostics, but do not present a
        # partial epoch set as a complete 100% (or otherwise valid) result.
        summary["sram_hit_rate"] = math.nan
        summary["hit_rate_status"] = "missing_columns"
    return summary


def _worker(task: RunTask, paper_summary: bool = False) -> TaskResult:
    """Stream a single run directly, averaging aligned samples for multi-epoch runs."""

    paths = {}
    if not paper_summary:
        directory = Path(tempfile.mkdtemp(dir=task.fragment_dir))
        paths = {key: directory / f"{key}.csv" for key in (*USAGE_KEYS, "voq")}
    with ExitStack() as stack:
        writers = {
            key: csv.writer(stack.enter_context(path.open("w", newline="", encoding="ascii")))
            for key, path in paths.items()
        }

        def write(key: str, time: str, value: float) -> None:
            if key == "voq":
                writers[key].writerow((task.bm, time, _csv_number(value)))
            else:
                writers[key].writerow((task.bm, key, time, _csv_number(value)))

        if paper_summary:
            runs = [_summarize_run(task, run_dir, None) for run_dir in task.run_dirs]
        elif len(task.run_dirs) == 1:
            runs = [_summarize_run(task, task.run_dirs[0], write)]
        else:
            samples: dict[tuple[str, float], tuple[float, int]] = {}

            def accumulate(key: str, time: str, value: float) -> None:
                index = (key, float(time))
                total, count = samples.get(index, (0.0, 0))
                samples[index] = (total + value, count + 1)

            runs = [_summarize_run(task, run_dir, accumulate) for run_dir in task.run_dirs]
            for (key, time), (total, count) in sorted(samples.items()):
                write(key, str(time), total / count)

    epoch_rows = [run.row for run in runs]
    summary = _aggregate_rows(task, epoch_rows)
    summary.update(_aggregate_hit_rates(task, runs))
    return TaskResult(
        task.load_label, task.bm, summary, epoch_rows,
        tuple(row for run in runs for row in run.hit_rate_rows),
        tuple(path for run in runs for path in run.flow_csvs),
        tuple(path for run in runs for path in run.matrix_paths),
        tuple(paths[key] for key in USAGE_KEYS if key in paths), paths.get("voq"),
    )


def _read_converted_matrices(path: Path, epoch_override: str | None = None) -> list[MatrixRecord]:
    lines = [line.strip() for line in path.read_text(encoding="ascii").splitlines() if line.strip()]
    try:
        num_ports = int(next(line.split()[1] for line in lines if line.startswith("num_ports ")))
        rate = float(next(line.split()[1] for line in lines if line.startswith("port_rate_gbps ")))
        duration = int(float(next(line.split()[1] for line in lines if line.startswith("epoch_duration_us "))))
    except (StopIteration, ValueError) as error:
        raise ValueError(f"invalid converted matrix metadata in {path}") from error
    markers = [(index, line) for index, line in enumerate(lines) if line.startswith("epoch ")]
    if not markers:
        raise ValueError(f"converted matrix has no epoch section: {path}")
    records: list[MatrixRecord] = []
    for marker_index, (start, marker) in enumerate(markers):
        epoch_text = marker.split(maxsplit=1)[1]
        end = markers[marker_index + 1][0] if marker_index + 1 < len(markers) else len(lines)
        rows = tuple(tuple(float(value) for value in lines[start + 1 + row].split()) for row in range(num_ports))
        if len(rows) != num_ports or any(len(row) != num_ports for row in rows):
            raise ValueError(f"unexpected matrix dimensions in {path}")
        label = epoch_override if epoch_override is not None and len(markers) == 1 else f"epoch-{epoch_text}"
        records.append(MatrixRecord(label, rows, rate, duration, path))
    return records


def _read_selected_xml_files(results_root: Path) -> tuple[list[Path], int]:
    """Read selected XML paths and aggregate count from the run manifest.

    Raw-vs-converted rows are emitted only when the manifest identifies an
    unambiguous one-to-one XML epoch.  Group/reduced port maps and multi-epoch
    aggregation need topology-specific projection; silently claiming those
    raw rows are logical-port rows would be worse than leaving them absent.
    """

    candidates = [
        base / "selected-epochs-summary.txt"
        for base in (results_root, *results_root.parents)
        if (base / "selected-epochs-summary.txt").is_file()
    ]
    if not candidates and results_root.is_dir():
        candidates = sorted(results_root.rglob("selected-epochs-summary.txt"))
    if not candidates:
        return [], 1
    summary = candidates[0]
    values: dict[str, str] = {}
    for line in summary.read_text(encoding="utf-8").splitlines():
        if "=" in line:
            key, value = line.split("=", 1)
            values[key.strip()] = value.strip()
    try:
        aggregate_count = int(values.get("aggregate_epoch_count", "1"))
    except ValueError:
        aggregate_count = 1
    xml_paths: list[Path] = []
    for text in values.get("selected_xml_files", "").split():
        path = Path(text)
        if not path.is_absolute():
            path = summary.parent / path
        if path.is_file():
            xml_paths.append(path.resolve())
    return xml_paths, aggregate_count


def _node_id_sort_key(node_id: str) -> list[tuple[int, int | str]]:
    return [
        (0, int(part)) if part.isdigit() else (1, part)
        for part in re.split(r"(\d+)", node_id)
    ]


def _read_raw_matrix(path: Path) -> tuple[tuple[str, ...], tuple[tuple[float, ...], ...]]:
    """Read an SNDlib XML matrix in the same node order as heatmap plotting."""

    root = ET.parse(path).getroot()
    nodes = root.findall(".//{http://sndlib.zib.de/network}node")
    if not nodes:
        nodes = [node for node in root.iter() if node.tag.rsplit("}", 1)[-1] == "node"]
    node_ids = tuple(sorted((str(node.attrib["id"]) for node in nodes), key=_node_id_sort_key))
    if not node_ids:
        raise ValueError(f"no nodes in {path}")
    node_index = {node_id: index for index, node_id in enumerate(node_ids)}
    matrix = [[0.0] * len(node_ids) for _ in node_ids]
    demands = root.findall(".//{http://sndlib.zib.de/network}demand")
    if not demands:
        demands = [demand for demand in root.iter() if demand.tag.rsplit("}", 1)[-1] == "demand"]
    for demand in demands:
        fields = {
            child.tag.rsplit("}", 1)[-1]: (child.text or "").strip()
            for child in demand
        }
        source = fields.get("source", "")
        target = fields.get("target", "")
        value = fields.get("demandValue", "")
        if not source or not target or value == "":
            continue
        if source in node_index and target in node_index:
            matrix[node_index[source]][node_index[target]] += float(value)
    return node_ids, tuple(tuple(row) for row in matrix)


def _project_raw_matrix_to_logical_ports(
    xml_path: Path,
    matrix_path: Path,
) -> tuple[tuple[float, ...], ...]:
    """Apply the same optional logical-port maps used by heatmap plotting."""

    map_dir = matrix_path.parent
    map_paths = (
        map_dir / "group-port-map.csv",
        map_dir / "expanded-port-map.csv",
        map_dir / "reduced-port-map.csv",
        map_dir / "aggregated-port-map.csv",
    )
    if not any(path.is_file() for path in map_paths):
        _, raw = _read_raw_matrix(xml_path)
        return raw

    try:
        import plot_traffic_matrix_heatmaps as heatmaps
    except ModuleNotFoundError:
        # Running this file from an arbitrary working directory is supported
        # by the CLI, so resolve the sibling tool explicitly when needed.
        import importlib.util

        sibling = Path(__file__).resolve().with_name("plot_traffic_matrix_heatmaps.py")
        spec = importlib.util.spec_from_file_location("plot_traffic_matrix_heatmaps", sibling)
        if spec is None or spec.loader is None:
            raise ValueError(f"unable to load heatmap matrix helpers for {matrix_path}")
        heatmaps = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(heatmaps)
    node_ids, raw = heatmaps.read_raw_matrix(xml_path)
    group_map = map_dir / "group-port-map.csv"
    expanded_map = map_dir / "expanded-port-map.csv"
    reduced_map = map_dir / "reduced-port-map.csv"
    aggregated_map = map_dir / "aggregated-port-map.csv"
    if group_map.is_file():
        port_map = heatmaps.read_group_port_map(group_map)
        prefixes = heatmaps.group_prefixes_from_port_map(port_map)
        projected = heatmaps.project_raw_matrix_to_group_ports(node_ids, raw, port_map, prefixes)
    elif expanded_map.is_file():
        projected = heatmaps.expand_raw_matrix(node_ids, raw, heatmaps.read_expanded_port_map(expanded_map))
    elif reduced_map.is_file():
        projected = heatmaps.reduce_raw_matrix(node_ids, raw, heatmaps.read_reduced_port_map(reduced_map))
    elif aggregated_map.is_file():
        projected = heatmaps.aggregate_raw_matrix(node_ids, raw, heatmaps.read_aggregated_port_map(aggregated_map))
    else:
        projected = raw
    return tuple(tuple(float(value) for value in row) for row in projected.tolist())


def _raw_matrix_rows(
    converted: list[MatrixRecord],
    manifest_entries: tuple[ManifestEntry, ...],
    results_root: Path,
) -> list[dict[str, Any]]:
    xml_paths, aggregate_count = _read_selected_xml_files(results_root)
    if not converted or not xml_paths or aggregate_count != 1:
        return []
    by_stem = {path.stem: path for path in xml_paths}
    rows: list[dict[str, Any]] = []
    for index, record in enumerate(converted):
        epoch_name = record.epoch
        source_stem = ""
        match = re.fullmatch(r"epoch-[0-9]+-(.+)\.txt", epoch_name)
        if match:
            source_stem = match.group(1)
        elif manifest_entries:
            entry = next((item for item in manifest_entries if item.matrix_file == record.path), None)
            if entry is not None:
                entry_match = re.fullmatch(r"epoch-[0-9]+-(.+)\.txt", entry.epoch)
                if entry_match:
                    source_stem = entry_match.group(1)
        xml_path = by_stem.get(source_stem)
        if xml_path is None and len(converted) == len(xml_paths) and index < len(xml_paths):
            xml_path = xml_paths[index]
        if xml_path is None:
            continue
        try:
            raw = _project_raw_matrix_to_logical_ports(xml_path, record.path)
        except (OSError, ValueError, KeyError, TypeError, AttributeError, ET.ParseError) as error:
            LOGGER.warning("Skipping raw matrix %s: %s", xml_path, error)
            continue
        if len(raw) != len(record.matrix):
            # A logical-port map is required to make a smaller/larger raw
            # node matrix meaningful; leave the raw variant out explicitly.
            continue
        for src, matrix_row in enumerate(raw):
            for dst, demand in enumerate(matrix_row):
                demand_bytes = demand * 1e9 * record.epoch_duration_us / 8e6
                rows.append(
                    {
                        "epoch": record.epoch,
                        "variant": "raw",
                        "src_port": src,
                        "dst_port": dst,
                        "demand_gbps": f"{demand:.12g}",
                        "demand_bytes": f"{demand_bytes:.12g}",
                        "port_rate_gbps": f"{record.port_rate_gbps:.12g}",
                        "epoch_duration_us": record.epoch_duration_us,
                        "matrix_file": str(xml_path),
                    }
                )
    return rows


def _flow_records(path: Path) -> tuple[list[tuple[int, int, int]], list[int]]:
    rows = _read_csv(path)
    if not rows:
        return [], []
    required = {"src_port", "dst_port", "flow_size_bytes"}
    if not required.issubset(set(rows[0])):
        return [], []
    records: list[tuple[int, int, int]] = []
    for row in rows:
        records.append((int(row["src_port"]), int(row["dst_port"]), int(float(row["flow_size_bytes"]))))
    return records, [size for _, _, size in records]


def _flow_matrix(
    records: list[tuple[int, int, int]], port_count: int | None = None
) -> tuple[tuple[float, ...], ...]:
    if not records:
        return ()
    size = max(max(src, dst) for src, dst, _ in records) + 1
    if port_count is not None:
        if size > port_count:
            raise ValueError(f"flow port index exceeds configured port count {port_count}")
        size = port_count
    matrix = [[0.0] * size for _ in range(size)]
    for src, dst, value in records:
        if src < 0 or dst < 0:
            raise ValueError("flow port indexes must be non-negative")
        matrix[src][dst] += value
    return tuple(tuple(row) for row in matrix)


def _write_csv(
    path: Path,
    fieldnames: Iterable[str],
    rows: Iterable[dict[str, Any]],
    *,
    lineterminator: str = "\r\n",
) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    with path.open("w", newline="", encoding="ascii") as handle:
        writer = csv.DictWriter(
            handle, fieldnames=list(fieldnames), lineterminator=lineterminator,
        )
        writer.writeheader()
        writer.writerows(rows)


def _concat_fragments(path: Path, fieldnames: Iterable[str], fragments: Iterable[Path]) -> None:
    """Concatenate already sorted time series without reserializing each sample."""

    with path.open("wb") as output:
        output.write((",".join(fieldnames) + "\r\n").encode("ascii"))
        for fragment in fragments:
            with fragment.open("rb") as source:
                shutil.copyfileobj(source, output, length=1024 * 1024)
            fragment.unlink()


def _percentile_99(values: list[int]) -> int:
    if not values:
        return 0
    ordered = sorted(values)
    return ordered[max(0, (99 * len(ordered) + 99) // 100 - 1)]


def _matrix_rows(records: list[MatrixRecord]) -> list[dict[str, Any]]:
    rows: list[dict[str, Any]] = []
    for record in records:
        for src, matrix_row in enumerate(record.matrix):
            for dst, demand in enumerate(matrix_row):
                demand_bytes = demand * 1e9 * record.epoch_duration_us / 8e6
                rows.append(
                    {
                        "epoch": record.epoch,
                        "variant": "converted",
                        "src_port": src,
                        "dst_port": dst,
                        "demand_gbps": f"{demand:.12g}",
                        "demand_bytes": f"{demand_bytes:.12g}",
                        "port_rate_gbps": f"{record.port_rate_gbps:.12g}",
                        "epoch_duration_us": record.epoch_duration_us,
                        "matrix_file": str(record.path),
                    }
                )
    return rows


def _flow_matrix_rows(matrix: tuple[tuple[float, ...], ...]) -> list[dict[str, Any]]:
    rows: list[dict[str, Any]] = []
    for src, matrix_row in enumerate(matrix):
        for dst, demand in enumerate(matrix_row):
            rows.append(
                {
                    "epoch": "generated-flow",
                    "variant": "generated-flow",
                    "src_port": src,
                    "dst_port": dst,
                    "demand_gbps": "",
                    "demand_bytes": f"{demand:.12g}",
                    "port_rate_gbps": "",
                    "epoch_duration_us": "",
                    "matrix_file": "",
                }
            )
    return rows


def _hotspot_rows(records: list[MatrixRecord]) -> list[dict[str, Any]]:
    if not records:
        return []
    port_count = len(records[0].matrix)
    if any(len(record.matrix) != port_count for record in records):
        raise ValueError("selected converted matrices use different port counts")
    rates = {record.port_rate_gbps for record in records}
    if len(rates) != 1 or next(iter(rates)) <= 0.0:
        raise ValueError("selected converted matrices use inconsistent port rates")
    rate = next(iter(rates))
    totals = [0.0] * port_count
    duration = records[0].epoch_duration_us
    for record in records:
        for src in range(port_count):
            for dst in range(port_count):
                totals[dst] += record.matrix[src][dst]
    average = [value / len(records) for value in totals]
    total_average = sum(average)
    order = sorted(range(port_count), key=lambda port: (-average[port], port))
    rows: list[dict[str, Any]] = []
    for rank, port in enumerate(order, start=1):
        ingress_gbps = average[port]
        ingress_bytes = ingress_gbps * 1e9 * duration / 8e6
        rows.append(
            {
                "variant": "converted",
                "rank": rank,
                "port_index": port,
                "ingress_bytes": f"{ingress_bytes:.12g}",
                "average_ingress_gbps": f"{ingress_gbps:.12g}",
                "port_egress_rate_gbps": f"{rate:.12g}",
                "egress_load_percent": f"{ingress_gbps * 100.0 / rate:.12g}",
                "ingress_share_percent": f"{(ingress_gbps * 100.0 / total_average) if total_average else 0.0:.12g}",
            }
        )
    return rows


def _hotspot_rows_from_flow_matrix(
    matrix: tuple[tuple[float, ...], ...],
    rate_gbps: float,
    duration_us: float,
    variant: str = "generated-flow",
) -> list[dict[str, Any]]:
    """Build the same hotspot schema from generated-flow byte matrices."""

    if not matrix or rate_gbps <= 0.0 or duration_us <= 0.0:
        return []
    port_count = max(len(matrix), *(len(row) for row in matrix))
    ingress_bytes = [0.0] * port_count
    for row in matrix:
        for dst, value in enumerate(row):
            ingress_bytes[dst] += float(value)
    total = sum(ingress_bytes)
    order = sorted(range(port_count), key=lambda port: (-ingress_bytes[port], port))
    rows: list[dict[str, Any]] = []
    for rank, port in enumerate(order, start=1):
        bytes_value = ingress_bytes[port]
        gbps = bytes_value * 8.0 / (duration_us * 1000.0)
        rows.append(
            {
                "variant": variant,
                "rank": rank,
                "port_index": port,
                "ingress_bytes": f"{bytes_value:.12g}",
                "average_ingress_gbps": f"{gbps:.12g}",
                "port_egress_rate_gbps": f"{rate_gbps:.12g}",
                "egress_load_percent": f"{gbps * 100.0 / rate_gbps:.12g}",
                "ingress_share_percent": f"{(bytes_value * 100.0 / total) if total else 0.0:.12g}",
            }
        )
    return rows


def _representative_flows(
    results: list[TaskResult], load_label: str, is_matrix: bool
) -> tuple[list[tuple[int, int, int]], list[int]]:
    """Use the first BM with generated traffic, verifying SNDlib's shared input."""

    records = []
    sizes = []
    for result in results:
        if not result.flow_csvs:
            continue
        flows, current_sizes = _flow_records(result.flow_csvs[0])
        if not sizes:
            records, sizes = flows, sorted(current_sizes)
            if not is_matrix:
                break
        elif sorted(current_sizes) != sizes:
            raise ValueError(f"generated flow-size mismatch across BMs for load {load_label}")
    return records, sizes


def _write_load_outputs(
    output_dir: Path,
    result_list: list[TaskResult],
    manifest_entries: tuple[ManifestEntry, ...],
    results_root: Path,
    port_count: int | None,
) -> None:
    load_label = result_list[0].load_label
    load_dir = output_dir / load_label
    ordered = result_list  # The coordinator sorts BM rows once for both output tables.
    is_matrix = bool(
        manifest_entries
        or not LOAD_PERCENT_RE.fullmatch(load_label)
        or any(result.matrix_paths for result in ordered)
    )
    flows, flow_sizes = _representative_flows(ordered, load_label, is_matrix)
    _write_csv(
        load_dir / "bm-summary.csv",
        SUMMARY_FIELDS,
        [result.summary_row for result in ordered],
    )
    epoch_rows = sorted(
        (row for result in ordered for row in result.epoch_rows),
        key=lambda row: (str(row.get("bm", "")), str(row.get("epoch_label", ""))),
    )
    if is_matrix or any(row["sampled_epochs"] for row in epoch_rows):
        _write_csv(load_dir / "epoch-summary.csv", EPOCH_FIELDS, epoch_rows)

    _concat_fragments(
        load_dir / "buffer-usage-timeseries.csv", USAGE_FIELDS,
        (path for result in ordered for path in result.usage_fragments),
    )
    _concat_fragments(
        load_dir / "congested-voq-timeseries.csv", VOQ_FIELDS,
        (result.voq_fragment for result in ordered),
    )
    hit_rate_rows = sorted(
        (row for result in ordered for row in result.hit_rate_rows),
        key=lambda row: (
            str(row.get("bm", "")),
            str(row.get("run_name", "")),
            str(row.get("epoch_label", "")),
            int(row.get("port", 0)),
            int(row.get("priority", 0)),
        ),
    )
    _write_csv(load_dir / "voq-hit-rate-summary.csv", VOQ_HIT_RATE_FIELDS, hit_rate_rows)

    cdf_rows = [
        {"flow_size_bytes": value, "cdf_percent": 100.0 * index / len(flow_sizes)}
        for index, value in enumerate(flow_sizes, start=1)
    ]
    _write_csv(load_dir / "flow-size-cdf.csv", FLOW_CDF_FIELDS, cdf_rows)
    flow_summary = (
        [
            {
                "rate_load": load_label,
                "flow_count": len(flow_sizes),
                "avg_flow_size_bytes": sum(flow_sizes) / len(flow_sizes),
                "p99_flow_size_bytes": _percentile_99(flow_sizes),
            }
        ]
        if flow_sizes
        else []
    )
    _write_csv(load_dir / "flow-size-summary.csv", FLOW_SUMMARY_FIELDS, flow_summary)

    matrix_inputs = [(entry.matrix_file, entry.epoch) for entry in manifest_entries
                     if entry.matrix_file.is_file()]
    if not matrix_inputs:
        paths = next((result.matrix_paths for result in ordered if result.matrix_paths), ())
        matrix_inputs = [(path, None) for path in paths]
    matrix_records: list[MatrixRecord] = []
    for path, epoch in matrix_inputs:
        matrix_records.extend(_read_converted_matrices(path, epoch))
    matrix_rows = _matrix_rows(matrix_records)
    raw_rows = _raw_matrix_rows(
        matrix_records,
        manifest_entries,
        results_root,
    )
    matrix_rows = raw_rows + matrix_rows
    matrix_rows.sort(
        key=lambda row: (
            str(row.get("epoch", "")),
            str(row.get("variant", "")),
            int(row.get("src_port", 0)),
            int(row.get("dst_port", 0)),
        )
    )
    if not matrix_rows and flows:
        flow_matrix = _flow_matrix(flows, port_count)
        matrix_rows = _flow_matrix_rows(flow_matrix)
        summary = ordered[0].summary_row
        try:
            rate_gbps = float(summary.get("link_gbps", 0.0))
            duration_us = float(summary.get("segment_ms", 0.0)) * 1000.0
        except (TypeError, ValueError):
            rate_gbps = duration_us = 0.0
        hotspot_rows = _hotspot_rows_from_flow_matrix(flow_matrix, rate_gbps, duration_us)
    else:
        hotspot_rows = _hotspot_rows(matrix_records)
    _write_csv(load_dir / "traffic-demand-matrix.csv", MATRIX_FIELDS, matrix_rows)
    _write_csv(load_dir / "hotspot-share-distribution.csv", HOTSPOT_FIELDS, hotspot_rows)


def _task_label(task: RunTask) -> str:
    return f"load={shlex.quote(task.load_label)} bm={shlex.quote(task.bm)}"


def _load_output_sort_key(label: str) -> tuple[float, str]:
    parsed = _parse_load_dir_name(label)
    return (parsed[1], parsed[0]) if parsed is not None else (float("inf"), label)


def _publish(staging: Path, output_dir: Path) -> None:
    """Replace generated CSVs only, including removing summaries for vanished loads."""

    by_load = staging / "by-load"
    existing = output_dir / "by-load"
    names = {path.name for path in by_load.glob("*/*.csv")} | {"epoch-summary.csv"}
    if existing.is_dir():
        for directory in existing.iterdir():
            if directory.is_symlink() or not directory.is_dir() or not _parse_load_dir_name(directory.name):
                continue
            for name in names:
                if not (by_load / directory.name / name).exists():
                    (directory / name).unlink(missing_ok=True)
            if not any(directory.iterdir()):
                directory.rmdir()
    for path in sorted(by_load.glob("*/*.csv")):
        dest = output_dir / path.relative_to(staging)
        dest.parent.mkdir(parents=True, exist_ok=True)
        path.replace(dest)
    across = Path("across-load/bm-summary.csv")
    (output_dir / across.parent).mkdir(exist_ok=True)
    (staging / across).replace(output_dir / across)


def _process_tasks(
    tasks: list[RunTask], results_root: Path, staging: Path, parallel: int,
    port_count: int | None, paper_summary: bool = False,
) -> int:
    results_by_load: dict[str, list[TaskResult]] = {}
    failures = 0
    with ProcessPoolExecutor(max_workers=parallel) as executor:
        futures = {}
        for task in tasks:
            print(f"[data-task] {_task_label(task)} status=start", flush=True)
            futures[executor.submit(_worker, task, paper_summary)] = task
        for future in as_completed(futures):
            task = futures[future]
            try:
                result = future.result()
            except Exception as exc:
                failures += 1
                message = str(exc).replace("\n", " ")
                print(f"[data-task] {_task_label(task)} status=failed error={shlex.quote(message)}",
                      flush=True)
                continue
            results_by_load.setdefault(result.load_label, []).append(result)
            print(f"[data-task] {_task_label(task)} status=done", flush=True)
    if failures:
        print(f"[data-summary] status=failed tasks={failures}", flush=True)
        return 1

    manifest = [] if paper_summary else _read_manifest(results_root)
    rows = []
    for label in sorted(results_by_load, key=_load_output_sort_key):
        results = sorted(results_by_load[label], key=lambda result: result.bm)
        if paper_summary:
            for result in results:
                row = result.summary_row
                if result.bm in {"themis", "themis-sbm-o8-i0p25"}:
                    row["worst_port_hit_rate"] = summarize_port_hit_rates(
                        result.hit_rate_rows, result.bm
                    ).worst_port_hit_rate
                rows.append(row)
            continue
        load = results[0].summary_row["load"]
        entries = tuple(entry for entry in manifest if _load_matches(entry, load, label))
        try:
            _write_load_outputs(staging / "by-load", results, entries, results_root, port_count)
        except Exception as exc:
            print(f"[data-summary] status=failed phase=merge load={label} error={exc}", flush=True)
            return 1
        rows.extend(result.summary_row for result in results)
    if paper_summary:
        _write_csv(
            staging / "bm-summary.csv", PAPER_SUMMARY_FIELDS, rows, lineterminator="\n",
        )
    else:
        _write_csv(staging / "across-load" / "bm-summary.csv", SUMMARY_FIELDS, rows)
    return 0


def run_data_stage(
    results_root: Path,
    output_dir: Path,
    bms: Iterable[Any] | None = None,
    test_name: str | None = None,
    parallel: int = DEFAULT_PARALLEL,
    segment_us: int | None = None,
    total_us: int | None = None,
    input_bin_us: int | None = None,
    link_gbps: float | None = None,
    port_count: int | None = None,
    paper_summary: bool = False,
) -> int:
    """Build the full set of tables or the single paper CSV from raw runs."""

    results_root = Path(results_root)
    output_dir = Path(output_dir)
    if segment_us is None:
        segment_us = total_us
    for name, value in (("parallel", parallel), ("segment_us", segment_us),
                        ("input_bin_us", input_bin_us), ("link_gbps", link_gbps),
                        ("port_count", port_count)):
        if value is not None and value <= 0:
            raise ValueError(f"{name} must be positive")
    output_dir.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(prefix=".backbone-", dir=output_dir) as temporary:
        staging = Path(temporary)
        tasks = discover_tasks(results_root, staging, bms, test_name, segment_us, link_gbps)
        if not tasks:
            print(f"[data-summary] status=failed reason=no-runs results_root={results_root}", flush=True)
            return 1
        if _process_tasks(tasks, results_root, staging, parallel, port_count, paper_summary):
            return 1
        if paper_summary:
            (staging / "bm-summary.csv").replace(output_dir / "bm-summary.csv")
        else:
            _publish(staging, output_dir)

    loads = len({task.load_label for task in tasks})
    print(f"[data-summary] status=done tasks={len(tasks)} loads={loads} "
          f"output={shlex.quote(str(output_dir))}", flush=True)
    return 0


def build_parser() -> argparse.ArgumentParser:
    parser = argparse.ArgumentParser(
        description="Process MAWI trace or SNDlib traffic-matrix runs into unified summary CSV files."
    )
    parser.add_argument("--results-root", type=Path, required=True)
    parser.add_argument("--output-dir", type=Path, required=True)
    parser.add_argument("--segment-us", "--total-us", dest="segment_us", type=int, default=None)
    parser.add_argument("--input-bin-us", type=int, default=None)
    parser.add_argument("--link-gbps", type=float, default=None)
    parser.add_argument("--port-count", type=int, default=None)
    parser.add_argument("--test-name", default=None)
    parser.add_argument(
        "--bm",
        action="append",
        nargs="+",
        default=None,
        help="BM names; repeat --bm or provide several names after one flag (commas are accepted).",
    )
    parser.add_argument("--parallel", type=int, default=DEFAULT_PARALLEL)
    parser.add_argument(
        "--paper-summary",
        action="store_true",
        help="Write only output-dir/bm-summary.csv for the paper plotter.",
    )
    parser.add_argument("--log-level", choices=("DEBUG", "INFO", "WARNING", "ERROR"), default="INFO")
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
        return run_data_stage(
            args.results_root,
            args.output_dir,
            bms=args.bm,
            test_name=args.test_name,
            parallel=args.parallel,
            segment_us=args.segment_us,
            input_bin_us=args.input_bin_us,
            link_gbps=args.link_gbps,
            port_count=args.port_count,
            paper_summary=args.paper_summary,
        )
    except Exception as exc:  # noqa: BLE001 - CLI returns a stable non-zero status
        message = str(exc).replace("\n", " ")
        print(f"[data-summary] status=failed error={shlex.quote(message)}", flush=True)
        return 2


if __name__ == "__main__":
    raise SystemExit(main())
