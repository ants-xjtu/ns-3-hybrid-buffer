"""Plot Themis parameter sweeps from the backbone tools' reported drop rates."""

from __future__ import annotations

import argparse
import csv
import json
import math
import warnings
from dataclasses import asdict, dataclass, fields
from pathlib import Path
from typing import Iterable, Mapping, Sequence

import matplotlib.pyplot as plt

import scripts.lib.py.plot.plot as myplot
from scripts.hybrid_buffer.exp import themis_variants
from scripts.hybrid_buffer.exp.backbone import config
from .summary import DataValidationError, load_summary


SWAP_INS = themis_variants.SWAP_INS
SWAP_OUTS = themis_variants.SWAP_OUTS
ORIGINAL_THEMIS_KEY = themis_variants.series_specs(SWAP_INS[0])[0][0]
DEFAULT_AUX_DIR = Path("results/themis-sweep")


@dataclass(frozen=True)
class SweepObservation:
    """One measured Themis variant/load point and its source row."""

    workload: str
    method_key: str
    method_label: str
    swap_in: float | None
    swap_out: float | None
    offered_load_percent: float
    packet_loss_percent: float
    source_summary: str
    summary_row: int


@dataclass(frozen=True)
class SweepWorkloadData:
    """Validated observations and coverage for one backbone workload."""

    workload: str
    source_summary: Path
    observations: tuple[SweepObservation, ...]
    loads_percent: tuple[float, ...]
    available_series: tuple[str, ...]
    missing_series: tuple[str, ...]

    def by_series(self, method_key: str) -> tuple[SweepObservation, ...]:
        return tuple(point for point in self.observations if point.method_key == method_key)

    def by_swap_in(self, swap_in: float) -> tuple[SweepObservation, ...]:
        """Return all available observations for one fixed swap-in value."""
        return tuple(
            point for point in self.observations
            if point.swap_in is not None and math.isclose(point.swap_in, swap_in, abs_tol=0.0)
        )


def _normalize_extra_variants(
    extra_variants: Iterable[tuple[float, float]] | None,
) -> tuple[tuple[float, float], ...]:
    """Validate and canonicalize extra ``(swap-out, swap-in)`` pairs."""

    if extra_variants is None:
        return ()
    try:
        pairs = tuple(extra_variants)
    except TypeError as error:
        raise DataValidationError(
            "extra_variants must be an iterable of (swap-out, swap-in) pairs"
        ) from error

    base_keys = {
        themis_variants.variant_key(swap_in, swap_out)
        for swap_in in SWAP_INS
        for swap_out in SWAP_OUTS
    }
    normalized: list[tuple[float, float]] = []
    seen: set[str] = set()
    for index, pair in enumerate(pairs):
        if isinstance(pair, (str, bytes)):
            raise DataValidationError(
                "extra_variants[{}] must be a (swap-out, swap-in) pair".format(index)
            )
        try:
            values = tuple(pair)
        except TypeError as error:
            raise DataValidationError(
                "extra_variants[{}] must be a (swap-out, swap-in) pair".format(index)
            ) from error
        if len(values) != 2:
            raise DataValidationError(
                "extra_variants[{}] must contain exactly two values".format(index)
            )
        try:
            swap_out = float(values[0])
            swap_in = float(values[1])
        except (TypeError, ValueError) as error:
            raise DataValidationError(
                "extra_variants[{}] values must be numeric".format(index)
            ) from error
        if not math.isfinite(swap_out) or not math.isfinite(swap_in):
            raise DataValidationError(
                "extra_variants[{}] values must be finite".format(index)
            )
        if swap_out <= 0 or swap_in <= 0:
            raise DataValidationError(
                "extra_variants[{}] values must be positive".format(index)
            )
        key = themis_variants.variant_key(swap_in, swap_out)
        if key in base_keys:
            raise DataValidationError(
                "extra_variants[{}] duplicates configured variant {!r}".format(index, key)
            )
        if key in seen:
            raise DataValidationError(
                "extra_variants contains duplicate variant {!r}".format(key)
            )
        seen.add(key)
        normalized.append((swap_out, swap_in))
    return tuple(normalized)


