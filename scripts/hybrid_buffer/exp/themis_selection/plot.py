"""Export twelve independent panels from authoritative ns-3 observations."""

from __future__ import annotations

import argparse
import copy
import csv
import json
from dataclasses import asdict
from pathlib import Path

import matplotlib.pyplot as plt
import scripts.lib.py.plot.plot as myplot
from scripts.hybrid_buffer.exp.backbone.config import DEFAULT_DATA_DIR
from scripts.hybrid_buffer.exp.backbone.themis_sweep import load_sweep
from scripts.hybrid_buffer.exp.ns3_ai import load_observation, normalized_cct
from . import config


def load_data(data_dir):
    """Keep all individual observations; never average missing cases."""
    backbone = load_sweep(data_dir, require_original=True, extra_variants=config.BACKBONE_EXTRA)
    source = {"backbone": [asdict(p) for p in backbone], "ai_cct": []}
    values = {}
    ai_points = []
    for pair in (config.ORIGINAL, *config.PLOTTED_PAIRS):
        method = config.ORIGINAL if pair == config.ORIGINAL else config.key(pair)
        curves = {}
        for workload, metric in (("sndlib", "sndlib-loss"), ("mawi-trace", "mawi-loss")):
            points = [p for p in backbone if p.method_key == method and p.workload == workload]
            if sorted(p.offered_load_percent for p in points) != list(config.LOADS):
                raise ValueError(f"Incomplete load coverage: {workload}/{method}")
            curves[metric] = [p.packet_loss_percent for p in sorted(points, key=lambda p: p.offered_load_percent)]
        # Load every selected combination from the current group-64 sweep.
        # The reader rejects missing or incomplete collective results.
        if pair == config.ORIGINAL or pair in config.AI_AVAILABLE:
            cct = []
            for size in config.MESSAGE_SIZES:
                obs = load_observation(data_dir, config.TOPOLOGY, 64, size, method, method)
                ai_points.append(obs)
                cct.append(obs.max_cct_ms)
            curves["ai64-max-cct"] = cct
        values[pair] = curves
    source["ai_cct"] = [asdict(point) for point in ai_points]
    ratios = normalized_cct(ai_points, "normalized-max", config.ORIGINAL)
    for pair, curves in values.items():
        if "ai64-max-cct" in curves:
            method = config.ORIGINAL if pair == config.ORIGINAL else config.key(pair)
            curves["ai64-normalized-max-cct"] = [
                ratios[64, size, method] for size in config.MESSAGE_SIZES
            ]
    return values, source


def plotted_values(values, pair, group, metric):
    field = "ai64-normalized-max-cct" if metric == "ai64-max-cct" else metric
    return values[pair][field]


def comparison_styles(pairs, metric):
    """Use the shared styles and keep the 8/0.25 style across all panels."""
    pairs = tuple(pairs)
    factory = (
        myplot.comparison_bar_styles
        if metric == "ai64-max-cct"
        else myplot.comparison_line_styles
    )
    if config.BASELINE in pairs:
        style_order = (
            config.ORIGINAL,
            config.BASELINE,
            *(pair for pair in pairs if pair not in (config.ORIGINAL, config.BASELINE)),
        )
    else:
        style_order = pairs
    shared_styles = factory(style_order, skip_first_color=False)
    if metric != "ai64-max-cct":
        for index, pair in enumerate(style_order):
            shared_styles[pair].update(copy.deepcopy(myplot.markerstyles[index]))
    else:
        # Override positional defaults with the semantic shared fill style,
        # including solid fill and no hatch when the template omits them.
        for style in shared_styles.values():
            style.setdefault("hatch", "")
            style.setdefault("fill", True)
    return {pair: shared_styles[pair] for pair in pairs}


