"""Read cumulative VOQ departure counters and compute packet-weighted hit rates."""

from __future__ import annotations

import csv
import math
import re
from dataclasses import dataclass
from pathlib import Path
from typing import Any, Iterable, Iterator, Mapping


SRAM = "sram_unique_dequeue_pkts"
DRAM = "dram_unique_dequeue_pkts"
SUMMARY_FIELDS = (
    SRAM, DRAM, "sram_hit_rate", "hit_rate_status", "observed_voq_count",
    "total_buffered_pkts",
)
VOQ_FIELDS = (
    "port", "priority", "voq_id", "last_time", SRAM, DRAM,
    "total_buffered_pkts", "sram_hit_rate", "hit_rate_status",
)
_SPLIT_SUFFIX = re.compile(r"-port-\d+-priority-\d+$")
_IDENTITY = ("time", "port", "priority")
_PROBABILITY = "sram_unique_dequeue_prob"
_STRICT_FIELDS = (*_IDENTITY, "vod_id", SRAM, DRAM, _PROBABILITY)


@dataclass(frozen=True)
class PortHitObservation:
    """Final dequeue counters and hit rate for one output port."""

    port: int
    sram_unique_dequeue_pkts: int
    dram_unique_dequeue_pkts: int
    sram_hit_rate: float | None


@dataclass(frozen=True)
class PortHitSummary:
    """Port-level reduction of one by-load VOQ summary CSV."""

    worst_port_hit_rate: float
    ports: tuple[PortHitObservation, ...]
    active_port_count: int
    zero_dequeue_port_count: int
    observed_voq_count: int
    sram_unique_dequeue_pkts: int
    dram_unique_dequeue_pkts: int


def _counter_value(source: Mapping[str, Any], name: str) -> int | None:
    value = source.get(name)
    if value is None or not value.strip():
        return None
    result = int(value)
    if result < 0:
        raise ValueError(f"negative {name}: {value}")
    return result


def iter_voq_counter_events(
    path: Path, *, strict: bool = False,
) -> Iterator[tuple[int, dict[str, Any]]]:
    """Stream numeric counters without choosing a VOQ key or hit-rate formula.

    Older traces may lack counters. Strict readers need a complete native row,
    including the simulator's vod_id and logged probability for auditing.
    """
    with path.open(newline="", encoding="utf-8-sig") as stream:
        reader = csv.DictReader(stream)
        fields = reader.fieldnames or []
        if strict and (len(set(fields)) != len(fields) or not set(_STRICT_FIELDS) <= set(fields)):
            raise ValueError(f"{path}: missing or duplicate required CSV columns")
        if not set(_IDENTITY) <= set(fields):
            raise ValueError(f"missing VOQ identity/time columns in {path}")
        for row_number, row in enumerate(reader, 2):
            try:
                if strict and (None in row or None in row.values()):
                    raise ValueError("incorrect column count")
                timestamp = float(row["time"])
                if not math.isfinite(timestamp) or (strict and timestamp < 0):
                    raise ValueError("invalid timestamp")
                row["time"] = timestamp
                row["port"] = int(row["port"])
                row["priority"] = int(row["priority"])
                sram, dram = _counter_value(row, SRAM), _counter_value(row, DRAM)
                row[SRAM], row[DRAM] = sram, dram
                if strict:
                    if row["port"] < 0 or row["priority"] < 0:
                        raise ValueError("port and priority must be nonnegative")
                    row["vod_id"] = _counter_value(row, "vod_id")
                    if row["vod_id"] is None or sram is None or dram is None:
                        raise ValueError("missing VOQ id or dequeue counters")
                    probability = float(row[_PROBABILITY])
                    # Before the first departure the simulator logs either zero or NaN.
                    valid = (0 <= probability <= 1 if sram + dram
                             else math.isnan(probability) or probability == 0)
                    if not valid:
                        raise ValueError("invalid logged SRAM probability")
                    row[_PROBABILITY] = probability
            except (TypeError, ValueError) as error:
                raise ValueError(f"{path}:{row_number}: {error}") from error
            yield row_number, row


