"""Render the SNDlib and MAWI packet-loss panels for Figure 17."""

from __future__ import annotations

import argparse
import csv
import json
import math
import re
from dataclasses import asdict
from pathlib import Path
from typing import Sequence

import matplotlib as mpl
import matplotlib.pyplot as plt

import scripts.lib.py.plot.plot as myplot
from scripts.hybrid_buffer.exp.ablation import config
from scripts.hybrid_buffer.exp.ablation.data import (
    DataValidationError,
    SweepPanel,
    load_sweep_panels,
)


def _x_labels(values: Sequence[object]) -> list[str]:
    """Format numeric sweep values without adding scenario-specific units."""
    labels = []
    for value in values:
        if isinstance(value, str):
            labels.append(value)
            continue
        try:
            numeric = float(value)
        except (TypeError, ValueError) as error:
            raise DataValidationError(
                "x_values must contain numeric values, got {!r}".format(value)
            ) from error
        if not math.isfinite(numeric):
            raise DataValidationError(
                "x_values must contain finite values, got {!r}".format(value)
            )
        labels.append("{:g}".format(numeric))
    return labels


def _tex_label(label: object) -> str:
    """Escape bare percent signs for the shared TeX-enabled paper style."""
    return re.sub(r"(?<!\\)%", r"\\%", str(label))


def _panel_matrix(panel: SweepPanel) -> tuple[tuple[float, ...], ...]:
    """Validate and normalize a panel's case-by-method values."""
    try:
        matrix = tuple(tuple(float(value) for value in case) for case in panel.values)
    except (TypeError, ValueError) as error:
        raise DataValidationError(
            "panel {!r} has nonnumeric values".format(panel.key)
        ) from error
    if len(matrix) != len(panel.x_values):
        raise DataValidationError(
            "panel {!r} has {} value cases for {} x values".format(
                panel.key,
                len(matrix),
                len(panel.x_values),
            )
        )
    method_count = len(config.METHOD_SPECS)
    if any(len(case) != method_count for case in matrix):
        raise DataValidationError(
            "panel {!r} must provide {} values per x case".format(
                panel.key,
                method_count,
            )
        )
    if any(not math.isfinite(value) or value < 0 for case in matrix for value in case):
        raise DataValidationError(
            "panel {!r} contains a nonfinite or negative value".format(panel.key)
        )
    return matrix


def build_figure(panel: SweepPanel, *, ymax: float | None = None):
    """Plot packet loss against offered load for the four ablation methods."""
    matrix = _panel_matrix(panel)
    styles = config.line_styles()
    labels = _x_labels(panel.x_values)
    with mpl.rc_context():
        plot = myplot.LinePointPlot()
        try:
            for method_index, (method, label) in enumerate(config.METHOD_SPECS):
                heights = tuple(case[method_index] for case in matrix)
                plot.plot(panel.x_values, heights, label=label, **styles[method])
            plot.ax.set_xticks(panel.x_values, labels)
            plot.ax.legend()
            plot.ax.set_xlabel(_tex_label(panel.xlabel))
            plot.ax.set_ylabel(_tex_label("Packet Loss Rate (%)"))
            data_max = max(map(max, matrix))
            upper = max(data_max * 1.25, 1.0) if ymax is None else float(ymax)
            if not math.isfinite(upper) or upper <= 0:
                raise DataValidationError(
                    "panel {!r} has an invalid y-axis upper bound".format(panel.key)
                )
            if upper < data_max:
                raise DataValidationError(
                    "panel {!r} y-axis upper bound {} is below data maximum {}".format(
                        panel.key,
                        upper,
                        data_max,
                    )
                )
            plot.ax.set_ylim(0, upper)
            myplot.compact_line_legend(plot.ax)
            return plot.fig, plot.ax
        except BaseException:
            plt.close(plot.fig)
            raise


