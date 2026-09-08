#!/usr/bin/env python3
"""Helpers for plotting the three-factor ablation cube.

The eight ablation BMs are the vertices of a cube.  Each factor plot fixes the
other two factors and compares the two BMs that differ only in the selected
factor.  Incremental plots traverse all six factor orders from the original
algorithm (000) to the complete algorithm (111).  The legacy area writer is
kept for traffic-matrix callers, while the comparison writer uses all four
incremental BMs as ordinary lines.  This module deliberately operates on
already collected summary rows; it never discovers run directories or reads
result files.
"""

from __future__ import annotations

import itertools
import math
from pathlib import Path
from typing import Callable, Mapping, Sequence


FACTORS = ("spill", "bandwidth-aware", "proactive")
FACTOR_NAMES = FACTORS
FACTOR_SYMBOLS = dict(zip(FACTORS, "ABC", strict=True))
FACTOR_COLORS = {
    "spill": "#F4C2CF",
    "bandwidth-aware": "#F7E7A9",
    "proactive": "#BFE3C0",
}
CONTEXT_BITS = ("00", "01", "10", "11")
LOAD_TICKS = tuple(range(20, 91, 10))
LOAD_XLIM = (18, 92)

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


def factor_orders() -> tuple[tuple[str, str, str], ...]:
    """Return the six deterministic orders in which the factors can be enabled."""

    return tuple(itertools.permutations(FACTORS))


def order_label(order: Sequence[str]) -> str:
    """Return the compact ``ABC``-style label for a factor order."""

    if len(order) != len(FACTORS) or set(order) != set(FACTORS):
        raise ValueError(f"factor order must be a permutation of {FACTORS}: {order!r}")
    return "".join(FACTOR_SYMBOLS[factor] for factor in order)


def order_directory_name(order: Sequence[str]) -> str:
    """Return a directory name containing the concrete factor order."""

    order_label(order)
    return "-".join(order)


def incremental_bm_path(
    order: Sequence[str],
    bm_factor: Mapping[str, Sequence[bool | int]] = BM_FACTOR,
) -> tuple[str, str, str, str]:
    """Return the 000 -> one-factor -> two-factor -> 111 BM path for *order*."""

    order_label(order)
    mapping = _normalized_mapping(bm_factor)
    bm_by_vertex = {values: bm for bm, values in mapping.items()}
    enabled: set[str] = set()
    path = [bm_by_vertex[(False, False, False)]]
    for factor in order:
        enabled.add(factor)
        vertex = tuple(candidate in enabled for candidate in FACTORS)
        path.append(bm_by_vertex[vertex])
    return path[0], path[1], path[2], path[3]


def comparison_bm_path(
    order: Sequence[str],
    bm_factor: Mapping[str, Sequence[bool | int]] = BM_FACTOR,
) -> tuple[str, str, str, str]:
    """Return the four BMs compared for one incremental factor order.

    Every comparison starts at the all-disabled ``dt`` baseline, then follows
    the requested one-factor and two-factor vertices before reaching the
    complete three-factor ``bbm`` algorithm.
    """

    return incremental_bm_path(order, bm_factor)


def build_incremental_paths(
    bm_factor: Mapping[str, Sequence[bool | int]] = BM_FACTOR,
) -> dict[str, tuple[str, str, str, str]]:
    """Return all six ``ABC``-labelled incremental BM paths."""

    return {
        order_label(order): incremental_bm_path(order, bm_factor)
        for order in factor_orders()
    }


def rows_for_pair(
    rows: Sequence[Mapping[str, object]],
    pair: tuple[str, str],
) -> list[Mapping[str, object]]:
    """Filter collected rows to the two BMs in *pair*, preserving row order."""

    selected = set(pair)
    return [row for row in rows if str(row.get("bm", "")).lower() in selected]


def rows_for_bms(
    rows: Sequence[Mapping[str, object]],
    bms: Sequence[str],
) -> list[Mapping[str, object]]:
    """Filter collected rows to the requested BMs, preserving row order."""

    selected = {str(bm).lower() for bm in bms}
    return [row for row in rows if str(row.get("bm", "")).lower() in selected]


