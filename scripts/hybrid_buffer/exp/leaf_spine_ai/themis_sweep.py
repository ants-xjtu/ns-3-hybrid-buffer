"""Render normalized CCT for the Themis grid in the AI workload summary."""

from __future__ import annotations

import csv
import json
import math
from dataclasses import asdict
from pathlib import Path
from typing import Sequence

import matplotlib as mpl
import matplotlib.pyplot as plt

import scripts.lib.py.plot.plot as myplot
from scripts.hybrid_buffer.exp.ns3_ai import (
    CctObservation,
    DataValidationError,
    load_observation,
    normalized_cct,
)
from scripts.hybrid_buffer.exp import themis_variants
from scripts.hybrid_buffer.exp.leaf_spine_ai import config


NORMALIZATION_BASELINE_KEY = "themis"
NORMALIZATION_BASELINE_LABEL = "Original Themis"
DEFAULT_AUX_DIR = Path("results/themis-sweep")


def _validate_values(
    groups: Sequence[int],
    message_sizes_mb: Sequence[int],
    swap_ins: Sequence[float],
) -> tuple[tuple[int, ...], tuple[int, ...], tuple[float, ...]]:
    """Validate and freeze the requested parameter grid before reading data."""
    groups = tuple(groups)
    message_sizes_mb = tuple(message_sizes_mb)
    swap_ins = tuple(swap_ins)
    for label, values in (
        ("groups", groups),
        ("message sizes", message_sizes_mb),
    ):
        if not values or len(set(values)) != len(values) or any(
            not isinstance(value, int) or isinstance(value, bool) or value <= 0
            for value in values
        ):
            raise DataValidationError(f"{label} must be unique positive integers")
    if (
        not swap_ins
        or len(set(swap_ins)) != len(swap_ins)
        or any(not math.isfinite(value) or value <= 0 for value in swap_ins)
        or any(value not in themis_variants.SWAP_INS for value in swap_ins)
    ):
        raise DataValidationError(
            "swap-ins must be unique positive values from "
            f"{themis_variants.SWAP_INS}"
        )
    return groups, message_sizes_mb, swap_ins


def _series_specs(swap_ins: Sequence[float]) -> tuple[tuple[str, str], ...]:
    """Return original Themis once, then all selected variants by swap-in."""
    specs: list[tuple[str, str]] = [("themis", "Original Themis")]
    seen = {"themis"}
    for swap_in in swap_ins:
        for key, label in themis_variants.series_specs(swap_in)[1:]:
            if key in seen:
                raise DataValidationError(f"duplicate Themis variant key: {key}")
            specs.append((key, label))
            seen.add(key)
    return tuple(specs)


def load_sweep(
    data_dir: Path = config.DEFAULT_DATA_DIR,
    *,
    topology: str = config.DEFAULT_TOPOLOGY,
    groups: Sequence[int] = config.DEFAULT_GROUPS,
    message_sizes_mb: Sequence[int] = config.DEFAULT_MESSAGE_SIZES_MB,
    swap_ins: Sequence[float] = config.THEMIS_SWEEP_SWAP_INS,
) -> tuple[CctObservation, ...]:
    """Load original Themis and all selected Themis variants.

    Each combination must have one valid summary row. The original Themis
    baseline comes first, followed by variants in swap-in and swap-out order.
    """
    groups, message_sizes_mb, swap_ins = _validate_values(
        groups, message_sizes_mb, swap_ins,
    )
    if not topology or Path(topology).name != topology or topology in (".", ".."):
        raise DataValidationError("--topology must name one result directory")

    specs = _series_specs(swap_ins)
    data_dir = data_dir.expanduser()
    observations: list[CctObservation] = []
    for group in groups:
        for message_size_mb in message_sizes_mb:
            for key, _ in specs:
                observations.append(
                    load_observation(
                        data_dir,
                        topology,
                        group,
                        message_size_mb,
                        key,
                        key,
                    )
                )
    return tuple(observations)