def _sources(run_dir: Path, test_name: str | None) -> list[Path]:
    # Prefer the unsplit stream; reading its per-VOQ copies too would duplicate data.
    directories = (run_dir / "stats", run_dir)
    if test_name:
        for directory in directories:
            path = directory / f"voq-stats-{test_name}.csv"
            if path.is_file():
                return [path]
        for directory in directories:
            paths = sorted(directory.glob(f"voq-stats-{test_name}-port-*-priority-*.csv"))
            if paths:
                return paths
        return []

    for directory in directories:
        paths = sorted(directory.glob("voq-stats-*.csv"))
        unsplit = [path for path in paths if not _SPLIT_SUFFIX.search(path.stem)]
        if len(unsplit) > 1:
            raise ValueError(f"ambiguous VOQ statistics in {directory}; specify --test-name")
        if unsplit:
            return unsplit
        if paths:
            names = {_SPLIT_SUFFIX.sub("", path.stem) for path in paths}
            if len(names) > 1:
                raise ValueError(f"ambiguous split VOQ statistics in {directory}")
            return paths
    return []


def _rate(sram: int, dram: int, bm: str) -> tuple[float, str]:
    if bm.lower().startswith("themis"):
        if dram > sram:
            return math.nan, "invalid"
        if sram == 0:
            return math.nan, "no_dequeues"
        return 1.0 - dram / sram, "ok"
    total = sram + dram
    return (sram / total, "ok") if total else (math.nan, "no_dequeues")


def worst_port_sram_hit_rate(rows: Iterable[dict[str, Any]], bm: str) -> float:
    """Combine final VOQ counters across priorities and epochs before taking the minimum."""
    totals: dict[int, list[int]] = {}
    for row in rows:
        if row["port"] < 0 or row["hit_rate_status"] not in ("ok", "no_dequeues"):
            return math.nan
        counters = totals.setdefault(row["port"], [0, 0])
        counters[0] += row[SRAM]
        counters[1] += row[DRAM]
    return min((_rate(sram, dram, bm)[0] for sram, dram in totals.values() if sram or dram),
               default=math.nan)


def read_voq_hit_rates(
    run_dir: Path, test_name: str | None, bm: str
) -> list[dict[str, Any]]:
    """Keep the latest event per observed VOQ, without loading the event stream in memory.

    Unobserved idle VOQs cannot be enumerated from this event-based trace. Missing
    counters are kept blank, never interpreted as zero. Recompute from counters
    instead of trusting the rounded (or older-formula) probability column.
    """
    latest: dict[tuple[int, int], dict[str, Any]] = {}
    for path in _sources(run_dir, test_name):
        for _, event in iter_voq_counter_events(path):
            time = event["time"]
            key = (event["port"], event["priority"])
            if key in latest and time < latest[key]["last_time"]:
                continue
            sram = event[SRAM] if event[SRAM] is not None else ""
            dram = event[DRAM] if event[DRAM] is not None else ""
            buffered = _counter_value(event, "total_buffered_pkts")
            if buffered is None:
                buffered = ""
            if sram == "" or dram == "":
                rate, status = math.nan, "missing_columns"
            else:
                rate, status = _rate(sram, dram, bm)
                if status == "ok" and (buffered == "" or buffered > 0):
                    status = "incomplete"
            latest[key] = {
                "port": key[0], "priority": key[1],
                "voq_id": event.get("voq_id", event.get("vod_id", "")),
                "last_time": time, SRAM: sram, DRAM: dram,
                "total_buffered_pkts": buffered,
                "sram_hit_rate": rate, "hit_rate_status": status,
            }
    return [latest[key] for key in sorted(latest)]