def _expected_series_with_extras(
    extra_variants: Iterable[tuple[float, float]] = (),
) -> dict[str, tuple[float | None, float | None, str]]:
    expected: dict[str, tuple[float | None, float | None, str]] = {
        ORIGINAL_THEMIS_KEY: (None, None, config.ORIGINAL_THEMIS_LABEL),
    }
    for swap_in in SWAP_INS:
        for key, label in themis_variants.series_specs(swap_in):
            if key == ORIGINAL_THEMIS_KEY:
                continue
            parsed = themis_variants.parse_variant(key)
            if parsed is None:
                raise DataValidationError("invalid configured Themis variant {!r}".format(key))
            expected[key] = (parsed[0], parsed[1], label)
    for swap_out, swap_in in extra_variants:
        key = themis_variants.variant_key(swap_in, swap_out)
        expected[key] = (swap_in, swap_out, "Swap-out = {:g}".format(swap_out))
    return expected


def _load_workload_data(
    data_dir: Path | str,
    workload: str,
    *,
    require_original: bool,
    extra_variants: Iterable[tuple[float, float]],
) -> SweepWorkloadData:
    expected = _expected_series_with_extras(extra_variants)
    optional = set() if require_original else {ORIGINAL_THEMIS_KEY}
    rows = load_summary(
        data_dir,
        workload,
        expected.keys() - optional,
        optional=optional,
        required=("drop_rate",),
    )
    loads = tuple(sorted({load for _, load in rows}))
    available = tuple(key for key in expected if (key, loads[0]) in rows)
    observations = []
    for method in available:
        swap_in, swap_out, label = expected[method]
        for load in loads:
            row = rows[method, load]
            observations.append(SweepObservation(
                workload=workload,
                method_key=method,
                method_label=label,
                swap_in=swap_in,
                swap_out=swap_out,
                offered_load_percent=load,
                packet_loss_percent=row.percent("drop_rate"),
                source_summary=str(row.source.resolve()),
                summary_row=row.line,
            ))
    return SweepWorkloadData(
        workload=workload,
        source_summary=Path(observations[0].source_summary),
        observations=tuple(observations),
        loads_percent=loads,
        available_series=available,
        missing_series=tuple(key for key in expected if key not in available),
    )


def _validate_workloads(workloads: Iterable[str]) -> tuple[str, ...]:
    requested = (workloads,) if isinstance(workloads, str) else tuple(workloads)
    if not requested:
        raise DataValidationError("at least one workload must be requested")
    if len(set(requested)) != len(requested):
        raise DataValidationError("workload selection contains duplicates: {}".format(requested))
    unknown = [workload for workload in requested if workload not in config.WORKLOADS]
    if unknown:
        raise DataValidationError(
            "unknown workload(s) {}; expected one of {}".format(
                ", ".join(unknown), ", ".join(config.WORKLOADS)
            )
        )
    return requested


def load_sweep(
    data_dir: Path | str = config.DEFAULT_DATA_DIR,
    workloads: Iterable[str] = config.WORKLOADS,
    *,
    require_original: bool = False,
    extra_variants: Iterable[tuple[float, float]] | None = None,
) -> tuple[SweepObservation, ...]:
    """Return all available Themis sweep observations in deterministic order.

    Each point identifies its source summary and CSV line. Optional missing
    original Themis data is recorded by load_sweep_details and the renderer.
    """

    return tuple(
        point
        for workload_data in load_sweep_details(
            data_dir,
            workloads,
            require_original=require_original,
            extra_variants=extra_variants,
        )
        for point in workload_data.observations
    )


def load_sweep_details(
    data_dir: Path | str = config.DEFAULT_DATA_DIR,
    workloads: Iterable[str] = config.WORKLOADS,
    *,
    require_original: bool = False,
    extra_variants: Iterable[tuple[float, float]] | None = None,
) -> tuple[SweepWorkloadData, ...]:
    """Return validated per-workload data including missing-series status."""

    requested = _validate_workloads(workloads)
    normalized_extras = _normalize_extra_variants(extra_variants)
    return tuple(
        _load_workload_data(
            data_dir,
            workload,
            require_original=require_original,
            extra_variants=normalized_extras,
        )
        for workload in requested
    )


