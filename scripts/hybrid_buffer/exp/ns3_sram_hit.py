"""Select Themis hit rates from the backbone BM and per-load VOQ summaries."""

from __future__ import annotations

import csv
import math
from dataclasses import dataclass
from pathlib import Path
from typing import Mapping, Sequence

from scripts.hybrid_buffer.exp.backbone.summary import DataValidationError, SummaryRow, load_summary
from scripts.hybrid_buffer.tools.voq_hit_rate_summary import (
    DRAM,
    SRAM,
    PortHitObservation,
    PortHitSummary,
    read_port_hit_summary,
)


@dataclass(frozen=True)
class HitObservation:
    workload: str
    method_key: str
    source_method: str
    load_percent: float
    overall_hit_percent: float
    worst_port_hit_percent: float
    active_port_count: int
    zero_dequeue_port_count: int
    sram_unique_dequeue_pkts: int
    dram_unique_dequeue_pkts: int
    source_summary: str
    summary_row: int
    source_port_summary: str
    source_voq_count: int
    ports: tuple[PortHitObservation, ...]

    @property
    def average_hit_percent(self) -> float:
        """Figure 26 labels the overall rate as Average."""
        return self.overall_hit_percent


def _check_counts(row: SummaryRow, path: Path, ports: PortHitSummary) -> None:
    """Catch stale or partial per-load tables before comparing their rates."""
    for key in (SRAM, DRAM, "observed_voq_count"):
        if key not in row.fields:
            continue
        value = row.fields[key]
        if not value.isdecimal() or int(value) != getattr(ports, key):
            raise DataValidationError(f"{path}: {key} does not match {row.source}:{row.line}")


def load_hit_rates(
    data_dir: Path | str,
    *,
    workloads: Sequence[str],
    method_sources: Mapping[str, str],
    loads: Sequence[float],
) -> tuple[HitObservation, ...]:
    """Map plot series to BM names and request their port metrics from tools."""
    if not workloads or len(set(workloads)) != len(workloads):
        raise DataValidationError("workloads must be nonempty and unique")
    if not method_sources or len(set(method_sources.values())) != len(method_sources):
        raise DataValidationError("method_sources must contain unique BM names")
    if not loads or len(set(loads)) != len(loads):
        raise DataValidationError("loads must be nonempty and unique")
    if any(not math.isfinite(load) or not 0 < load <= 100 for load in loads):
        raise DataValidationError("loads must be finite values in (0, 100]")

    observations = []
    for workload in workloads:
        rows = load_summary(
            data_dir, workload, method_sources.values(), loads=loads,
            required=("load_label", "sram_hit_rate", "hit_rate_status"),
        )
        for method, bm in method_sources.items():
            for load in loads:
                row = rows[bm, load]
                status = row.fields["hit_rate_status"].strip().lower()
                if status != "ok":
                    raise DataValidationError(
                        f"{row.source}:{row.line}: {bm} at {load}% has hit_rate_status {status!r}"
                    )
                overall = row.percent("sram_hit_rate")
                path = row.by_load_path("voq-hit-rate-summary.csv")
                try:
                    ports = read_port_hit_summary(path, bm)
                except (OSError, ValueError, csv.Error) as error:
                    raise DataValidationError(f"{bm} at {load}% in {path}: {error}") from error
                _check_counts(row, path, ports)
                observations.append(HitObservation(
                    workload=workload,
                    method_key=method,
                    source_method=bm,
                    load_percent=load,
                    overall_hit_percent=overall,
                    worst_port_hit_percent=100.0 * ports.worst_port_hit_rate,
                    active_port_count=ports.active_port_count,
                    zero_dequeue_port_count=ports.zero_dequeue_port_count,
                    sram_unique_dequeue_pkts=ports.sram_unique_dequeue_pkts,
                    dram_unique_dequeue_pkts=ports.dram_unique_dequeue_pkts,
                    source_summary=str(row.source),
                    summary_row=row.line,
                    source_port_summary=str(path),
                    source_voq_count=ports.observed_voq_count,
                    ports=ports.ports,
                ))
    return tuple(observations)