def summarize_hit_rates(rows: Iterable[dict[str, Any]], bm: str) -> dict[str, Any]:
    """Sum departure counts before division; never average per-VOQ percentages."""
    rows = list(rows)
    result: dict[str, Any] = {
        SRAM: "", DRAM: "", "sram_hit_rate": math.nan,
        "hit_rate_status": "missing", "observed_voq_count": len(rows),
        "total_buffered_pkts": "",
    }
    if not rows:
        return result
    if any(row.get(SRAM, "") == "" or row.get(DRAM, "") == "" for row in rows):
        result["hit_rate_status"] = "missing_columns"
        return result
    sram = sum(row[SRAM] for row in rows)
    dram = sum(row[DRAM] for row in rows)
    rate, status = _rate(sram, dram, bm)
    buffered = (
        "" if any(row.get("total_buffered_pkts", "") == "" for row in rows)
        else sum(row["total_buffered_pkts"] for row in rows)
    )
    if any(row.get("hit_rate_status") == "invalid" for row in rows):
        rate, status = math.nan, "invalid"
    elif status == "ok" and (
        buffered == "" or buffered > 0
        or any(row.get("hit_rate_status") == "incomplete" for row in rows)
    ):
        status = "incomplete"
    result.update({SRAM: sram, DRAM: dram, "sram_hit_rate": rate,
                   "hit_rate_status": status, "total_buffered_pkts": buffered})
    return result


def read_port_hit_summary(path: Path, bm: str) -> PortHitSummary:
    """Read published VOQ rates and combine queues or epochs sharing an output port."""
    by_port: dict[int, list[PortHitObservation]] = {}
    identities: set[tuple[str, int, int]] = set()
    required = {"bm", "epoch_label", "port", "priority", SRAM, DRAM,
                "sram_hit_rate", "hit_rate_status"}
    with path.open(newline="", encoding="utf-8-sig") as stream:
        reader = csv.DictReader(stream, strict=True)
        fields = reader.fieldnames or []
        if len(fields) != len(set(fields)) or not required <= set(fields):
            missing = sorted(required - set(fields))
            raise ValueError(f"{path}: missing or duplicate required columns: {missing}")
        for row in reader:
            if (row.get("bm") or "").strip() != bm:
                continue
            try:
                if None in row or None in row.values():
                    raise ValueError("incorrect column count")
                port, priority, sram, dram = (
                    int(row[key]) for key in ("port", "priority", SRAM, DRAM)
                )
                if min(port, priority, sram, dram) < 0:
                    raise ValueError("negative VOQ identity or count")
                # The single-epoch MAWI summaries have a blank epoch label.
                identity = (row["epoch_label"].strip(), port, priority)
                if identity in identities:
                    raise ValueError(f"duplicate VOQ identity {identity}")
                identities.add(identity)
                status = row["hit_rate_status"].strip()
                if status == "no_dequeues" and sram + dram == 0:
                    rate = None
                elif status == "ok" and sram + dram > 0:
                    rate = float(row["sram_hit_rate"])
                    if not 0 <= rate <= 1:
                        raise ValueError("invalid sram_hit_rate")
                else:
                    raise ValueError(f"invalid hit_rate_status: {status!r}")
                by_port.setdefault(port, []).append(PortHitObservation(port, sram, dram, rate))
            except ValueError as error:
                raise ValueError(f"{path}:{reader.line_num}: {error}") from error
    if not by_port:
        raise ValueError(f"{path}: no rows for bm {bm!r}")

    ports = []
    for port, rows in sorted(by_port.items()):
        if len(rows) == 1:
            ports.append(rows[0])
            continue
        # Multiple priorities or epochs must be weighted by departure count.
        sram = sum(row.sram_unique_dequeue_pkts for row in rows)
        dram = sum(row.dram_unique_dequeue_pkts for row in rows)
        rate, status = _rate(sram, dram, bm)
        if status == "invalid":
            raise ValueError(f"{path}: invalid aggregate hit rate for port {port}")
        ports.append(PortHitObservation(port, sram, dram, rate if status == "ok" else None))
    active = [port.sram_hit_rate for port in ports if port.sram_hit_rate is not None]
    if not active:
        raise ValueError(f"{path}: no port has a positive dequeue count")
    return PortHitSummary(
        worst_port_hit_rate=min(active),
        ports=tuple(ports),
        active_port_count=len(active),
        zero_dequeue_port_count=len(ports) - len(active),
        observed_voq_count=len({(port, priority) for _, port, priority in identities}),
        sram_unique_dequeue_pkts=sum(port.sram_unique_dequeue_pkts for port in ports),
        dram_unique_dequeue_pkts=sum(port.dram_unique_dequeue_pkts for port in ports),
    )