def _validate_aux_dir(output_dir: Path, aux_dir: Path | None) -> None:
    if aux_dir is None:
        return
    auxiliary = aux_dir.resolve()
    for publication_dir in (output_dir.resolve(), config.DEFAULT_OUTPUT_DIR.resolve()):
        if auxiliary == publication_dir or publication_dir in auxiliary.parents:
            raise ValueError(
                "--aux-dir must be outside the PDF output directory and figures/"
            )


def _auxiliary_records(panels: Sequence[SweepPanel]) -> list[dict[str, object]]:
    records = []
    method_specs = tuple(config.METHOD_SPECS)
    for panel in panels:
        matrix = _panel_matrix(panel)
        for x_value, values, sources in zip(panel.x_values, matrix, panel.sources):
            for (method, label), value, source in zip(method_specs, values, sources, strict=True):
                records.append({
                    "panel": panel.key,
                    "workload": panel.conditions.get("workload"),
                    "metric": panel.conditions.get("metric"),
                    "x_value": x_value,
                    "method": method,
                    "label": label,
                    "value": value,
                    "plotted_value": value,
                    "source": json.dumps(source, sort_keys=True),
                })
    return records


def render_figures(
    data_dir=config.DEFAULT_DATA_DIR,
    output_dir=config.DEFAULT_OUTPUT_DIR,
    *,
    loads=config.DEFAULT_LOADS,
    aux_dir=None,
):
    """Render the SNDlib and MAWI packet-loss panels."""
    output_dir = Path(output_dir).expanduser()
    aux_dir = Path(aux_dir).expanduser() if aux_dir is not None else None
    _validate_aux_dir(output_dir, aux_dir)
    panels = load_sweep_panels(data_dir, loads=loads)
    if not panels:
        raise DataValidationError("the sweep contains no panels")

    built = []
    try:
        for panel in panels:
            built.append((panel, *build_figure(panel)))

        output_dir.mkdir(parents=True, exist_ok=True)
        if aux_dir is not None:
            aux_dir.mkdir(parents=True, exist_ok=True)
        outputs = []
        for panel, fig, _ in built:
            output = output_dir / "{}.pdf".format(panel.key)
            myplot.savefig(fig, output, fixed_canvas=True)
            outputs.append(output)
            if aux_dir is not None:
                myplot.savefig(fig, aux_dir / "{}.png".format(panel.key), fixed_canvas=True)

        if aux_dir is not None:
            records = _auxiliary_records(panels)
            with (aux_dir / "values.csv").open("w", newline="", encoding="utf-8") as stream:
                writer = csv.DictWriter(stream, fieldnames=tuple(records[0]))
                writer.writeheader()
                writer.writerows(records)
            (aux_dir / "provenance.json").write_text(
                json.dumps(
                    {
                        "panels": [asdict(panel) for panel in panels],
                        "normalization": "Backbone packet loss is unnormalized.",
                        "steps": records,
                        "uncertainty": "No across-run confidence intervals.",
                    },
                    indent=2,
                ) + "\n",
                encoding="utf-8",
            )
        return outputs
    finally:
        for _, fig, _ in built:
            plt.close(fig)


def _parser():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--data-dir", type=Path, default=config.DEFAULT_DATA_DIR)
    parser.add_argument("--output-dir", type=Path, default=config.DEFAULT_OUTPUT_DIR)
    parser.add_argument("--aux-dir", type=Path)
    parser.add_argument("--loads", type=float, nargs="+", default=None)
    # Keep the single-load alias.
    parser.add_argument("--load", type=float, default=None, help=argparse.SUPPRESS)
    return parser


def main(argv=None):
    parser = _parser()
    args = parser.parse_args(argv)
    if args.loads is not None and args.load is not None:
        parser.error("use either --loads or --load, not both")
    loads = (args.load,) if args.load is not None else (
        tuple(args.loads) if args.loads is not None else config.DEFAULT_LOADS
    )
    try:
        outputs = render_figures(
            args.data_dir,
            args.output_dir,
            loads=loads,
            aux_dir=args.aux_dir,
        )
    except (DataValidationError, OSError, ValueError) as error:
        parser.error(str(error))
    for output in outputs:
        print(output)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