def _row_load(row: Mapping[str, object]) -> float | None:
    for key in ("load_percent", "load_value", "load", "gbps"):
        value = row.get(key)
        if value in (None, ""):
            continue
        try:
            return float(value)
        except (TypeError, ValueError):
            continue
    return None


def _series_name(row: Mapping[str, object]) -> str:
    return str(row.get("kind", "")).strip()


def incremental_metric_points(
    rows: Sequence[Mapping[str, object]],
    metric: str,
    order: Sequence[str],
    scale: float = 1.0,
    bm_factor: Mapping[str, Sequence[bool | int]] = BM_FACTOR,
) -> list[dict[str, object]]:
    """Build complete per-load values and signed increments for one factor order.

    A partially populated per-load path raises ``ValueError`` so the chart
    cannot silently omit a module contribution.  A metric absent from every
    path row produces no points, allowing optional metrics to be skipped.
    """

    path = incremental_bm_path(order, bm_factor)
    selected = set(path)
    buckets: dict[tuple[str, float], dict[str, float]] = {}
    for row in rows:
        bm = str(row.get("bm", "")).lower()
        if bm not in selected:
            continue
        load = _row_load(row)
        value = row.get(metric)
        if load is None or value in (None, ""):
            continue
        try:
            scaled_value = float(value) * scale
        except (TypeError, ValueError):
            continue
        if not math.isfinite(scaled_value):
            continue
        bucket = buckets.setdefault((_series_name(row), load), {})
        if bm in bucket:
            raise ValueError(
                f"duplicate ablation row for series={_series_name(row)!r}, "
                f"load={load:g}, bm={bm!r}, metric={metric!r}"
            )
        bucket[bm] = scaled_value

    points: list[dict[str, object]] = []
    for (series, load), values_by_bm in sorted(buckets.items()):
        missing = [bm for bm in path if bm not in values_by_bm]
        if missing:
            raise ValueError(
                f"incomplete ablation path for series={series!r}, load={load:g}, "
                f"metric={metric!r}; missing BM rows: {', '.join(missing)}"
            )
        values = tuple(values_by_bm[bm] for bm in path)
        points.append(
            {
                "series": series,
                "load": load,
                "values": values,
                "deltas": tuple(
                    current - previous
                    for previous, current in zip(values, values[1:])
                ),
            }
        )
    return points


def _preferred_upper_legend_locations(
    loads: Sequence[float],
    stage_values: Sequence[Sequence[float]],
) -> tuple[str, str, str]:
    """Prefer the upper corner above the least-populated half of an area plot."""

    if not loads or not stage_values:
        return ("upper right", "upper left", "best")
    midpoint = (min(loads) + max(loads)) / 2.0

    def half_peak(left: bool) -> float:
        indices = [
            index
            for index, load in enumerate(loads)
            if (load <= midpoint) == left
        ]
        if not indices:
            return math.inf
        return max(
            abs(float(values[index]))
            for values in stage_values
            for index in indices
        )

    left_peak = half_peak(True)
    right_peak = half_peak(False)
    if left_peak <= right_peak:
        return ("upper left", "upper right", "best")
    return ("upper right", "upper left", "best")


def _area_values_overlap_box(
    loads: Sequence[float],
    stage_values: Sequence[Sequence[float]],
    x_min: float,
    x_max: float,
    y_min: float,
) -> bool:
    """Return whether any filled area reaches a candidate legend box."""

    if not loads or not stage_values:
        return False
    overlap_min = max(x_min, min(loads))
    overlap_max = min(x_max, max(loads))
    if overlap_min > overlap_max:
        return False

    sample_x = [
        load
        for load in loads
        if overlap_min <= load <= overlap_max
    ]
    sample_x.extend((overlap_min, overlap_max))

    def interpolate(values: Sequence[float], x_value: float) -> float:
        for index in range(1, len(loads)):
            if x_value <= loads[index]:
                left_x = loads[index - 1]
                right_x = loads[index]
                if right_x == left_x:
                    return float(values[index])
                fraction = (x_value - left_x) / (right_x - left_x)
                return float(values[index - 1]) + fraction * (
                    float(values[index]) - float(values[index - 1])
                )
        return float(values[-1])

    return any(
        interpolate(values, x_value) >= y_min
        for values in stage_values
        for x_value in sample_x
    )