def _series_points(data: SweepWorkloadData, method_key: str) -> tuple[SweepObservation, ...]:
    points = data.by_series(method_key)
    if points:
        points = tuple(sorted(points, key=lambda point: point.offered_load_percent))
    return points


def build_figure(data: SweepWorkloadData, swap_in: float):
    """Build one fixed-swap-in packet-loss figure without writing it."""

    if swap_in not in SWAP_INS:
        raise DataValidationError("swap-in must be one of {}".format(SWAP_INS))
    specs = themis_variants.series_specs(swap_in)
    keys = tuple(key for key, _ in specs)
    styles = myplot.comparison_line_styles(keys, skip_first_color=False)
    with plt.style.context(str(Path(myplot.__file__).with_name(myplot.style_fname))):
        plot = myplot.LinePointPlot()
        try:
            for key, label in specs:
                points = _series_points(data, key)
                if points:
                    plot.plot(
                        [point.offered_load_percent for point in points],
                        [point.packet_loss_percent for point in points],
                        label=label,
                        **styles[key],
                    )
                else:
                    # Reserve the series' marker slot while keeping the absent
                    # original result visibly distinct from a zero-valued line.
                    empty_style = dict(styles[key])
                    empty_style.update({
                        "color": "none",
                        "linestyle": "None",
                        "marker": "None",
                        "markerfacecolor": "none",
                        "markeredgecolor": "none",
                    })
                    plot.plot([], [], label="{} (no data)".format(label), **empty_style)

            loads = data.loads_percent
            maximum = max(
                (
                    point.packet_loss_percent
                    for point in data.observations
                ),
                default=0.0,
            )
            # Use one scale across swap-in panels and reserve clear space
            # above the measurements for the shared four-entry legend.
            upper = 1.0 if maximum <= 0 else maximum * 1.8
            plot.ax.set_xlim(max(0.0, min(loads) - 5.0), max(loads) + 5.0)
            plot.ax.set_xticks(loads)
            plot.ax.set_ylim(0.0, upper)
            plot.ax.set_xlabel(config.LOAD_XLABEL)
            plot.ax.set_ylabel(config.PACKET_LOSS_YLABEL)
            plot.ax.legend()
            return plot.fig
        except BaseException:
            plt.close(plot.fig)
            raise


def _validate_aux_dir(output_dir: Path, aux_dir: Path | None) -> None:
    if aux_dir is None:
        return
    auxiliary = aux_dir.expanduser().resolve()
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


def _write_auxiliary_data(
    workload_data: Sequence[SweepWorkloadData],
    outputs: Mapping[str, Sequence[Path]],
    aux_dir: Path,
) -> None:
    aux_dir.mkdir(parents=True, exist_ok=True)
    columns = [field.name for field in fields(SweepObservation)]
    with (aux_dir / "source-data.csv").open("w", newline="", encoding="utf-8") as stream:
        writer = csv.DictWriter(stream, fieldnames=columns)
        writer.writeheader()
        for data in workload_data:
            for point in data.observations:
                writer.writerow(asdict(point))

    provenance = {
        "schema": 1,
        "artifact": "backbone-themis-sweep",
        "workloads": [data.workload for data in workload_data],
        "swap_ins": list(SWAP_INS),
        "swap_outs": list(SWAP_OUTS),
        "series_order": {
            str(swap_in): list(themis_variants.series_specs(swap_in)) for swap_in in SWAP_INS
        },
        "source_summaries": {
            data.workload: str(data.source_summary) for data in workload_data
        },
        "missing_series": {
            data.workload: list(data.missing_series) for data in workload_data
        },
        "outputs": {
            workload: [str(path.resolve()) for path in paths]
            for workload, paths in outputs.items()
        },
        "metric": "100 * drop_rate",
        "source_data": "source-data.csv",
        "traceability": {
            "summary_row": "1-based CSV line including header in source_summary",
        },
        "observations": [
            asdict(point)
            for data in workload_data
            for point in data.observations
        ],
        "style": {
            "comparison": "myplot.comparison_line_styles(series_order, skip_first_color=False)",
            "export": "myplot.savefig(..., fixed_canvas=True)",
            "missing_original": "empty legend handle labelled Original Themis (no data)",
        },
    }
    (aux_dir / "provenance.json").write_text(
        json.dumps(provenance, indent=2, sort_keys=True) + "\n", encoding="utf-8"
    )