def build_figure(values, group, metric):
    pairs = config.series(group, metric)
    ai = metric.startswith("ai64")
    x = config.MESSAGE_SIZES if ai else config.LOADS
    if ai:
        styles = comparison_styles(pairs, metric)
        plot = myplot.BarPlot()
        for pair in pairs:
            plot.insert_yvals(plotted_values(values, pair, group, metric),
                              label=config.legend_label(pair, group), **styles[pair])
        plot.plot(xlabels=[str(v) for v in x])
    else:
        styles = comparison_styles(pairs, metric)
        plot = myplot.LinePointPlot()
        for pair in pairs:
            plot.plot(x, plotted_values(values, pair, group, metric),
                      label=config.legend_label(pair, group), **styles[pair])
        plot.ax.set_xlim(min(x) - 3, max(x) + 3)
        plot.ax.set_xticks(x, [str(v) for v in x])
    plot.ax.set_xlabel("Message Size (MB)" if ai else r"Load (\%)")
    plot.ax.set_ylabel(config.LABELS[metric])
    all_y = [v for pair in pairs for v in plotted_values(values, pair, group, metric)]
    lower, upper = min(0, min(all_y)), max(all_y)
    span = upper - lower or 1
    plot.ax.set_ylim(lower - (0.08 * span if lower < 0 else 0),
                     upper + (1.0 * span))
    plot.fig.subplots_adjust(**myplot.fixed_canvas_margins)
    legend = myplot.comparison_legend(plot.ax)
    # Reserve only the data-dependent vertical space needed by the shared legend.
    plot.fig.canvas.draw()
    legend_bottom = legend.get_window_extent(plot.fig.canvas.get_renderer()).y0
    safe_fraction = (legend_bottom - plot.ax.bbox.y0) / plot.ax.bbox.height - 0.03
    if safe_fraction > 0 and upper > plot.ax.get_ylim()[0]:
        bottom = plot.ax.get_ylim()[0]
        plot.ax.set_ylim(bottom, bottom + (upper - bottom) / safe_fraction)
    return plot.fig


def render(data_dir, output_dir, aux_dir=None):
    if aux_dir is not None:
        for forbidden in (output_dir.resolve(), Path("figures").resolve()):
            if aux_dir.resolve().is_relative_to(forbidden):
                raise ValueError("Auxiliary output must be outside publication figures")
        aux_dir.mkdir(parents=True, exist_ok=True)
    values, source = load_data(data_dir)
    output_dir.mkdir(parents=True, exist_ok=True)
    records, outputs = [], []
    aligned_groups = tuple(
        tuple(
            f"themis-selection-{group}-{metric}.pdf"
            for group in config.GROUPS
        )
        for metric in config.METRICS
    )
    figures = []
    with myplot.aligned_exports(aligned_groups, fixed_canvas=True):
        with plt.style.context(str(Path(myplot.__file__).with_name(myplot.style_fname))):
            for group in config.GROUPS:
                for metric in config.METRICS:
                    fig = build_figure(values, group, metric)
                    figures.append(fig)
                    output = output_dir / f"themis-selection-{group}-{metric}.pdf"
                    myplot.savefig(fig, output, fixed_canvas=True)
                    outputs.append(output)
                    for pair in config.series(group, metric):
                        x = config.MESSAGE_SIZES if metric.startswith("ai64") else config.LOADS
                        for condition, absolute, baseline, displayed in zip(x, values[pair][metric], values[config.normalization_reference(metric)][metric], plotted_values(values, pair, group, metric)):
                            records.append(dict(group=group, metric=metric, configuration=config.label(pair),
                                                condition=condition, absolute_value=absolute,
                                                baseline_configuration=config.label(config.normalization_reference(metric)),
                                                baseline_value=baseline, plotted_value=displayed))
    # PNGs are rendered from final PDFs so they share the inspected layout.
    for fig in figures:
        plt.close(fig)
    if aux_dir is not None:
        import subprocess
        for output in outputs:
            subprocess.run(["pdftoppm", "-scale-to", "1000", "-png", "-singlefile",
                            str(output), str(aux_dir / output.stem)], check=True, capture_output=True)
        (aux_dir / "provenance.json").write_text(json.dumps(source, indent=2) + "\n")
        with (aux_dir / "plotted-data.csv").open("w", newline="") as stream:
            writer = csv.DictWriter(stream, fieldnames=list(records[0]))
            writer.writeheader()
            writer.writerows(records)
        (aux_dir / "curves.json").write_text(json.dumps(
            {config.label(pair): metrics for pair, metrics in values.items()}, indent=2) + "\n")
    return outputs


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--data-dir", type=Path, default=DEFAULT_DATA_DIR)
    parser.add_argument("--output-dir", type=Path, default=Path("figures"))
    parser.add_argument("--aux-dir", type=Path)
    args = parser.parse_args()
    for output in render(args.data_dir, args.output_dir, args.aux_dir):
        print(output)


if __name__ == "__main__":
    main()