def _add_adaptive_legend(
    fig,
    ax,
    handles,
    labels,
    locations: Sequence[str] = ("best",),
    occupied_area: tuple[Sequence[float], Sequence[Sequence[float]]] | None = None,
) -> bool:
    """Place a compact legend inside at the preferred empty location when possible."""

    fig.canvas.draw()
    axes_bbox = ax.get_window_extent()
    for columns in range(min(3, len(handles)), 0, -1):
        for location in locations:
            legend = ax.legend(
                handles=handles,
                labels=labels,
                loc=location,
                ncol=columns,
                frameon=True,
                fontsize="x-small",
            )
            fig.canvas.draw()
            legend_bbox = legend.get_window_extent()
            width_ratio = legend_bbox.width / axes_bbox.width
            height_ratio = legend_bbox.height / axes_bbox.height
            area_ratio = width_ratio * height_ratio
            overlaps_area = False
            if occupied_area is not None:
                data_bbox = legend_bbox.transformed(ax.transData.inverted())
                overlaps_area = _area_values_overlap_box(
                    occupied_area[0],
                    occupied_area[1],
                    data_bbox.x0,
                    data_bbox.x1,
                    data_bbox.y0,
                )
            if (
                width_ratio <= 0.55
                and height_ratio <= 0.50
                and area_ratio <= 0.22
                and not overlaps_area
            ):
                return True
            legend.remove()

    fig.legend(
        handles=handles,
        labels=labels,
        loc="lower center",
        bbox_to_anchor=(0.5, 0.015),
        ncol=min(3, len(handles)),
        frameon=True,
        fontsize="x-small",
    )
    return False