def render_figures(
    data_dir: Path | str = config.DEFAULT_DATA_DIR,
    output_dir: Path | str = config.DEFAULT_OUTPUT_DIR,
    *,
    workload: str = "all",
    aux_dir: Path | str | None = None,
    require_original: bool = False,
) -> list[Path]:
    """Render one PDF per workload and fixed swap-in value.

    Publication output contains PDFs only.  PNG previews, ``source-data.csv``,
    and ``provenance.json`` are emitted only when ``aux_dir`` is supplied.
    Auxiliary files must be placed outside the publication ``figures/`` tree.
    """

    if workload == "all":
        selected_workloads = config.WORKLOADS
    elif workload in config.WORKLOADS:
        selected_workloads = (workload,)
    else:
        raise DataValidationError(
            "unknown workload {!r}; expected sndlib, mawi-trace, or all".format(workload)
        )
    output_root = Path(output_dir).expanduser()
    auxiliary = Path(aux_dir).expanduser() if aux_dir is not None else None
    _validate_aux_dir(output_root, auxiliary)
    details = load_sweep_details(
        data_dir, selected_workloads, require_original=require_original
    )

    for data in details:
        if ORIGINAL_THEMIS_KEY in data.missing_series:
            warnings.warn(
                "{}: original Themis source is missing; figures keep an explicit "
                "'Original Themis (no data)' legend entry".format(data.source_summary),
                RuntimeWarning,
                stacklevel=2,
            )

    output_root.mkdir(parents=True, exist_ok=True)
    if auxiliary is not None:
        auxiliary.mkdir(parents=True, exist_ok=True)
    outputs: list[Path] = []
    outputs_by_workload: dict[str, list[Path]] = {}
    for data in details:
        slug = "mawi" if data.workload == "mawi-trace" else "sndlib"
        outputs_by_workload[data.workload] = []
        for swap_in in SWAP_INS:
            stem = "backbone-themis-sweep-{}-i{}-packet-loss".format(
                slug, themis_variants.token(swap_in)
            )
            figure = build_figure(data, swap_in)
            pdf_path = output_root / (stem + ".pdf")
            try:
                myplot.savefig(figure, pdf_path, fixed_canvas=True)
                outputs.append(pdf_path)
                outputs_by_workload[data.workload].append(pdf_path)
                if auxiliary is not None:
                    myplot.savefig(figure, auxiliary / (stem + ".png"), fixed_canvas=True)
            finally:
                plt.close(figure)
    if auxiliary is not None:
        _write_auxiliary_data(details, outputs_by_workload, auxiliary)
    return outputs


def _parser() -> argparse.ArgumentParser:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--data-dir", type=Path, default=config.DEFAULT_DATA_DIR)
    parser.add_argument("--output-dir", type=Path, default=config.DEFAULT_OUTPUT_DIR)
    parser.add_argument("--workload", choices=("sndlib", "mawi-trace", "all"), default="all")
    parser.add_argument(
        "--aux-dir",
        type=Path,
        help=(
            "opt in to PNG, CSV, and JSON sidecars; use a directory outside "
            f"figures/ (recommended: {DEFAULT_AUX_DIR})"
        ),
    )
    parser.add_argument("--require-original", action="store_true")
    return parser


def main(argv: Sequence[str] | None = None) -> int:
    parser = _parser()
    args = parser.parse_args(argv)
    try:
        outputs = render_figures(
            data_dir=args.data_dir,
            output_dir=args.output_dir,
            workload=args.workload,
            aux_dir=args.aux_dir,
            require_original=args.require_original,
        )
    except (DataValidationError, OSError, RuntimeError) as error:
        parser.error(str(error))
    for output in outputs:
        print(output)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
