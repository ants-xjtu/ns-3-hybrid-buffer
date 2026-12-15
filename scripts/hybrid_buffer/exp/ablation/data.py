"""Load Figure 17 packet loss from precomputed backbone summaries."""

from __future__ import annotations

import math
from dataclasses import dataclass
from pathlib import Path
from typing import Mapping, Sequence

from scripts.hybrid_buffer.exp.backbone.summary import (
    DataValidationError,
    SummaryRow,
    as_finite_float,
    load_summary,
)

from . import config


@dataclass(frozen=True)
class Panel:
    """Four packet-loss measurements and their sources at one load.

    ``conditions`` records the fixed workload parameters and includes
    ``method_keys`` and ``method_labels`` in the same order as ``values`` and
    ``sources``.  Keeping the source paths beside each value makes optional
    provenance output auditable without requiring a summary cache.
    """

    key: str
    ylabel: str
    conditions: Mapping[str, object]
    values: tuple[float, ...]
    sources: tuple[Mapping[str, str], ...]

    def __post_init__(self) -> None:
        if len(self.values) != len(self.sources):
            raise DataValidationError(
                "panel {!r} has {} values but {} source records".format(
                    self.key,
                    len(self.values),
                    len(self.sources),
                )
            )
        method_keys = tuple(self.conditions.get("method_keys", ()))
        if method_keys and len(method_keys) != len(self.values):
            raise DataValidationError(
                "panel {!r} has {} method keys but {} values".format(
                    self.key,
                    len(method_keys),
                    len(self.values),
                )
            )
        if not self.values or any(
            not isinstance(value, (int, float))
            or not math.isfinite(float(value))
            or float(value) < 0
            for value in self.values
        ):
            raise DataValidationError(
                "panel {!r} contains a nonfinite or negative value".format(self.key)
            )


@dataclass(frozen=True)
class SweepPanel:
    """A four-method ablation panel across one workload parameter.

    ``values`` and ``sources`` are both shaped ``(case, method)``.  The
    method axis follows :data:`config.METHOD_ORDER` and the case axis follows
    the offered loads in ``x_values``.
    """

    key: str
    ylabel: str
    xlabel: str
    x_values: tuple[float | int, ...]
    conditions: Mapping[str, object]
    values: tuple[tuple[float, ...], ...]
    sources: tuple[tuple[Mapping[str, str], ...], ...]

    def __post_init__(self) -> None:
        if not self.x_values:
            raise DataValidationError("sweep panel {!r} has no x values".format(self.key))
        if len(self.values) != len(self.x_values):
            raise DataValidationError(
                "sweep panel {!r} has {} value rows for {} x values".format(
                    self.key,
                    len(self.values),
                    len(self.x_values),
                )
            )
        if len(self.sources) != len(self.values):
            raise DataValidationError(
                "sweep panel {!r} has {} source rows for {} value rows".format(
                    self.key,
                    len(self.sources),
                    len(self.values),
                )
            )
        method_keys = tuple(self.conditions.get("method_keys", ()))
        method_count = len(method_keys) or len(config.METHOD_ORDER)
        if method_count != len(config.METHOD_ORDER):
            raise DataValidationError(
                "sweep panel {!r} has {} methods; expected {}".format(
                    self.key,
                    method_count,
                    len(config.METHOD_ORDER),
                )
            )
        for row_index, (values, sources) in enumerate(zip(self.values, self.sources)):
            if len(values) != method_count or len(sources) != method_count:
                raise DataValidationError(
                    "sweep panel {!r} row {} has {} values and {} sources; expected {}".format(
                        self.key,
                        row_index,
                        len(values),
                        len(sources),
                        method_count,
                    )
                )
            if any(
                not isinstance(value, (int, float))
                or not math.isfinite(float(value))
                or float(value) < 0
                for value in values
            ):
                raise DataValidationError(
                    "sweep panel {!r} row {} contains a nonfinite or negative value".format(
                        self.key,
                        row_index,
                    )
                )


def _validate_load(load: float) -> float:
    parsed = as_finite_float(load, "load", Path("<argument>"))
    if parsed < 0:
        raise DataValidationError("load must be nonnegative")
    return parsed


