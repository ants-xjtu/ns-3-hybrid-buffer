#!/usr/bin/env python3
"""Collect traffic-matrix summary data without rendering plots.

The traffic-matrix runner has two on-disk layouts in the wild.  A load can be
represented by one completed directory (the ``direct`` layout), or by a
directory containing one completed child per selected epoch (the ``epoch``
layout).  This module deliberately handles both layouts at the data boundary
and keeps plotting out of the worker processes.

One process worker owns one ``(BM, load)`` pair.  Workers only read input and
return pickle-friendly records; the coordinator sorts all records and is the
only process that writes CSV files.  That makes repeated runs byte stable even
when worker completion order changes.  Unified output writes load-local CSVs
below ``by-load/<load>/`` and a merged ``across-load/bm-summary.csv``.
"""

from __future__ import annotations

import argparse
import csv
import logging
import math
import os
import re
import shlex
import sys
import xml.etree.ElementTree as ET
from concurrent.futures import ProcessPoolExecutor, as_completed
from pathlib import Path
from typing import Any, Iterable, NamedTuple


SCRIPT_DIR = Path(__file__).resolve().parent
if str(SCRIPT_DIR) not in sys.path:
    sys.path.insert(0, str(SCRIPT_DIR))

from voq_hit_rate_summary import (  # noqa: E402
    SUMMARY_FIELDS as HIT_RATE_SUMMARY_FIELDS,
    VOQ_FIELDS as HIT_RATE_VOQ_FIELDS,
    read_voq_hit_rates,
    summarize_hit_rates,
)


LOGGER = logging.getLogger("traffic_matrix_summary_data")
DEFAULT_PARALLEL = 2
FLOW_CSV_NAME = "generated-traffic-flows.csv"
LAYOUT_LEGACY = "legacy"
LAYOUT_UNIFIED = "unified"
LAYOUTS = (LAYOUT_LEGACY, LAYOUT_UNIFIED)

