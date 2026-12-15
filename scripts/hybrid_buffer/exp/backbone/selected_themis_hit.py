"""Plot the precomputed selected-Themis SRAM-hit summaries."""

from __future__ import annotations

import argparse
import csv
import json
import math
from pathlib import Path
from typing import Iterable, Mapping, Sequence

import matplotlib as mpl
import matplotlib.pyplot as plt

import scripts.lib.py.plot.plot as myplot
from scripts.hybrid_buffer.exp.ns3_sram_hit import DataValidationError, HitObservation, load_hit_rates
from scripts.hybrid_buffer.exp.backbone import config


DEFAULT_DATA_DIR = config.DEFAULT_DATA_DIR
DEFAULT_OUTPUT_DIR = config.DEFAULT_OUTPUT_DIR
DEFAULT_ORIGINAL_METHOD = config.ORIGINAL_THEMIS_HIT_METHOD
SELECTED_METHOD = config.SELECTED_THEMIS_HIT_METHOD
SERIES = config.SELECTED_THEMIS_HIT_SERIES
LOADS = config.SRAM_HIT_LOADS
X_LABEL = config.SRAM_HIT_LOAD_XLABEL
Y_LABEL = config.ORIGINAL_THEMIS_HIT_YLABEL


def _selected_workloads(workload: str) -> tuple[str, ...]:
    if workload == "all":
        return config.WORKLOADS
    if workload in config.WORKLOADS:
        return (workload,)
    raise DataValidationError(
        f"unknown workload {workload!r}; expected sndlib, mawi-trace, or all"
    )


def load_data(
    data_dir: Path | str = DEFAULT_DATA_DIR,
    workloads: Sequence[str] = config.WORKLOADS,
    *,
    loads: Sequence[float] = LOADS,
) -> tuple[HitObservation, ...]:
    """Select original and selected rows from the tools-produced summaries."""

    return load_hit_rates(
        data_dir,
        workloads=workloads,
        method_sources={"original": DEFAULT_ORIGINAL_METHOD, "selected": SELECTED_METHOD},
        loads=loads,
    )


def _validate_points(
    points: Iterable[HitObservation],
    workloads: Sequence[str],
    loads: Sequence[float] = LOADS,
) -> tuple[HitObservation, ...]:
    requested = tuple(workloads)
    selected_loads = tuple(float(load) for load in loads)
    point_tuple = tuple(points)
    expected_methods = {key for key, _label in SERIES}
    expected = {
        (workload, method, load)
        for workload in requested
        for method in expected_methods
        for load in selected_loads
    }
    seen: set[tuple[str, str, float]] = set()
    for point in point_tuple:
        key = (point.workload, point.method_key, float(point.load_percent))
        if key in seen:
            raise DataValidationError(f"duplicate selected Themis point {key}")
        seen.add(key)
        if point.workload not in requested or point.method_key not in expected_methods:
            raise DataValidationError(f"unexpected point {key}")
        if not math.isfinite(point.load_percent) or point.load_percent not in selected_loads:
            raise DataValidationError(f"unexpected offered load {point.load_percent}")
        value = float(point.worst_port_hit_percent)
        if not math.isfinite(value) or not 0 <= value <= 100:
            raise DataValidationError(f"worst-port hit rate outside [0, 100] for {key}")
        if point.active_port_count <= 0:
            raise DataValidationError(f"no active port for {key}")
    missing = expected - seen
    extra = seen - expected
    if missing or extra:
        raise DataValidationError(
            f"incomplete selected Themis coverage; missing={sorted(missing)}, extra={sorted(extra)}"
        )
    return point_tuple


def _points_for(
    points: Sequence[HitObservation], workload: str, method_key: str
) -> tuple[HitObservation, ...]:
    return tuple(sorted(
        (point for point in points if point.workload == workload and point.method_key == method_key),
        key=lambda point: point.load_percent,
    ))