def build_figure(
    observations: Sequence[CctObservation],
    group: int,
    swap_in: float,
    metric: str,
    message_sizes_mb: Sequence[int],
) -> mpl.figure.Figure:
    """Build one fixed-swap-in figure across the four message sizes."""
    if metric not in config.THEMIS_SWEEP_METRICS:
        raise DataValidationError(
            f"metric must be one of {config.THEMIS_SWEEP_METRICS}"
        )
    message_sizes_mb = tuple(message_sizes_mb)
    specs = themis_variants.series_specs(swap_in)
    normalized = normalized_cct(observations, metric, NORMALIZATION_BASELINE_KEY)
    keys = tuple(key for key, _ in specs)
    styles = myplot.comparison_bar_styles(keys)

    with mpl.rc_context():
        plot = myplot.BarPlot()
        try:
            maximum = 1.0
            for key, label in specs:
                heights = [
                    normalized[(group, message_size_mb, key)]
                    for message_size_mb in message_sizes_mb
                ]
                maximum = max(maximum, max(heights))
                plot.insert_yvals(heights, label=label, **styles[key])
            plot.plot(xlabels=[f"{value:g}" for value in message_sizes_mb])
            statistic = "average" if metric == "normalized-average" else "max"
            plot.ax.set_xlabel("Message size (MB)")
            plot.ax.set_ylabel(
                f"Normalized {statistic} CCT\n({NORMALIZATION_BASELINE_LABEL} = 1)"
            )
            # Reserve enough empty space above short bars for the shared
            # four-entry legend, including group-64 ratios near one.
            plot.ax.set_ylim(0, max(maximum * 2.0, 2.0))
            return plot.fig
        except Exception:
            plt.close(plot.fig)
            raise


def _validate_aux_dir(aux_dir: Path | None, output_dir: Path) -> Path | None:
    if aux_dir is None:
        return None
    aux_dir = aux_dir.expanduser()
    auxiliary = aux_dir.resolve()
    repository_figures = Path(__file__).resolve().parents[4] / "figures"
    publication_dirs = (
        output_dir.expanduser().resolve(),
        config.DEFAULT_OUTPUT_DIR.resolve(),
        repository_figures.resolve(),
    )
    for publication_dir in publication_dirs:
        try:
            auxiliary.relative_to(publication_dir)
        except ValueError:
            continue
        raise DataValidationError(
            "--aux-dir must be outside the PDF output directory and figures/"
        )
    return aux_dir


def _write_auxiliary_outputs(
    aux_dir: Path,
    observations: Sequence[CctObservation],
    outputs: Sequence[Path],
    *,
    topology: str,
    groups: Sequence[int],
    message_sizes_mb: Sequence[int],
    swap_ins: Sequence[float],
) -> None:
    """Write opt-in audit data without making it a plotting input."""
    average = normalized_cct(observations, "normalized-average", NORMALIZATION_BASELINE_KEY)
    maximum = normalized_cct(observations, "normalized-max", NORMALIZATION_BASELINE_KEY)
    baselines = {
        (point.group_size, point.message_size_mb): point
        for point in observations if point.method_key == NORMALIZATION_BASELINE_KEY
    }
    labels = {key: label for key, label in _series_specs(swap_ins)}
    rows = []
    for point in observations:
        parsed = themis_variants.parse_variant(point.method_key)
        row = asdict(point)
        baseline = baselines[(point.group_size, point.message_size_mb)]
        row.update(
            {
                "series_label": labels.get(point.method_key, point.method_key),
                "swap_in": "" if parsed is None else parsed[0],
                "swap_out": "" if parsed is None else parsed[1],
                "normalization_baseline_key": NORMALIZATION_BASELINE_KEY,
                "normalization_source_method": baseline.source_method,
                "normalization_summary_row": baseline.summary_row,
                "normalized_average_cct": average[
                    (point.group_size, point.message_size_mb, point.method_key)
                ],
                "normalized_max_cct": maximum[
                    (point.group_size, point.message_size_mb, point.method_key)
                ],
            }
        )
        rows.append(row)

    aux_dir.mkdir(parents=True, exist_ok=True)
    csv_path = aux_dir / "source-data.csv"
    with csv_path.open("w", newline="") as stream:
        writer = csv.DictWriter(stream, fieldnames=tuple(rows[0]))
        writer.writeheader()
        writer.writerows(rows)
    provenance = {
        "topology": topology,
        "groups": list(groups),
        "message_sizes_mb": list(message_sizes_mb),
        "swap_ins": list(swap_ins),
        "swap_outs": list(themis_variants.SWAP_OUTS),
        "series_order_by_swap_in": {
            str(swap_in): list(themis_variants.series_specs(swap_in))
            for swap_in in swap_ins
        },
        "normalization": (
            f"Each average/max CCT is divided by {NORMALIZATION_BASELINE_LABEL}'s "
            "matching statistic at the same group and message size; "
            f"{NORMALIZATION_BASELINE_LABEL} = 1."
        ),
        "normalization_baseline": {
            "method_key": NORMALIZATION_BASELINE_KEY,
            "label": NORMALIZATION_BASELINE_LABEL,
            "source_method": NORMALIZATION_BASELINE_KEY,
            "summary_row_by_case": {
                f"group-{group}/message-{message_size_mb}": baselines[
                    (group, message_size_mb)
                ].summary_row
                for group in groups
                for message_size_mb in message_sizes_mb
            },
        },
        "statistics": (
            "Arithmetic mean and maximum over complete collective jct_ns rows, "
            "divided by 1e6."
        ),
        "outputs": [str(path.resolve()) for path in outputs],
        "observations": rows,
    }
    (aux_dir / "provenance.json").write_text(
        json.dumps(provenance, indent=2) + "\n"
    )


