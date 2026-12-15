"""Render collective completion times from the leaf-spine AI workload summary."""

from __future__ import annotations

import argparse
import csv
import json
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
from scripts.hybrid_buffer.exp.leaf_spine_ai import config
from scripts.hybrid_buffer.exp.leaf_spine_ai.themis_sweep import render_themis_sweep


def load_comparison(
    data_dir: Path = config.DEFAULT_DATA_DIR,
    *,
    topology: str = config.DEFAULT_TOPOLOGY,
    groups: Sequence[int] = config.DEFAULT_GROUPS,
    message_sizes_mb: Sequence[int] = config.DEFAULT_MESSAGE_SIZES_MB,
    themis: str = config.DEFAULT_THEMIS_KEY,
) -> tuple[CctObservation, ...]:
    """Validate every requested input before emitting any figures."""
    for label, values in (("groups", groups), ("message sizes", message_sizes_mb)):
        if not values or len(set(values)) != len(values) or any(value <= 0 for value in values):
            raise DataValidationError(f"{label} must be unique positive integers")
    if not themis or Path(themis).name != themis or themis in (".", ".."):
        raise DataValidationError("--themis must name one result directory")
    if not topology or Path(topology).name != topology or topology in (".", ".."):
        raise DataValidationError("--topology must name one result directory")
    return tuple(
        load_observation(
            data_dir.expanduser(), topology, group, size, key,
            themis if key == "themis" else key,
        )
        for group in groups
        for size in message_sizes_mb
        for key, _ in config.METHOD_SPECS
    )


def build_figure(observations, group, message_sizes_mb, metric, x_values, x_label):
    """Compare message sizes at one fixed group size."""
    return _build_case_figure(
        observations, [(group, size) for size in message_sizes_mb], metric, x_values, x_label,
    )


def build_group_figure(observations, groups, message_size_mb, metric):
    """Compare group sizes at one fixed message size."""
    figure = _build_case_figure(
        observations, [(group, message_size_mb) for group in groups], metric,
        [f"A2Av\n{group}" if len(groups) > 3 else f"A2Av-{group}" for group in groups], "",
    )
    return figure


def _build_case_figure(observations, cases, metric, x_values, x_label):
    """Render explicit (group, message size) cases with the shared bar style."""
    lookup = {(point.group_size, point.message_size_mb, point.method_key): point
              for point in observations}
    styles = config.method_styles()
    normalized = (normalized_cct(observations, metric, "bbm")
                  if metric.startswith("normalized-") else None)
    with mpl.rc_context():
        plot = myplot.BarPlot()
        try:
            maximum = 0.0
            for key, label in config.METHOD_SPECS:
                heights = [normalized[(group, size, key)] if normalized is not None
                           else getattr(lookup[(group, size, key)], config.METRICS[metric])
                           for group, size in cases]
                maximum = max(maximum, max(heights))
                plot.insert_yvals(heights, label=label, **styles[key])
            plot.plot(xlabels=[value if isinstance(value, str) else f"{value:g}" for value in x_values])
            plot.ax.set_xlabel(x_label)
            plot.ax.set_ylabel("Normalized CCT" if normalized is not None else "CCT (ms)")
            # Fit the legend inside without obscuring any comparison bars.
            myplot.inside_bar_comparison_legend(plot.ax)
            return plot.fig
        except Exception:
            plt.close(plot.fig)
            raise