def _validate_loads(loads: Sequence[float]) -> tuple[float, ...]:
    try:
        values = tuple(_validate_load(value) for value in loads)
    except TypeError as error:
        raise DataValidationError("loads must be a nonempty sequence of finite nonnegative values") from error
    if not values or len(set(values)) != len(values):
        raise DataValidationError("loads must be a nonempty sequence of unique finite values")
    return values


def _percent_label(value: float) -> str:
    return "{:g}".format(value)


def _backbone_source(row: SummaryRow) -> Mapping[str, str]:
    fields = row.fields
    return {
        "summary": str(row.source),
        "summary_row": str(row.line),
        "bm": fields.get("bm", ""),
        "load": fields.get("load_percent", fields.get("load", "")),
        "drop_rate": fields.get("drop_rate", ""),
    }


def _conditions(workload: str, load: float | tuple[float, ...]) -> dict[str, object]:
    return {
        "workload": workload,
        "metric": "packet_loss_percent",
        "load_percent": load,
        "method_keys": config.METHOD_ORDER,
        "method_labels": tuple(label for _, label in config.METHOD_SPECS),
        "addition_order": ("Parallel", "Proactive", "Efficiency"),
    }


def _backbone_panel(
    data_root: Path,
    workload: str,
    load: float,
) -> Panel:
    rows = load_summary(
        data_root,
        workload,
        config.METHOD_ORDER,
        loads=(load,),
        required=("drop_rate",),
    )
    workload_slug = "mawi" if workload == "mawi-trace" else workload
    return Panel(
        key="ablation-{}-load{}-packet-loss".format(workload_slug, _percent_label(load)),
        ylabel="Packet loss (%)",
        conditions=_conditions(workload, load),
        values=tuple(rows[(method, load)].percent("drop_rate") for method in config.METHOD_ORDER),
        sources=tuple(_backbone_source(rows[(method, load)]) for method in config.METHOD_ORDER),
    )


def _backbone_sweep_panel(
    data_root: Path,
    workload: str,
    loads: tuple[float, ...],
) -> SweepPanel:
    summary_rows = load_summary(
        data_root,
        workload,
        config.METHOD_ORDER,
        loads=loads,
        required=("drop_rate",),
    )
    workload_slug = "mawi" if workload == "mawi-trace" else workload
    return SweepPanel(
        key="ablation-{}-packet-loss".format(workload_slug),
        ylabel="Packet loss (%)",
        xlabel="Load (%)",
        x_values=loads,
        conditions=_conditions(workload, loads),
        values=tuple(
            tuple(summary_rows[(method, load)].percent("drop_rate")
                  for method in config.METHOD_ORDER)
            for load in loads
        ),
        sources=tuple(
            tuple(_backbone_source(summary_rows[(method, load)])
                  for method in config.METHOD_ORDER)
            for load in loads
        ),
    )


def load_panels(
    data_dir: Path | str = config.DEFAULT_DATA_DIR,
    *,
    load: float = config.DEFAULT_LOAD,
) -> tuple[Panel, ...]:
    """Load SNDlib and MAWI packet loss at one offered load."""
    data_root = Path(data_dir).expanduser()
    parsed_load = _validate_load(load)
    return tuple(
        _backbone_panel(data_root, workload, parsed_load)
        for workload in config.BACKBONE_WORKLOADS
    )


def load_sweep_panels(
    data_dir: Path | str = config.DEFAULT_DATA_DIR,
    *,
    loads: Sequence[float] = config.DEFAULT_LOADS,
) -> tuple[SweepPanel, ...]:
    """Load the two Figure 17 backbone panels from summary tables."""
    data_root = Path(data_dir).expanduser()
    parsed_loads = _validate_loads(loads)
    return tuple(
        _backbone_sweep_panel(data_root, workload, parsed_loads)
        for workload in config.BACKBONE_WORKLOADS
    )


__all__ = [
    "DataValidationError",
    "Panel",
    "SweepPanel",
    "load_panels",
    "load_sweep_panels",
]
