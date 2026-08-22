#!/usr/bin/env python3
"""Helpers for plotting the three-factor PCAP ablation cube.

The eight ablation BMs are the vertices of a cube.  Each factor plot fixes the
other two factors and compares the two BMs that differ only in the selected
factor.  This module deliberately operates on already collected summary rows;
it never discovers run directories or reads result files.
"""

from __future__ import annotations

from pathlib import Path
from typing import Callable, Mapping, Sequence


FACTORS = ("spill", "bandwidth-aware", "proactive")
FACTOR_NAMES = FACTORS
CONTEXT_BITS = ("00", "01", "10", "11")

# The DT variants are the one-factor changes from 000.  The BBM variants are
# the corresponding one-factor changes from 111.
BM_FACTOR: dict[str, tuple[bool, bool, bool]] = {
    "dt": (False, False, False),
    "dt-spill": (True, False, False),
    "dt-bandwidth-aware": (False, True, False),
    "dt-proactive": (False, False, True),
    "bbm": (True, True, True),
    "bbm-reactive": (True, True, False),
    "bbm-pushout": (False, True, True),
    "bbm-bandwidth-agnostic": (True, False, True),
}


def validate_factor_cube(
    bm_factor: Mapping[str, Sequence[bool | int]] = BM_FACTOR,
) -> None:
    """Validate that *bm_factor* contains every vertex of the 2^3 cube.

    A ``ValueError`` identifies malformed dimensions, duplicate vertices, or
    missing vertices so an incomplete ablation run cannot silently produce
    misleading pair plots.
    """

    expected_vertices = {(False, False, False), (False, False, True),
                          (False, True, False), (False, True, True),
                          (True, False, False), (True, False, True),
                          (True, True, False), (True, True, True)}
    actual_vertices: dict[tuple[bool, bool, bool], str] = {}
    for bm, factors in bm_factor.items():
        if len(factors) != len(FACTORS):
            raise ValueError(
                f"BM {bm!r} must define exactly {len(FACTORS)} factors"
            )
        normalized = tuple(bool(value) for value in factors)
        if any(value not in (False, True) for value in factors):
            raise ValueError(f"BM {bm!r} has non-boolean factor values: {factors!r}")
        if normalized in actual_vertices:
            other_bm = actual_vertices[normalized]
            raise ValueError(
                f"duplicate factor vertex {normalized!r}: {other_bm!r} and {bm!r}"
            )
        actual_vertices[normalized] = bm

    missing = sorted(expected_vertices - set(actual_vertices))
    extra = sorted(set(actual_vertices) - expected_vertices)
    if missing or extra or len(actual_vertices) != len(expected_vertices):
        details = []
        if missing:
            details.append(f"missing={missing}")
        if extra:
            details.append(f"extra={extra}")
        raise ValueError(
            "ablation BM factor mapping is not a complete 2^3 cube ("
            + ", ".join(details) + ")"
        )


def validate_bm_factor_cube(
    bm_factor: Mapping[str, Sequence[bool | int]] = BM_FACTOR,
) -> None:
    """Backward-compatible descriptive alias for :func:`validate_factor_cube`."""

    validate_factor_cube(bm_factor)


def _normalized_mapping(
    bm_factor: Mapping[str, Sequence[bool | int]],
) -> dict[str, tuple[bool, bool, bool]]:
    validate_factor_cube(bm_factor)
    return {bm: tuple(bool(value) for value in factors) for bm, factors in bm_factor.items()}


def pair_label(pair: tuple[str, str]) -> str:
    """Return the output-directory label for an off/on BM pair."""

    return f"{pair[0]}-vs-{pair[1]}"


