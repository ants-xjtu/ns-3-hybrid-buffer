"""Read per-run switch loss rates from the shared AI workload summary."""

from __future__ import annotations

from dataclasses import dataclass
from pathlib import Path

from scripts.hybrid_buffer.exp.ns3_ai import DataValidationError, load_workload_row

__all__ = ["DataValidationError", "LossObservation", "load_loss_observation"]


@dataclass(frozen=True)
class LossObservation:
    group_size: int
    message_size_mb: int
    method_key: str
    source_method: str
    average_loss_percent: float
    worst_loss_percent: float
    source_summary: str
    summary_row: int


def load_loss_observation(
    data_dir: Path,
    topology: str,
    group_size: int,
    message_size_mb: int,
    method_key: str,
    source_method: str,
) -> LossObservation:
    row = load_workload_row(data_dir, topology, group_size, message_size_mb, source_method)
    return LossObservation(
        group_size, message_size_mb, method_key, source_method,
        100.0 * row.avg_switch_loss_rate, 100.0 * row.worst_switch_loss_rate,
        str(row.source), row.line,
    )