def build_figure(
    points: Sequence[HitObservation], workload: str
) -> mpl.figure.Figure:
    """Build one worst-port hit-rate figure without writing it to disk."""

    workload_points = tuple(point for point in points if point.workload == workload)
    loads = tuple(sorted({float(point.load_percent) for point in workload_points}))
    if not loads:
        raise DataValidationError(f"no selected Themis data for workload {workload!r}")
    _validate_points(workload_points, (workload,), loads)
    styles = myplot.comparison_line_styles(
        tuple(key for key, _label in SERIES), skip_first_color=False
    )
    style_path = Path(myplot.__file__).with_name(myplot.style_fname)
    with mpl.rc_context():
        with plt.style.context(str(style_path)):
            plot = myplot.LinePointPlot()
            try:
                for method_key, method_label in SERIES:
                    method_points = _points_for(workload_points, workload, method_key)
                    plot.plot(
                        [point.load_percent for point in method_points],
                        [point.worst_port_hit_percent for point in method_points],
                        label=method_label,
                        **styles[method_key],
                    )
                plot.ax.set_xlim(max(0.0, min(loads) - 5.0), min(100.0, max(loads) + 5.0))
                plot.ax.set_xticks(loads)
                plot.ax.set_ylim(0.0, 105.0)
                plot.ax.set_yticks(range(0, 101, 20))
                plot.ax.set_xlabel(X_LABEL)
                plot.ax.set_ylabel(Y_LABEL)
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
    for publication_dir in (
        output_dir.expanduser().resolve(),
        config.DEFAULT_OUTPUT_DIR.resolve(),
        repository_figures.resolve(),
    ):
        try:
            auxiliary.relative_to(publication_dir)
        except ValueError:
            continue
        raise DataValidationError(
            "--aux-dir must be outside the PDF output directory and figures/"
        )


def _write_auxiliary(
    points: Sequence[HitObservation],
    outputs: Mapping[str, Path],
    aux_dir: Path,
) -> None:
    aux_dir.mkdir(parents=True, exist_ok=True)
    labels = dict(SERIES)
    summary_fields = (
        "workload", "method_key", "method_label", "load_percent", "worst_port_hit_percent",
        "active_port_count", "zero_dequeue_port_count", "sram_unique_dequeue_pkts",
        "dram_unique_dequeue_pkts", "source_voq_count", "source_summary", "summary_row",
        "source_port_summary",
    )
    with (aux_dir / "summary.csv").open("w", newline="", encoding="utf-8") as stream:
        writer = csv.DictWriter(stream, fieldnames=summary_fields)
        writer.writeheader()
        for point in sorted(
            points, key=lambda item: (item.workload, item.method_key, item.load_percent)
        ):
            writer.writerow({
                field: labels[point.method_key] if field == "method_label" else getattr(point, field)
                for field in summary_fields
            })

    port_fields = (
        "workload", "method_key", "method_label", "load_percent", "port",
        "sram_unique_dequeue_pkts", "dram_unique_dequeue_pkts", "hit_percent",
        "source_port_summary",
    )
    with (aux_dir / "port-data.csv").open("w", newline="", encoding="utf-8") as stream:
        writer = csv.DictWriter(stream, fieldnames=port_fields)
        writer.writeheader()
        for point in sorted(
            points, key=lambda item: (item.workload, item.method_key, item.load_percent)
        ):
            for port in point.ports:
                writer.writerow({
                    "workload": point.workload,
                    "method_key": point.method_key,
                    "method_label": labels[point.method_key],
                    "load_percent": point.load_percent,
                    "port": port.port,
                    "sram_unique_dequeue_pkts": port.sram_unique_dequeue_pkts,
                    "dram_unique_dequeue_pkts": port.dram_unique_dequeue_pkts,
                    "hit_percent": (
                        None if port.sram_hit_rate is None else 100.0 * port.sram_hit_rate
                    ),
                    "source_port_summary": point.source_port_summary,
                })

    provenance = {
        "schema": 2,
        "artifact_id": "backbone-selected-themis-port-sram-hit-rate",
        "source_methods": {"original": DEFAULT_ORIGINAL_METHOD, "selected": SELECTED_METHOD},
        "selected_parameters": {"swap_out": 8, "swap_in": 0.25},
        "workloads": sorted({point.workload for point in points}),
        "loads_percent": list(LOADS),
        "series_order": [label for _key, label in SERIES],
        "outputs": {name: str(path.resolve()) for name, path in outputs.items()},
        "summary_data": "summary.csv",
        "port_data": "port-data.csv",
        "metric": "Worst active port from tools.read_port_hit_summary(voq-hit-rate-summary.csv)",
        "source_observations": [
            {
                "workload": point.workload,
                "method_key": point.method_key,
                "method_label": labels[point.method_key],
                "load_percent": point.load_percent,
                "source_summary": point.source_summary,
                "summary_row": point.summary_row,
                "source_port_summary": point.source_port_summary,
                "source_voq_count": point.source_voq_count,
                "active_port_count": point.active_port_count,
                "zero_dequeue_port_count": point.zero_dequeue_port_count,
                "worst_port_hit_percent": point.worst_port_hit_percent,
            }
            for point in sorted(
                points, key=lambda item: (item.workload, item.method_key, item.load_percent)
            )
        ],
        "style": {
            "comparison": "myplot.comparison_line_styles((original, selected), skip_first_color=False)",
            "export": "myplot.savefig(..., fixed_canvas=True)",
            "x_label": X_LABEL,
            "y_label": Y_LABEL,
        },
    }
    (aux_dir / "provenance.json").write_text(
        json.dumps(provenance, indent=2, sort_keys=True) + "\n", encoding="utf-8"
    )