def auto_pair_bms(
    factor: str,
    bm_factor: Mapping[str, Sequence[bool | int]] = BM_FACTOR,
) -> dict[str, tuple[str, str]]:
    """Return ``context -> (factor_off_bm, factor_on_bm)`` for *factor*."""

    if factor not in FACTORS:
        raise ValueError(f"unknown ablation factor: {factor!r}; expected one of {FACTORS}")
    mapping = _normalized_mapping(bm_factor)
    factor_index = FACTORS.index(factor)
    context_indices = [index for index in range(len(FACTORS)) if index != factor_index]
    pairs: dict[str, tuple[str, str]] = {}
    for context in CONTEXT_BITS:
        context_values = tuple(bit == "1" for bit in context)
        matches = []
        for bm, values in mapping.items():
            if all(
                values[index] == context_values[position]
                for position, index in enumerate(context_indices)
            ):
                matches.append((values[factor_index], bm))
        off = [bm for value, bm in matches if not value]
        on = [bm for value, bm in matches if value]
        if len(off) != 1 or len(on) != 1:
            raise ValueError(
                f"factor {factor!r} context {context!r} does not have one off/on BM: {matches!r}"
            )
        pairs[context] = (off[0], on[0])
    return pairs


def pair_bms_for_factor(
    factor: str,
    bm_factor: Mapping[str, Sequence[bool | int]] = BM_FACTOR,
) -> dict[str, tuple[str, str]]:
    """Alias for :func:`auto_pair_bms` used by callers that prefer explicit naming."""

    return auto_pair_bms(factor, bm_factor)


def build_factor_pairs(
    bm_factor: Mapping[str, Sequence[bool | int]] = BM_FACTOR,
) -> dict[str, dict[str, tuple[str, str]]]:
    """Build all four automatic pairs for each of the three factors."""

    return {factor: auto_pair_bms(factor, bm_factor) for factor in FACTORS}


def rows_for_pair(
    rows: Sequence[Mapping[str, object]],
    pair: tuple[str, str],
) -> list[Mapping[str, object]]:
    """Filter collected rows to the two BMs in *pair*, preserving row order."""

    selected = set(pair)
    return [row for row in rows if row.get("bm") in selected]


def write_ablation_group_plots(
    rows: Sequence[Mapping[str, object]],
    output_dir: Path,
    plot_specs: Sequence[Mapping[str, str]] | None = None,
    plot_metric: Callable[..., object] | None = None,
    bm_factor: Mapping[str, Sequence[bool | int]] = BM_FACTOR,
) -> list[Path]:
    """Write per-factor/per-pair copies of the existing summary plots.

    ``plot_metric`` is injected by the summary script so its established style,
    metric conversion, and PDF sidecar behavior are reused.  The helper only
    filters *rows* and never calls a collector or opens a result file.
    """

    if plot_specs is None or plot_metric is None:
        from plot_pcap_trace_drop_summary import SUMMARY_PLOTS, plot_metric as summary_plot_metric

        if plot_specs is None:
            plot_specs = SUMMARY_PLOTS
        if plot_metric is None:
            plot_metric = summary_plot_metric

    pairs_by_factor = build_factor_pairs(bm_factor)
    available_bms = {str(row.get("bm")) for row in rows}
    expected_bms = set(bm_factor)
    missing_bms = sorted(expected_bms - available_bms)
    if missing_bms:
        raise ValueError(
            "ablation group plots require a complete 2^3 row cube; "
            f"missing BM rows: {', '.join(missing_bms)}"
        )

    written: list[Path] = []
    groups_dir = output_dir.parent / "ablation-groups"
    for factor, pairs_by_context in pairs_by_factor.items():
        for pair in pairs_by_context.values():
            pair_rows = rows_for_pair(rows, pair)
            pair_dir = groups_dir / factor / pair_label(pair)
            for spec in plot_specs:
                output_png = pair_dir / str(spec["output_png"])
                plot_metric(
                    pair_rows,
                    str(spec["metric"]),
                    output_png,
                    str(spec["title"]),
                    str(spec["ylabel"]),
                )
                written.append(output_png)
    return written


write_group_plots = write_ablation_group_plots


validate_factor_cube()