def render_themis_sweep(
    data_dir: Path = config.DEFAULT_DATA_DIR,
    output_dir: Path = config.DEFAULT_OUTPUT_DIR,
    *,
    topology: str = config.DEFAULT_TOPOLOGY,
    groups: Sequence[int] = config.DEFAULT_GROUPS,
    message_sizes_mb: Sequence[int] = config.DEFAULT_MESSAGE_SIZES_MB,
    swap_ins: Sequence[float] = config.THEMIS_SWEEP_SWAP_INS,
    aux_dir: Path | None = None,
) -> list[Path]:
    """Render all fixed-swap-in normalized average/max CCT panels."""
    groups, message_sizes_mb, swap_ins = _validate_values(
        groups, message_sizes_mb, swap_ins,
    )
    output_dir = output_dir.expanduser()
    aux_dir = _validate_aux_dir(aux_dir, output_dir)
    observations = load_sweep(
        data_dir,
        topology=topology,
        groups=groups,
        message_sizes_mb=message_sizes_mb,
        swap_ins=swap_ins,
    )
    output_dir.mkdir(parents=True, exist_ok=True)
    if aux_dir is not None:
        aux_dir.mkdir(parents=True, exist_ok=True)

    outputs: list[Path] = []
    style_path = Path(myplot.__file__).with_name(myplot.style_fname)
    with plt.style.context(str(style_path)):
        for group in groups:
            for swap_in in swap_ins:
                for metric in config.THEMIS_SWEEP_METRICS:
                    fig = build_figure(
                        observations,
                        group,
                        swap_in,
                        metric,
                        message_sizes_mb,
                    )
                    stem = (
                        f"leaf-spine-ai-group-{group}-themis-sweep-"
                        f"i{themis_variants.token(swap_in)}-{metric}-cct"
                    )
                    try:
                        output = output_dir / f"{stem}.pdf"
                        myplot.savefig(fig, output, fixed_canvas=True)
                        outputs.append(output)
                        if aux_dir is not None:
                            myplot.savefig(
                                fig, aux_dir / f"{stem}.png", fixed_canvas=True,
                            )
                    finally:
                        plt.close(fig)
    if aux_dir is not None:
        _write_auxiliary_outputs(
            aux_dir,
            observations,
            outputs,
            topology=topology,
            groups=groups,
            message_sizes_mb=message_sizes_mb,
            swap_ins=swap_ins,
        )
    return outputs