def render_figures(
    data_dir: Path | str = DEFAULT_DATA_DIR,
    output_dir: Path | str = DEFAULT_OUTPUT_DIR,
    *,
    workload: str = "all",
    aux_dir: Path | str | None = None,
) -> list[Path]:
    """Render one worst-port figure for each selected workload."""

    selected = _selected_workloads(workload)
    output_root = Path(output_dir).expanduser()
    auxiliary = Path(aux_dir).expanduser() if aux_dir is not None else None
    _validate_aux_dir(output_root, auxiliary)
    points = load_data(data_dir, selected)
    output_root.mkdir(parents=True, exist_ok=True)
    if auxiliary is not None:
        auxiliary.mkdir(parents=True, exist_ok=True)
    outputs: list[Path] = []
    auxiliary_outputs: dict[str, Path] = {}
    for workload_name in selected:
        slug = "mawi" if workload_name == "mawi-trace" else "sndlib"
        stem = f"backbone-selected-themis-{slug}-sram-hit-rate"
        figure = build_figure(points, workload_name)
        pdf_path = output_root / f"{stem}.pdf"
        try:
            myplot.savefig(figure, pdf_path, fixed_canvas=True)
            outputs.append(pdf_path)
            if auxiliary is not None:
                png_path = auxiliary / f"{stem}.png"
                myplot.savefig(figure, png_path, fixed_canvas=True, dpi=150)
                auxiliary_outputs[f"{stem}.png"] = png_path
                auxiliary_outputs[f"{stem}.pdf"] = pdf_path
        finally:
            plt.close(figure)
    if auxiliary is not None:
        _write_auxiliary(points, auxiliary_outputs, auxiliary)
    return outputs


def _parser() -> argparse.ArgumentParser:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--data-dir", type=Path, default=DEFAULT_DATA_DIR)
    parser.add_argument("--output-dir", type=Path, default=DEFAULT_OUTPUT_DIR)
    parser.add_argument("--workload", choices=("sndlib", "mawi-trace", "all"), default="all")
    parser.add_argument(
        "--aux-dir", type=Path, help="opt in to PNG previews, CSV source values, and JSON provenance"
    )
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
        )
    except (DataValidationError, OSError, RuntimeError, ValueError) as error:
        parser.error(str(error))
    for output in outputs:
        print(output)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