def plot_incremental_stacked_metric(
    rows: Sequence[Mapping[str, object]],
    metric: str,
    output_png: Path,
    title: str,
    ylabel: str,
    order: Sequence[str],
    scale: float = 1.0,
    scenario: str = "",
    bm_factor: Mapping[str, Sequence[bool | int]] = BM_FACTOR,
) -> bool:
    """Render overlapping filled areas for one factor order.

    This is the area equivalent of the existing curve plot: loads remain on the
    x-axis and the original metric remains on the y-axis.  Each BM curve is
    filled independently from zero, so its upper boundary remains the original
    metric curve and crossing curves remain representable.
    """

    points = incremental_metric_points(rows, metric, order, scale, bm_factor)
    if not points:
        return False

    import matplotlib.pyplot as plt
    from matplotlib.patches import Patch

    style_path = Path(__file__).with_name("paper.mplstyle")
    with plt.style.context(style_path), plt.rc_context({"text.usetex": False}):
        points_by_series: dict[str, list[dict[str, object]]] = {}
        for point in points:
            points_by_series.setdefault(str(point["series"]), []).append(point)

        series_count = len(points_by_series)
        fig, axes = plt.subplots(
            series_count,
            1,
            figsize=(8, 6 * series_count),
            squeeze=False,
        )
        fig.patch.set_facecolor("white")
        path = incremental_bm_path(order, bm_factor)
        path_colors = (
            "#B7D4F0",
            FACTOR_COLORS[order[0]],
            FACTOR_COLORS[order[1]],
            FACTOR_COLORS[order[2]],
        )
        legend_locations: tuple[str, str, str] = ("upper right", "upper left", "best")
        legend_occupied_area: tuple[
            Sequence[float], Sequence[Sequence[float]]
        ] | None = None
        for ax, (series, series_points) in zip(axes.flat, points_by_series.items()):
            ax.set_facecolor("white")
            series_points.sort(key=lambda point: float(point["load"]))
            loads = [float(point["load"]) for point in series_points]
            values_by_point = [
                tuple(float(value) for value in point["values"])
                for point in series_points
            ]
            stage_values = [
                [values[stage_index] for values in values_by_point]
                for stage_index in range(len(path))
            ]
            if ax is axes.flat[0]:
                legend_locations = _preferred_upper_legend_locations(loads, stage_values)
                legend_occupied_area = (loads, stage_values)

            if len(loads) == 1:
                half_width = max(abs(loads[0]) * 0.04, 0.5)
                area_loads = [loads[0] - half_width, loads[0] + half_width]
                area_values = [values * 2 for values in stage_values]
            else:
                area_loads = loads
                area_values = stage_values

            # Draw the larger areas first so smaller original curves remain
            # visible through the translucent overlap, as in a conventional
            # multi-series area chart.
            draw_order = sorted(
                range(len(path)),
                key=lambda index: sum(area_values[index]) / len(area_values[index]),
                reverse=True,
            )
            for stage_index in draw_order:
                ax.fill_between(
                    area_loads,
                    0.0,
                    area_values[stage_index],
                    facecolor=path_colors[stage_index],
                    edgecolor="none",
                    linewidth=0.0,
                    alpha=0.62,
                    zorder=3,
                )
            ax.set_xlim(*LOAD_XLIM)
            ax.set_xticks(LOAD_TICKS)
            ax.set_ylim(bottom=0.0)
            ax.set_xlabel("Load")
            ax.set_ylabel(ylabel)
            if series:
                ax.set_title(series, loc="left")
            ax.minorticks_on()
            ax.grid(
                visible=True,
                axis="both",
                which="major",
                ls=(0, (0.5, 1.5)),
                linewidth=2,
                alpha=0.9,
            )
            ax.grid(
                visible=True,
                axis="both",
                which="minor",
                linestyle=(0, (0.5, 1.5)),
                linewidth=1.5,
                alpha=0.3,
            )

        scenario_prefix = f"{scenario} · " if scenario else ""
        fig.suptitle(f"{scenario_prefix}{title}")
        legend_handles = [
            Patch(
                facecolor=color,
                edgecolor="none",
                label=bm,
            )
            for bm, color in zip(path, path_colors)
        ]
        legend_inside = _add_adaptive_legend(
            fig,
            axes.flat[0],
            legend_handles,
            list(path),
            legend_locations,
            legend_occupied_area,
        )
        legend_bottom = 0.0 if legend_inside else 0.17
        fig.tight_layout(rect=(0, legend_bottom, 1, 0.92), pad=1.2)
        output_png.parent.mkdir(parents=True, exist_ok=True)
        fig.savefig(output_png, bbox_inches="tight")
        fig.savefig(output_png.with_suffix(".pdf"), bbox_inches="tight")
        plt.close(fig)
    return True


def write_ablation_group_plots(
    rows: Sequence[Mapping[str, object]],
    output_dir: Path,
    plot_specs: Sequence[Mapping[str, str]] | None = None,
    plot_metric: Callable[..., object] | None = None,
    bm_factor: Mapping[str, Sequence[bool | int]] = BM_FACTOR,
) -> list[Path]:
    """Write the pairwise ablation-group summary plots below *output_dir*.

    ``plot_metric`` is injected by the summary script so the pairwise plots
    retain their established style and metric conversion.  This function never
    renders stacked-area plots; callers control that output independently via
    :func:`write_ablation_stacked_area_plots`.
    """

    if plot_specs is None or plot_metric is None:
        from plot_pcap_trace_drop_summary import SUMMARY_PLOTS, plot_metric as summary_plot_metric

        if plot_specs is None:
            plot_specs = SUMMARY_PLOTS
        if plot_metric is None:
            plot_metric = summary_plot_metric

    pairs_by_factor = build_factor_pairs(bm_factor)
    available_bms = {str(row.get("bm", "")).lower() for row in rows}
    expected_bms = {bm.lower() for bm in bm_factor}
    missing_bms = sorted(expected_bms - available_bms)
    if missing_bms:
        raise ValueError(
            "ablation group plots require a complete 2^3 row cube; "
            f"missing BM rows: {', '.join(missing_bms)}"
        )

    written: list[Path] = []
    groups_dir = output_dir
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