def render_figures(
    data_dir: Path = config.DEFAULT_DATA_DIR,
    output_dir: Path = config.DEFAULT_OUTPUT_DIR,
    *,
    topology: str = config.DEFAULT_TOPOLOGY,
    groups: Sequence[int] | None = None,
    message_sizes_mb: Sequence[int] = config.DEFAULT_MESSAGE_SIZES_MB,
    sweep: str = "message-size",
    message_size_mb: int = config.DEFAULT_MESSAGE_SIZE_MB,
    themis: str = config.DEFAULT_THEMIS_KEY,
    aux_dir: Path | None = None,
) -> list[Path]:
    if sweep not in ("message-size", "group"):
        raise DataValidationError("sweep must be message-size or group")
    if groups is None:
        groups = config.DEFAULT_GROUP_SWEEP_GROUPS if sweep == "group" else config.DEFAULT_GROUPS
    if sweep == "group":
        message_sizes_mb = (message_size_mb,)
    x_values = tuple(groups if sweep == "group" else message_sizes_mb)
    output_dir = output_dir.expanduser()
    if aux_dir is not None:
        aux_dir = aux_dir.expanduser()
        auxiliary = aux_dir.resolve()
        repository_figures = Path(__file__).resolve().parents[4] / "figures"
        publication_dirs = (
            output_dir.resolve(),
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
    observations = load_comparison(
        data_dir, topology=topology, groups=groups,
        message_sizes_mb=message_sizes_mb, themis=themis,
    )
    output_dir.mkdir(parents=True, exist_ok=True)
    if aux_dir is not None:
        aux_dir.mkdir(parents=True, exist_ok=True)
    outputs = []
    style_path = Path(myplot.__file__).with_name(myplot.style_fname)
    with plt.style.context(str(style_path)):
        panels = (None,) if sweep == "group" else groups
        for group in panels:
            for metric in config.METRICS:
                if sweep == "group":
                    stem = f"leaf-spine-ai-msg{message_size_mb}mb-group-{metric}-cct"
                    fig = build_group_figure(observations, groups, message_size_mb, metric)
                else:
                    stem = f"leaf-spine-ai-group-{group}-{metric}-cct"
                    fig = build_figure(observations, group, message_sizes_mb, metric, x_values, "Message Size (MB)")
                try:
                    output = output_dir / f"{stem}.pdf"
                    myplot.savefig(fig, output, fixed_canvas=True)
                    outputs.append(output)
                    if aux_dir is not None:
                        myplot.savefig(fig, aux_dir / f"{stem}.png", fixed_canvas=True)
                finally:
                    plt.close(fig)
    if aux_dir is not None:
        normalized_average = normalized_cct(observations, "normalized-average", "bbm")
        normalized_max = normalized_cct(observations, "normalized-max", "bbm")
        baselines = {(point.group_size, point.message_size_mb): point.summary_row
                     for point in observations if point.method_key == "bbm"}
        rows = [dict(asdict(point), x_value=point.group_size if sweep == "group" else point.message_size_mb,
                     normalized_average_cct=normalized_average[(point.group_size, point.message_size_mb, point.method_key)],
                     normalized_max_cct=normalized_max[(point.group_size, point.message_size_mb, point.method_key)],
                     normalization_summary_row=baselines[(point.group_size, point.message_size_mb)])
                for point in observations]
        with (aux_dir / "source-data.csv").open("w", newline="") as stream:
            writer = csv.DictWriter(stream, fieldnames=tuple(rows[0]))
            writer.writeheader()
            writer.writerows(rows)
        provenance = {
            "topology": topology, "groups": list(groups), "message_sizes_mb": list(message_sizes_mb),
            "themis": themis, "method_order": config.METHOD_SPECS,
            "sweep": sweep, "fixed_message_size_mb": message_size_mb if sweep == "group" else None,
            "x_axis": "group_size" if sweep == "group" else "message_size_mb", "x_values": x_values,
            "x_tick_labels": [f"A2Av\n{group}" if len(groups) > 3 else f"A2Av-{group}" for group in groups] if sweep == "group" else [f"{size:g}" for size in message_sizes_mb],
            "statistics": "Arithmetic mean and maximum over complete collective jct_ns rows, divided by 1e6.",
            "normalization": "Mean / BBM mean and max / BBM max, each at the same group size and message size; BBM = 1; dimensionless, lower is better.",
            "outputs": [str(path.resolve()) for path in outputs], "observations": rows,
        }
        (aux_dir / "provenance.json").write_text(json.dumps(provenance, indent=2) + "\n")
    return outputs


def _parser():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--data-dir", type=Path, default=config.DEFAULT_DATA_DIR,
                        help="root containing leaf-spine-ai-workload (default: %(default)s)")
    parser.add_argument("--output-dir", type=Path, default=config.DEFAULT_OUTPUT_DIR)
    parser.add_argument("--topology", default=config.DEFAULT_TOPOLOGY)
    parser.add_argument("--groups", nargs="+", type=int, default=None)
    parser.add_argument("--sweep", choices=("message-size", "group"), default="message-size",
                        help="vary message size at each group, or vary groups at one fixed message size")
    parser.add_argument(
        "--themis-sweep",
        action="store_true",
        help="render normalized CCT panels for every fixed-swap-in Themis sweep",
    )
    parser.add_argument("--message-sizes", nargs="+", type=int, metavar="MB",
                        help=f"message-size sweep values (default: {config.DEFAULT_MESSAGE_SIZES_MB})")
    parser.add_argument("--message-size", type=int, metavar="MB",
                        help=f"fixed size for --sweep group (default: {config.DEFAULT_MESSAGE_SIZE_MB})")
    parser.add_argument("--themis", default=config.DEFAULT_THEMIS_KEY)
    parser.add_argument("--aux-dir", type=Path,
                        help="opt in to PNG, CSV, and JSON sidecars; use a directory outside figures/ (recommended: results/themis-sweep)")
    return parser


def main(argv=None):
    parser = _parser()
    args = parser.parse_args(argv)
    if args.themis_sweep:
        if args.sweep != "message-size":
            parser.error("--themis-sweep cannot be combined with --sweep group")
        if args.message_size is not None:
            parser.error("--themis-sweep cannot be combined with --message-size")
        try:
            outputs = render_themis_sweep(
                args.data_dir,
                args.output_dir,
                topology=args.topology,
                groups=args.groups if args.groups is not None else config.DEFAULT_GROUPS,
                message_sizes_mb=(
                    args.message_sizes
                    if args.message_sizes is not None
                    else config.DEFAULT_MESSAGE_SIZES_MB
                ),
                aux_dir=args.aux_dir,
            )
        except (ValueError, OSError) as error:
            parser.error(str(error))
        for output in outputs:
            print(output)
        return 0
    if args.sweep == "group" and args.message_sizes is not None:
        parser.error("--sweep group uses --message-size, not --message-sizes")
    if args.sweep == "message-size" and args.message_size is not None:
        parser.error("--message-size requires --sweep group")
    try:
        outputs = render_figures(
            args.data_dir, args.output_dir, topology=args.topology, groups=args.groups,
            message_sizes_mb=args.message_sizes if args.message_sizes is not None else config.DEFAULT_MESSAGE_SIZES_MB,
            sweep=args.sweep,
            message_size_mb=args.message_size if args.message_size is not None else config.DEFAULT_MESSAGE_SIZE_MB,
            themis=args.themis,
            aux_dir=args.aux_dir,
        )
    except (ValueError, OSError) as error:
        parser.error(str(error))
    for output in outputs:
        print(output)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