# Keep these columns compatible with plot_traffic_matrix_summary.py.  The
# additional load/source columns are useful when a per-load directory is
# inspected independently and are ignored by older consumers.
SUMMARY_FIELDS = (
    "bm",
    "load",
    "load_label",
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
THEMIS_VARIANT_BMS = (
    "themis-sbm-o16-i1",
    "themis-sbm-o16-i0p5",
    "themis-sbm-o16-i0p25",
    "themis-sbm-o16-i0p125",
    "themis-sbm-o8-i1",
    "themis-sbm-o8-i0p5",
    "themis-sbm-o8-i0p25",
    "themis-sbm-o8-i0p125",
    "themis-sbm-o4-i1",
    "themis-sbm-o4-i0p5",
    "themis-sbm-o4-i0p25",
    "themis-sbm-o4-i0p125",
    "themis-sbm-o2-i1",
    "themis-sbm-o2-i0p5",
    "themis-sbm-o2-i0p25",
    "themis-sbm-o2-i0p125",
)
KNOWN_BMS = (
    "bbm",
    "bbm-bandwidth-agnostic",
    "bbm-no-bandwidth",
    "bbm-pushout",
    "bbm-reactive",
    "dt",
    "dt-bandwidth-aware",
    "dt-proactive",
    "dt-spill",
    "dt-sram",
    "occamy",
    "pushout",
    "themis",
    *THEMIS_VARIANT_BMS,
)
BM_ALIASES = {name.lower(): name.lower() for name in KNOWN_BMS}
BM_ALIASES.update(
    {
        "bbm-bandwidth-agnostic": "bbm-bandwidth-agnostic",
        "bbm-no-bandwidth": "bbm-no-bandwidth",
        "dt-bandwidth-aware": "dt-bandwidth-aware",
        "dt-proactive": "dt-proactive",
        "dt-spill": "dt-spill",
        "dt-sram": "dt-sram",
    }
)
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
    manifest_entries: tuple[ManifestEntry, ...]


class RunResult(NamedTuple):
    """Summary records for one direct or epoch run."""

    row: dict[str, Any]
    usage_rows: list[dict[str, Any]]
    voq_rows: list[dict[str, Any]]
    flow_csvs: tuple[str, ...]
    matrix_paths: tuple[str, ...]
    hit_rate_rows: tuple[dict[str, Any], ...] = ()


class TaskResult(NamedTuple):
    """Pickle-friendly result returned for one BM/load task."""

    load_label: str
    load: float
    bm: str
    summary_row: dict[str, Any]
    epoch_rows: list[dict[str, Any]]
    usage_rows: list[dict[str, Any]]
    voq_rows: list[dict[str, Any]]
    flow_csvs: tuple[str, ...]
    matrix_paths: tuple[str, ...]
    hit_rate_rows: tuple[dict[str, Any], ...] = ()


class MatrixRecord(NamedTuple):
    """One converted matrix epoch used to build long-form CSV output."""

    epoch: str
    matrix: tuple[tuple[float, ...], ...]
    port_rate_gbps: float
    epoch_duration_us: int
    path: Path


def _canonical_bm(value: str) -> str:
    stripped = str(value).strip().lower()
    return BM_ALIASES.get(stripped, stripped)


def _flatten_bm_values(values: Iterable[Any] | None) -> list[str]:
    if values is None:
        return []
    flattened: list[str] = []
    for value in values:
        if isinstance(value, (list, tuple, set)):
            flattened.extend(_flatten_bm_values(value))
        else:
            flattened.extend(str(value).replace(",", " ").split())
    normalized = [_canonical_bm(value) for value in flattened if value.strip()]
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
    if not results_root.exists():
        return []
    discovered: set[str] = set()
    for path in results_root.rglob("*"):
        if not path.is_dir():
            continue
        canonical = _canonical_bm(path.name)
        if canonical in KNOWN_BMS or THEMIS_VARIANT_RE.fullmatch(path.name):
            discovered.add(canonical)
    return sorted(discovered)


def _parse_load_dir_name(name: str) -> tuple[str, float] | None:
    match = LOAD_RE.fullmatch(name)
    if match:
        return name, float(match.group("load"))
    match = LOAD_PERCENT_RE.fullmatch(name)
    if match:
        return name, float(match.group("load"))
    match = LOAD_PREFIX_RE.fullmatch(name)
    if match:
        return name, float(match.group("load"))
    return None
def parse_load_dir_name(name: str) -> tuple[str, float]:
    """Public strict version of the load-directory parser."""

    parsed = _parse_load_dir_name(name)
    if parsed is None:
        raise ValueError(f"unsupported load directory name: {name}")
    return parsed


def _load_sort_key(path: Path) -> tuple[float, str]:
    parsed = _parse_load_dir_name(path.name)
    return (parsed[1] if parsed is not None else float("inf"), path.name)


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
    names = {
        candidate.name
        for candidate in path.rglob("*")
        if candidate.is_file()
    }
    return bool(
        any(name == FLOW_CSV_NAME for name in names)
        or any(name.startswith(("tm-stats-", "flow-monitor-", "wcache-usage-", "wbuffer-usage-")) for name in names)
        or any(name in {"input-matrix.txt", "sampled-matrix.txt", "matrix.txt"} for name in names)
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

    # Epoch layouts mark each epoch child explicitly.  Requiring case.status
    # here keeps auxiliary directories and incomplete children out of the
    # summary while still allowing a status-less direct fixture below.
    children = sorted(
        (
            path
            for path in load_dir.iterdir()
            if path.is_dir() and _read_case_status(path) == "OK"
        ),
        key=lambda path: path.name,
    )
    if children:
        return children
    if _has_run_source(load_dir) or not status:
        return [load_dir]
    return []


def _discover_bm_dirs(results_root: Path, bm: str) -> list[Path]:
    """Find BM directories in direct, kind-prefixed, and feature layouts."""

    wanted = _canonical_bm(bm)
    candidates: set[Path] = set()
    if results_root.is_dir() and _canonical_bm(results_root.name) == wanted:
        candidates.add(results_root)
    if results_root.is_dir():
        for path in results_root.rglob("*"):
            if path.is_dir() and _canonical_bm(path.name) == wanted:
                candidates.add(path)
    return sorted(candidates, key=lambda path: str(path.resolve()))


def discover_tasks(
    results_root: Path,
    bms: Iterable[Any] | None = None,
    test_name: str | None = None,
) -> list[RunTask]:
    """Discover one task per BM/load, accepting direct and epoch layouts."""

    results_root = Path(results_root)
    selected_bms = _normalise_bms(bms, results_root)
    manifest = _read_manifest(results_root)
    tasks: list[RunTask] = []
    seen: set[tuple[str, str, str]] = set()
    for bm in selected_bms:
        for bm_dir in _discover_bm_dirs(results_root, bm):
            for load_dir in sorted(
                (path for path in bm_dir.iterdir() if path.is_dir() and _parse_load_dir_name(path.name)),
                key=_load_sort_key,
            ):
                parsed = _parse_load_dir_name(load_dir.name)
                assert parsed is not None
                load_label, load = parsed
                run_dirs = tuple(discover_run_dirs(load_dir))
                key = (bm, load_label, str(load_dir.resolve()))
                if key in seen:
                    continue
                seen.add(key)
                sampled = _read_sampled_epochs(load_dir)
                entries = tuple(
                    entry
                    for entry in manifest
                    if _load_matches(entry, load, load_label)
                )
                if not run_dirs and not entries:
                    continue
                tasks.append(
                    RunTask(
                        load_label,
                        load,
                        bm,
                        load_dir,
                        run_dirs,
                        test_name,
                        tuple(sampled),
                        entries,
                    )
                )
    return sorted(tasks, key=lambda task: (task.load, task.load_label, task.bm, str(task.load_dir)))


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


def _safe_series(rows: list[dict[str, str]], key: str) -> list[tuple[float, float]]:
    result: list[tuple[float, float]] = []
    for row in rows:
        if row.get(key, "") in (None, "") or row.get("time", "") in (None, ""):
            continue
        result.append((float(row["time"]), float(row[key])))
    return result


def _average(series: list[tuple[float, float]]) -> float:
    return sum(value for _, value in series) / len(series) if series else 0.0


def _last_counter(rows: list[dict[str, str]], key: str) -> int:
    for row in reversed(rows):
        if row.get(key, "") not in (None, ""):
            return int(float(row[key]))
    return 0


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


def _base_row(task: RunTask, epoch_label: str, run_dir: Path, status: str) -> dict[str, Any]:
    sampled = _read_sampled_epochs(run_dir)
    if not sampled and run_dir == task.load_dir:
        sampled = list(task.sampled_epochs)
    source_path = run_dir / "input-matrix-source.txt"
    source = ""
    if source_path.is_file():
        source_text = source_path.read_text(encoding="utf-8").strip()
        if source_text:
            source = Path(source_text).name
    row = {
        "bm": task.bm,
        "load": task.load,
        "load_label": task.load_label,
        "epoch_label": epoch_label,
        "sampled_epoch_count": len(sampled),
        "sampled_epochs": " ".join(sampled),
        "input_matrix_source": source,
        "status": status or "OK",
        "tx_packets": 0.0,
        "rx_packets": 0.0,
        "total_dropped_pkts": 0.0,
        "sram_dropped_pkts": 0.0,
        "dram_dropped_pkts": 0.0,
        "drop_rate": 0.0,
        "delivery_ratio": 0.0,
        "tx_bytes": 0.0,
        "rx_bytes": 0.0,
        "total_dropped_bytes": 0.0,
        "xml_lost_packets": 0.0,
        "avg_sram_buffered_bytes": 0.0,
        "avg_dram_buffered_bytes": 0.0,
        "avg_total_buffered_bytes": 0.0,
        "avg_wcache_usage_bytes": 0.0,
        "peak_sram_buffered_bytes": 0.0,
        "peak_dram_buffered_bytes": 0.0,
        "peak_total_buffered_bytes": 0.0,
        "peak_wcache_bytes": 0.0,
    }
    row.update(summarize_hit_rates((), task.bm))
    return row


def _summarize_run(task: RunTask, run_dir: Path, index: int) -> RunResult:
    test_name = _infer_test_name(run_dir, task.test_name)
    status = _read_case_status(run_dir)
    if not status:
        status = "OK"
    input_source = run_dir / "input-matrix-source.txt"
    source_label = ""
    if input_source.is_file():
        source_text = input_source.read_text(encoding="utf-8").strip()
        if source_text:
            source_label = Path(source_text).stem
    epoch_label = source_label or (run_dir.name if len(task.run_dirs) > 1 else "")
    row = _base_row(task, epoch_label, run_dir, status)

    tm_path = _find_tm_stats(run_dir, test_name)
    tm_rows = _read_csv(tm_path) if tm_path is not None else []
    flow_path = _find_flow_monitor(run_dir, test_name)
    if flow_path is not None:
        row.update(_summarize_flow_monitor(flow_path))
    elif tm_rows:
        # A partially traced run still has useful drop counters.  Keep packet
        # totals at zero rather than failing the entire load.
        row["total_dropped_pkts"] = _last_counter(tm_rows, "total_dropped_pkts")
        row["total_dropped_bytes"] = _last_counter(tm_rows, "total_dropped_bytes")

    usage_rows: list[dict[str, Any]] = []
    for usage_key, source_rows, value_key in (
        ("sram", tm_rows, "sram_buffered_bytes"),
        ("dram", tm_rows, "dram_buffered_bytes"),
    ):
        series = _safe_series(source_rows, value_key)
        if series:
            usage_rows.extend(
                {"bm": task.bm, "usage_key": usage_key, "time": time_value, "value": value}
                for time_value, value in series
            )
            row[f"avg_{usage_key}_buffered_bytes"] = _average(series)
            row[f"peak_{usage_key}_buffered_bytes"] = max(value for _, value in series)

    total_series = _safe_series(tm_rows, "total_buffered_bytes")
    if not total_series:
        sram_series = _safe_series(tm_rows, "sram_buffered_bytes")
        dram_series = _safe_series(tm_rows, "dram_buffered_bytes")
        by_time = {time_value: value for time_value, value in sram_series}
        for time_value, value in dram_series:
            by_time[time_value] = by_time.get(time_value, 0.0) + value
        total_series = sorted(by_time.items())
    if total_series:
        row["avg_total_buffered_bytes"] = _average(total_series)
        row["peak_total_buffered_bytes"] = max(value for _, value in total_series)
        usage_rows.extend(
            {"bm": task.bm, "usage_key": "total", "time": time_value, "value": value}
            for time_value, value in total_series
        )

    hit_rate_source_rows = read_voq_hit_rates(run_dir, test_name, task.bm)
    row.update(summarize_hit_rates(hit_rate_source_rows, task.bm))
    run_name = test_name or run_dir.name
    hit_rate_rows = tuple(
        {
            "bm": task.bm,
            "run_name": run_name,
            "epoch_label": epoch_label,
            **source_row,
        }
        for source_row in hit_rate_source_rows
    )

    usage_path = _find_usage(run_dir, test_name)
    if usage_path is not None:
        usage_source = _read_csv(usage_path)
        series = _safe_series(usage_source, "allocated_wbuffer_bytes")
        if not series:
            series = _safe_series(usage_source, "wcache_bytes")
        if not series:
            series = _safe_series(usage_source, "buffered_bytes")
        if series:
            usage_rows.extend(
                {"bm": task.bm, "usage_key": "wcache", "time": time_value, "value": value}
                for time_value, value in series
            )
            row["avg_wcache_usage_bytes"] = _average(series)
            row["peak_wcache_bytes"] = max(value for _, value in series)

    voq_rows: list[dict[str, Any]] = []
    voq_candidates = (
        sorted(run_dir.rglob(f"tm-congested-voq-{test_name}.csv"))
        if test_name
        else sorted(run_dir.rglob("tm-congested-voq-*.csv"))
    )
    if voq_candidates:
        values: dict[float, float] = {0.0: 0.0}
        for source_row in _read_csv(voq_candidates[0]):
            if source_row.get("time", "") == "" or source_row.get("congested_voq_count", "") == "":
                continue
            values[float(source_row["time"])] = float(source_row["congested_voq_count"])
        voq_rows = [
            {"bm": task.bm, "time": time_value, "congested_voq_count": value}
            for time_value, value in sorted(values.items())
        ]

    flow_csvs = tuple(
        str(path)
        for path in sorted(run_dir.rglob(FLOW_CSV_NAME))
        if path.is_file()
    )
    matrix_paths = tuple(
        str(path)
        for path in sorted(
            path
            for path in run_dir.rglob("*")
            if path.is_file() and path.name in {"input-matrix.txt", "sampled-matrix.txt", "matrix.txt"}
        )
    )
    return RunResult(row, usage_rows, voq_rows, flow_csvs, matrix_paths, hit_rate_rows)


def _aggregate_rows(task: RunTask, rows: list[dict[str, Any]]) -> dict[str, Any]:
    if not rows:
        return _base_row(task, "", task.load_dir, "MISSING")
    result = _base_row(task, "", task.load_dir, "OK")
    for field in AVERAGE_FIELDS:
        result[field] = sum(float(row.get(field, 0.0)) for row in rows) / len(rows)
    for field in PEAK_FIELDS:
        result[field] = max(float(row.get(field, 0.0)) for row in rows)
    sampled = set(task.sampled_epochs)
    for row in rows:
        sampled.update(str(row.get("sampled_epochs", "")).split())
    result["sampled_epoch_count"] = len(sampled) if sampled else len(rows)
    result["sampled_epochs"] = " ".join(sorted(sampled))
    result["status"] = "OK" if all(str(row.get("status", "OK")) == "OK" for row in rows) else "PARTIAL"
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


def _aggregate_usage(rows: list[dict[str, Any]]) -> list[dict[str, Any]]:
    if not rows:
        return []
    values: dict[tuple[str, float], list[float]] = {}
    for row in rows:
        key = (str(row["usage_key"]), float(row["time"]))
        values.setdefault(key, []).append(float(row["value"]))
    return [
        {
            "bm": str(rows[0]["bm"]),
            "usage_key": usage_key,
            "time": time_value,
            "value": sum(values_for_time) / len(values_for_time),
        }
        for (usage_key, time_value), values_for_time in sorted(values.items())
    ]


def _aggregate_voq(rows: list[dict[str, Any]]) -> list[dict[str, Any]]:
    if not rows:
        return []
    values: dict[float, list[float]] = {}
    for row in rows:
        values.setdefault(float(row["time"]), []).append(float(row["congested_voq_count"]))
    return [
        {
            "bm": str(rows[0]["bm"]),
            "time": time_value,
            "congested_voq_count": sum(values_for_time) / len(values_for_time),
        }
        for time_value, values_for_time in sorted(values.items())
    ]


def _worker(task: RunTask) -> TaskResult:
    """Read one BM/load unit; this function remains top-level for pickling."""

    run_results = [
        _summarize_run(task, run_dir, index)
        for index, run_dir in enumerate(task.run_dirs)
    ]
    epoch_rows = [result.row for result in run_results]
    hit_rate_rows = tuple(
        row
        for result in run_results
        for row in result.hit_rate_rows
    )
    summary_row = _aggregate_rows(task, epoch_rows)
    summary_row.update(_aggregate_hit_rates(task, run_results))
    flow_csvs = tuple(sorted({path for result in run_results for path in result.flow_csvs}))
    matrix_paths = tuple(sorted({path for result in run_results for path in result.matrix_paths}))
    if task.manifest_entries:
        matrix_paths = tuple(
            sorted({str(entry.matrix_file) for entry in task.manifest_entries if entry.matrix_file.is_file()})
        )
    return TaskResult(
        task.load_label,
        task.load,
        task.bm,
        summary_row,
        epoch_rows,
        _aggregate_usage([row for result in run_results for row in result.usage_rows]),
        _aggregate_voq([row for result in run_results for row in result.voq_rows]),
        flow_csvs,
        matrix_paths,
        hit_rate_rows,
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


def _flow_matrix(records: list[tuple[int, int, int]]) -> tuple[tuple[float, ...], ...]:
    if not records:
        return ()
    size = max(max(src, dst) for src, dst, _ in records) + 1
    matrix = [[0.0] * size for _ in range(size)]
    for src, dst, value in records:
        if src < 0 or dst < 0:
            raise ValueError("flow port indexes must be non-negative")
        matrix[src][dst] += value
    return tuple(tuple(row) for row in matrix)


def _write_csv_atomic(path: Path, fieldnames: Iterable[str], rows: Iterable[dict[str, Any]]) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    temp = path.with_name(f".{path.name}.{os.getpid()}.tmp")
    try:
        with temp.open("w", newline="", encoding="ascii") as handle:
            writer = csv.DictWriter(handle, fieldnames=list(fieldnames), extrasaction="ignore")
            writer.writeheader()
            writer.writerows(rows)
            handle.flush()
            os.fsync(handle.fileno())
        os.replace(temp, path)
    finally:
        if temp.exists():
            temp.unlink()


def _read_flow_sizes(path: str | None) -> list[int]:
    if path is None:
        return []
    _, sizes = _flow_records(Path(path))
    return sizes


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


def _validated_flow_paths(
    result_list: list[TaskResult], load_label: str
) -> tuple[list[str], list[int]]:
    """Return deterministic flow paths after checking BM consistency."""

    flow_paths_by_bm = {
        result.bm: sorted(result.flow_csvs)
        for result in result_list
        if result.flow_csvs
    }
    canonical_flow_sizes: list[int] | None = None
    for bm in sorted(flow_paths_by_bm):
        sizes_for_bm = [_read_flow_sizes(path) for path in flow_paths_by_bm[bm]]
        if not sizes_for_bm:
            continue
        if canonical_flow_sizes is None:
            canonical_flow_sizes = sorted(sizes_for_bm[0])
            continue
        if sorted(sizes_for_bm[0]) != canonical_flow_sizes:
            raise ValueError(f"generated flow-size mismatch across BMs for load {load_label}")
    paths = sorted(path for paths in flow_paths_by_bm.values() for path in paths)
    return paths, _read_flow_sizes(paths[0] if paths else None)


def _write_load_outputs(
    output_dir: Path,
    result_list: list[TaskResult],
    total_matrix_entries: dict[str, tuple[ManifestEntry, ...]],
    results_root: Path,
) -> None:
    if not result_list:
        return
    load_label = result_list[0].load_label
    load_dir = output_dir / load_label
    ordered = sorted(result_list, key=lambda result: result.bm)
    flow_paths, flow_sizes = _validated_flow_paths(ordered, load_label)
    _write_csv_atomic(
        load_dir / "bm-summary.csv",
        SUMMARY_FIELDS,
        [result.summary_row for result in ordered],
    )
    epoch_rows = sorted(
        (row for result in ordered for row in result.epoch_rows),
        key=lambda row: (str(row.get("bm", "")), str(row.get("epoch_label", ""))),
    )
    _write_csv_atomic(load_dir / "epoch-summary.csv", EPOCH_FIELDS, epoch_rows)

    usage_rows = sorted(
        (row for result in ordered for row in result.usage_rows),
        key=lambda row: (str(row["bm"]), str(row["usage_key"]), float(row["time"])),
    )
    _write_csv_atomic(load_dir / "buffer-usage-timeseries.csv", USAGE_FIELDS, usage_rows)
    voq_rows = sorted(
        (row for result in ordered for row in result.voq_rows),
        key=lambda row: (str(row["bm"]), float(row["time"])),
    )
    _write_csv_atomic(load_dir / "congested-voq-timeseries.csv", VOQ_FIELDS, voq_rows)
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
    _write_csv_atomic(load_dir / "voq-hit-rate-summary.csv", VOQ_HIT_RATE_FIELDS, hit_rate_rows)

    ordered_sizes = sorted(flow_sizes)
    cdf_rows = [
        {"flow_size_bytes": value, "cdf_percent": 100.0 * index / len(ordered_sizes)}
        for index, value in enumerate(ordered_sizes, start=1)
    ]
    _write_csv_atomic(load_dir / "flow-size-cdf.csv", FLOW_CDF_FIELDS, cdf_rows)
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
    _write_csv_atomic(load_dir / "flow-size-summary.csv", FLOW_SUMMARY_FIELDS, flow_summary)

    manifest_entries = total_matrix_entries.get(load_label, ())
    canonical_matrix_paths = next(
        (result.matrix_paths for result in ordered if result.matrix_paths),
        (),
    )
    matrix_paths = sorted(
        {Path(path) for path in canonical_matrix_paths}
        | {entry.matrix_file for entry in manifest_entries if entry.matrix_file.is_file()}
    )
    matrix_records: list[MatrixRecord] = []
    if manifest_entries:
        for entry in sorted(manifest_entries, key=lambda item: (item.epoch, str(item.matrix_file))):
            if not entry.matrix_file.is_file():
                continue
            try:
                matrix_records.extend(_read_converted_matrices(entry.matrix_file, entry.epoch))
            except (OSError, ValueError) as error:
                LOGGER.warning("Skipping converted matrix %s: %s", entry.matrix_file, error)
    else:
        for path in matrix_paths:
            try:
                matrix_records.extend(_read_converted_matrices(path))
            except (OSError, ValueError) as error:
                LOGGER.warning("Skipping converted matrix %s: %s", path, error)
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
    if not matrix_rows and flow_paths:
        records, _ = _flow_records(Path(flow_paths[0]))
        matrix_rows = _flow_matrix_rows(_flow_matrix(records))
    _write_csv_atomic(load_dir / "traffic-demand-matrix.csv", MATRIX_FIELDS, matrix_rows)
    _write_csv_atomic(load_dir / "hotspot-share-distribution.csv", HOTSPOT_FIELDS, _hotspot_rows(matrix_records))


def _task_label(task: RunTask) -> str:
    return f"load={shlex.quote(task.load_label)} bm={shlex.quote(task.bm)}"


def _load_output_sort_key(label: str) -> tuple[float, str]:
    parsed = _parse_load_dir_name(label)
    return (parsed[1], parsed[0]) if parsed is not None else (float("inf"), label)


def _write_across_load_summary(
    output_dir: Path,
    results_by_load: dict[str, list[TaskResult]],
) -> None:
    """Write one stable BM summary containing every processed load."""

    rows = [
        result.summary_row
        for load_label in sorted(results_by_load, key=_load_output_sort_key)
        for result in sorted(results_by_load[load_label], key=lambda value: value.bm)
    ]
    _write_csv_atomic(output_dir / "across-load" / "bm-summary.csv", SUMMARY_FIELDS, rows)


def run_data_stage(
    results_root: Path,
    output_dir: Path,
    bms: Iterable[Any] | None = None,
    test_name: str | None = None,
    parallel: int = DEFAULT_PARALLEL,
    layout: str = LAYOUT_LEGACY,
) -> int:
    """Process one kind root and return a shell-style status code."""

    results_root = Path(results_root)
    output_dir = Path(output_dir)
    if parallel <= 0:
        raise ValueError("parallel must be positive")
    if layout not in LAYOUTS:
        raise ValueError(f"layout must be one of: {', '.join(LAYOUTS)}")
    per_load_output_dir = output_dir / "by-load" if layout == LAYOUT_UNIFIED else output_dir
    tasks = discover_tasks(results_root, bms, test_name)
    if not tasks:
        print(
            f"[data-summary] status=failed reason=no-runs results_root={shlex.quote(str(results_root))}",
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
            except Exception as exc:  # noqa: BLE001 - aggregate worker failures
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
    manifest = _read_manifest(results_root)
    manifest_by_load: dict[str, tuple[ManifestEntry, ...]] = {}
    for load_label, grouped in ((label, group) for label, group in results_by_load.items()):
        if grouped:
            load = grouped[0].load
            manifest_by_load[load_label] = tuple(
                entry for entry in manifest if _load_matches(entry, load, load_label)
            )
    merge_failures = 0

    for load_label in sorted(results_by_load, key=_load_output_sort_key):
        if load_label in failed_loads:
            continue
        try:
            _write_load_outputs(
                per_load_output_dir,
                results_by_load[load_label],
                manifest_by_load,
                results_root,
            )
        except Exception as exc:  # noqa: BLE001 - report merge failures uniformly
            merge_failures += 1
            message = str(exc).replace("\n", " ")
            task = sorted(
                (candidate for candidate in tasks if candidate.load_label == load_label),
                key=lambda candidate: candidate.bm,
            )[0]
            print(
                f"[data-task] {_task_label(task)} status=failed phase=merge error={shlex.quote(message)}",
                flush=True,
            )

    failures = len(failed_tasks) + merge_failures
    if failures:
        print(
            f"[data-summary] status=failed tasks={failures} loads={len(failed_loads) + merge_failures}",
            flush=True,
        )
        return 1
    if layout == LAYOUT_UNIFIED:
        _write_across_load_summary(output_dir, results_by_load)
    print(
        f"[data-summary] status=done tasks={len(tasks)} loads={len(results_by_load)} "
        f"output={shlex.quote(str(output_dir))}",
        flush=True,
    )
    return 0


def build_parser() -> argparse.ArgumentParser:
    parser = argparse.ArgumentParser(description="Process traffic-matrix summary data into per-load CSV files.")
    parser.add_argument("--results-root", type=Path, required=True)
    parser.add_argument("--output-dir", type=Path, required=True)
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
            args.bm,
            args.test_name,
            args.parallel,
            args.layout,
        )
    except Exception as exc:  # noqa: BLE001 - CLI returns a stable non-zero status
        message = str(exc).replace("\n", " ")
        print(f"[data-summary] status=failed error={shlex.quote(message)}", flush=True)
        return 2


if __name__ == "__main__":
    raise SystemExit(main())
