"""Select plotting rows from the backbone tools' across-load BM summaries."""

from __future__ import annotations

import csv
import math
from dataclasses import dataclass
from pathlib import Path
from typing import Iterable


# The paper data and the default simulation runners use different directory names.
_WORKLOAD_DIRS = {
    "sndlib": ("sndlib-traffic-matrix", "traffic-matrix"),
    "mawi-trace": ("mawi-trace", "pcap-trace"),
}
_BM_TABLE = "data/summary/across-load/bm-summary.csv"


class DataValidationError(ValueError):
    """A requested plot cannot be constructed from the supplied summaries."""


def summary_path(data_dir: Path | str, workload: str) -> Path:
    """Accept an explicit per-workload selection or one native simulation scenario."""
    if workload not in _WORKLOAD_DIRS:
        raise DataValidationError(f"unknown backbone workload {workload!r}")
    root = Path(data_dir).expanduser()
    selected = root / workload / _BM_TABLE
    if selected.is_file():
        return selected

    base = root / "star-sim-backbone"
    candidates = [
        path
        for name in _WORKLOAD_DIRS[workload]
        for path in (base / name).glob(f"*/*/{_BM_TABLE}")
        if path.is_file()
    ]
    if len(candidates) != 1:
        raise DataValidationError(
            f"Expected one {workload} bm-summary.csv under {base}, found {len(candidates)}. "
            f"Select one scenario by placing its table at {selected}."
        )
    return candidates[0]


def as_finite_float(value: object, field: str, source: Path) -> float:
    try:
        number = float(value)
    except (TypeError, ValueError) as error:
        raise DataValidationError(f"{source}: field {field!r} is not numeric: {value!r}") from error
    if not math.isfinite(number):
        raise DataValidationError(f"{source}: field {field!r} is nonfinite: {value!r}")
    return number


@dataclass(frozen=True)
class SummaryRow:
    source: Path
    line: int
    fields: dict[str, str]

    def number(self, field: str) -> float:
        return as_finite_float(self.fields.get(field), field, self.source)

    def percent(self, field: str) -> float:
        """Display a fraction published by the tool as a percentage."""
        value = self.number(field)
        if not 0 <= value <= 1:
            raise DataValidationError(f"{self.source}:{self.line}: {field} outside [0, 1]")
        if field == "drop_rate" and "tx_packets" in self.fields and self.number("tx_packets") <= 0:
            raise DataValidationError(f"{self.source}:{self.line}: nonpositive tx_packets")
        return 100.0 * value

    def by_load_path(self, filename: str) -> Path:
        label = self.fields.get("load_label", "").strip()
        if not label or Path(label).name != label or label in (".", ".."):
            raise DataValidationError(f"{self.source}:{self.line}: invalid load_label {label!r}")
        return self.source.parent.parent / "by-load" / label / filename


def load_summary(
    data_dir: Path | str,
    workload: str,
    methods: Iterable[str],
    *,
    loads: Iterable[float] | None = None,
    required: Iterable[str] = (),
    optional: Iterable[str] = (),
) -> dict[tuple[str, float], SummaryRow]:
    """Select one OK row per requested BM/load, with a common load grid.

    An optional series may be completely absent, but a partially recorded series
    would be misleading in a comparison and is rejected.
    """
    source = summary_path(data_dir, workload)
    methods = set(methods)
    optional = set(optional)
    requested = None if loads is None else set(loads)
    if not methods or (requested is not None and not requested):
        raise DataValidationError("select at least one method and load")
    selected = {}
    try:
        with source.open(newline="", encoding="utf-8-sig") as stream:
            reader = csv.DictReader(stream, strict=True)
            header = reader.fieldnames or []
            load_field = "load_percent" if "load_percent" in header else "load"
            missing = {"bm", "status", load_field, *required}.difference(header)
            if missing or len(header) != len(set(header)):
                raise DataValidationError(
                    f"{source}: missing columns {sorted(missing)} or duplicate header"
                )
            for fields in reader:
                bm = (fields.get("bm") or "").strip()
                if bm not in methods and bm not in optional:
                    continue
                row = SummaryRow(source, reader.line_num, fields)
                load = row.number(load_field)
                if requested is not None and load not in requested:
                    continue
                location = f"{source}:{row.line}: {bm} at {load:g}%"
                if load < 0 or None in fields or None in fields.values():
                    raise DataValidationError(f"{location}: invalid load or row length")
                if fields["status"].strip() != "OK":
                    raise DataValidationError(f"{location}: status={fields['status']!r}")
                if (bm, load) in selected:
                    raise DataValidationError(f"{location}: duplicate summary row")
                selected[bm, load] = row
    except (OSError, UnicodeError, csv.Error) as error:
        raise DataValidationError(f"cannot read summary {source}: {error}") from error

    grid = requested if requested is not None else {load for _, load in selected}
    if not grid:
        raise DataValidationError(f"{source}: no rows for {sorted(methods)}")
    for bm in sorted(methods | {name for name, _ in selected}):
        missing_loads = grid - {load for name, load in selected if name == bm}
        if missing_loads:
            raise DataValidationError(f"{source}: {bm} missing loads {sorted(missing_loads)}")
    return selected