def write_ablation_comparison_line_plots(
    rows: Sequence[Mapping[str, object]],
    output_dir: Path,
    plot_specs: Sequence[Mapping[str, str]] | None = None,
    plot_metric: Callable[..., object] | None = None,
    bm_factor: Mapping[str, Sequence[bool | int]] = BM_FACTOR,
) -> list[Path]:
    """Write six four-BM incremental comparison plots below *output_dir*.

    One directory is created for each permutation of the three ablation
    factors.  For an order such as ``(spill, bandwidth-aware, proactive)``,
    the chart contains ``dt``, ``dt-spill``, ``bbm-reactive``, and ``bbm``—the
    complete path returned by :func:`incremental_bm_path`.  The injected
    ``plot_metric`` renderer draws the original lines in that module-addition
    order, so no stacked or filled area representation is produced here.

    The complete cube is validated before plotting so a missing algorithm
    cannot result in a partially populated comparison directory.  The helper
    is intentionally separate from :func:`write_ablation_group_plots` and
    :func:`write_ablation_stacked_area_plots`, whose behavior is retained for
    traffic-matrix callers.
    """

    if plot_specs is None or plot_metric is None:
        from plot_pcap_trace_drop_summary import SUMMARY_PLOTS, plot_metric as summary_plot_metric

        if plot_specs is None:
            plot_specs = SUMMARY_PLOTS
        if plot_metric is None:
            plot_metric = summary_plot_metric

    validate_factor_cube(bm_factor)
    available_bms = {str(row.get("bm", "")).lower() for row in rows}
    expected_bms = {bm.lower() for bm in bm_factor}
    missing_bms = sorted(expected_bms - available_bms)
    if missing_bms:
        raise ValueError(
            "ablation comparison plots require a complete 2^3 row cube; "
            f"missing BM rows: {', '.join(missing_bms)}"
        )

    written: list[Path] = []
    for order in factor_orders():
        comparison_bms = comparison_bm_path(order, bm_factor)
        comparison_rows = rows_for_bms(rows, comparison_bms)
        order_dir = output_dir / order_directory_name(order)
        for spec in plot_specs:
            metric = str(spec["metric"])
            metric_rows = [
                row for row in comparison_rows if row.get(metric, "") not in ("", None)
            ]
            if not metric_rows:
                continue
            output_png = order_dir / str(spec["output_png"])
            plot_metric(
                metric_rows,
                metric,
                output_png,
                str(spec["title"]),
                str(spec["ylabel"]),
                bm_order=comparison_bms,
            )
            written.append(output_png)

    return written


def write_ablation_stacked_area_plots(
    rows: Sequence[Mapping[str, object]],
    output_dir: Path,
    plot_specs: Sequence[Mapping[str, str]] | None = None,
    bm_factor: Mapping[str, Sequence[bool | int]] = BM_FACTOR,
) -> list[Path]:
    """Write all six incremental stacked-area orders below *output_dir*."""

    if plot_specs is None:
        from plot_pcap_trace_drop_summary import SUMMARY_PLOTS

        plot_specs = SUMMARY_PLOTS

    available_bms = {str(row.get("bm", "")).lower() for row in rows}
    expected_bms = {bm.lower() for bm in bm_factor}
    missing_bms = sorted(expected_bms - available_bms)
    if missing_bms:
        raise ValueError(
            "ablation stacked-area plots require a complete 2^3 row cube; "
            f"missing BM rows: {', '.join(missing_bms)}"
        )

    written: list[Path] = []
    for order in factor_orders():
        stacked_dir = output_dir / order_directory_name(order)
        for spec in plot_specs:
            metric = str(spec["metric"])
            scale = float(spec.get("scale", 100.0 if metric == "drop_rate" else 1.0))
            output_png = stacked_dir / str(spec["output_png"])
            if plot_incremental_stacked_metric(
                rows,
                metric,
                output_png,
                str(spec["title"]),
                str(spec["ylabel"]),
                order,
                scale,
                bm_factor=bm_factor,
            ):
                written.append(output_png)
    return written


write_group_plots = write_ablation_group_plots


validate_factor_cube()
