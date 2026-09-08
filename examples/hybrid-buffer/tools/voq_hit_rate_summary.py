"""Read cumulative VOQ departure counters and compute packet-weighted hit rates."""

from __future__ import annotations

import csv
import math
import re
from pathlib import Path
from typing import Any, Iterable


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


def _counter(row: dict[str, str], name: str) -> int | str:
    value = row.get(name, "")
    if value is None or not value.strip():
        return ""
    result = int(value)
    if result < 0:
        raise ValueError(f"negative {name}: {value}")
    return result


def _rate(sram: int, dram: int, bm: str) -> tuple[float, str]:
    if bm.lower().startswith("themis"):
        if dram > sram:
            return math.nan, "invalid"
        if sram == 0:
            return math.nan, "no_dequeues"
        return 1.0 - dram / sram, "ok"
    total = sram + dram
    return (sram / total, "ok") if total else (math.nan, "no_dequeues")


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
        with path.open(newline="", encoding="utf-8-sig") as stream:
            reader = csv.DictReader(stream)
            if not {"time", "port", "priority"}.issubset(reader.fieldnames or ()):
                raise ValueError(f"missing VOQ identity/time columns in {path}")
            for source in reader:
                time = float(source["time"])
                if not math.isfinite(time):
                    raise ValueError(f"invalid VOQ event time in {path}")
                key = (int(source["port"]), int(source["priority"]))
                if key in latest and time < latest[key]["last_time"]:
                    continue
                sram, dram = _counter(source, SRAM), _counter(source, DRAM)
                buffered = _counter(source, "total_buffered_pkts")
                if sram == "" or dram == "":
                    rate, status = math.nan, "missing_columns"
                else:
                    rate, status = _rate(sram, dram, bm)
                    if status == "ok" and (buffered == "" or buffered > 0):
                        status = "incomplete"
                latest[key] = {
                    "port": key[0], "priority": key[1],
                    "voq_id": source.get("voq_id", source.get("vod_id", "")),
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
