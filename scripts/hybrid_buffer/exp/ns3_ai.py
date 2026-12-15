"""Read validated AllToAllV observations from the shared AI workload summary."""

from __future__ import annotations

import csv
import math
from collections.abc import Iterable
from dataclasses import dataclass
from pathlib import Path

from scripts.hybrid_buffer.tools.summarize_leaf_spine_ai_workload import (
    WORKLOAD_FIELDS,
    WORKLOAD_SUMMARY,
    normalize_cct,
)


class DataValidationError(ValueError):
    """The requested run is missing, ambiguous or invalid."""


@dataclass(frozen=True)
class CctObservation:
    group_size: int
    message_size_mb: int
    method_key: str
    source_method: str
    average_cct_ms: float
    max_cct_ms: float
    collective_count: int
    source_summary: str
    summary_row: int


@dataclass(frozen=True)
class WorkloadRow:
    source: Path
    line: int
    job_count: int
    avg_jct_ns: float
    max_jct_ns: float
    avg_switch_loss_rate: float
    worst_switch_loss_rate: float


def load_workload_row(
    data_dir: Path, topology: str, group_size: int, message_size_mb: int, source_method: str,
) -> WorkloadRow:
    """Select the exact paper scenario, including its grouping mode and skew."""
    if not topology or Path(topology).name != topology or topology in (".", ".."):
        raise DataValidationError("topology must name one topology directory")
    root = Path(data_dir).expanduser() / "leaf-spine-ai-workload"
    path = root / topology / "summary" / WORKLOAD_SUMMARY
    scenario = f"alltoallv-leaf-balanced{group_size}-skew08-msg{message_size_mb}mb"
    key = (topology, scenario, source_method)
    try:
        with path.open(newline="", encoding="utf-8-sig") as stream:
            reader = csv.DictReader(stream)
            fields = reader.fieldnames or []
            missing = set(WORKLOAD_FIELDS) - set(fields)
            if missing or len(fields) != len(set(fields)):
                raise DataValidationError(f"{path}: missing columns {sorted(missing)} or duplicate header")
            matches = [
                (reader.line_num, row) for row in reader
                if (row["topology"], row["scenario"], row["bm"]) == key
            ]
    except (OSError, UnicodeError, csv.Error) as error:
        raise DataValidationError(f"cannot read AI workload summary {path}: {error}") from error

    if len(matches) != 1:
        raise DataValidationError(f"{path}: expected one row for {key}, found {len(matches)}")
    line, row = matches[0]
    location = f"{path}:{line} ({source_method})"
    if row["status"] != "OK" or None in row or None in row.values():
        raise DataValidationError(f"{location}: incomplete row or invalid status {row['status']!r}")
    try:
        dimensions = int(row["group_size"]), int(row["message_size_mb"])
        result = WorkloadRow(
            path.resolve(), line, int(row["job_count"]),
            float(row["avg_jct_ns"]), float(row["max_jct_ns"]),
            float(row["avg_switch_loss_rate"]), float(row["worst_switch_loss_rate"]),
        )
    except ValueError as error:
        raise DataValidationError(f"{location}: invalid numeric value: {error}") from error
    if dimensions != (group_size, message_size_mb):
        raise DataValidationError(f"{location}: group or message size disagrees with {scenario}")
    if result.job_count <= 0 or not 0 < result.avg_jct_ns <= result.max_jct_ns < math.inf:
        raise DataValidationError(f"{location}: invalid job count or JCT")
    if not 0 <= result.avg_switch_loss_rate <= result.worst_switch_loss_rate <= 1:
        raise DataValidationError(f"{location}: invalid switch loss rates")
    return result


def load_observation(
    data_dir: Path, topology: str, group_size: int, message_size_mb: int,
    method_key: str, source_method: str,
) -> CctObservation:
    row = load_workload_row(data_dir, topology, group_size, message_size_mb, source_method)
    return CctObservation(
        group_size, message_size_mb, method_key, source_method,
        row.avg_jct_ns / 1_000_000, row.max_jct_ns / 1_000_000,
        row.job_count, str(row.source), row.line,
    )


def normalized_cct(
    observations: Iterable[CctObservation], metric: str, baseline: str,
) -> dict[tuple[int, int, str], float]:
    """Select the CCT statistic and reference series for the shared tool."""
    fields = {"normalized-average": "average_cct_ms", "normalized-max": "max_cct_ms"}
    if metric not in fields:
        raise DataValidationError(f"unknown normalized CCT metric {metric!r}")
    measurements = (
        (point.group_size, point.message_size_mb, point.method_key, getattr(point, fields[metric]))
        for point in observations
    )
    try:
        return normalize_cct(measurements, baseline)
    except ValueError as error:
        raise DataValidationError(str(error)) from error
