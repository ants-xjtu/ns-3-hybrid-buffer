"""Plot mean and worst switch packet loss versus AllToAllV message size."""
from __future__ import annotations

import argparse
import csv
import json
import math
from dataclasses import asdict
from pathlib import Path
from typing import Sequence

import matplotlib as mpl
import matplotlib.pyplot as plt

import scripts.lib.py.plot.plot as myplot
from scripts.hybrid_buffer.exp import themis_variants
from scripts.hybrid_buffer.exp.leaf_spine_ai import config
from scripts.hybrid_buffer.exp.leaf_spine_ai.loss_data import load_loss_observation
from scripts.hybrid_buffer.exp.ns3_ai import DataValidationError


# The current AI workload refresh has complete switch counters for these four
# message sizes.  Keep this grid separate from the legacy six-size comparison,
# whose output contract remains unchanged.
THEMIS_SWEEP_MESSAGE_SIZES_MB = config.THEMIS_SWEEP_MESSAGE_SIZES_MB
THEMIS_SWEEP_SWAP_INS = tuple(config.THEMIS_SWEEP_SWAP_INS)


def load_comparison(data_dir, topology, groups, sizes, themis):
    for name, values in (("groups", groups), ("message sizes", sizes)):
        if not values or len(set(values)) != len(values) or any(x <= 0 for x in values):
            raise DataValidationError(f"{name} must be unique positive integers")
    if list(sizes) != sorted(sizes):
        raise DataValidationError("message sizes must be increasing")
    for value in (topology, themis):
        if not value or Path(value).name != value or value in (".", ".."):
            raise DataValidationError("topology and Themis must name exact directories")
    return tuple(load_loss_observation(Path(data_dir), topology, group, size, key,
                                      themis if key == "themis" else key)
                 for group in groups for size in sizes for key, _ in config.LOSS_METHOD_SPECS)


def build_figure(observations, group, sizes, metric):
    lookup = {(p.group_size, p.message_size_mb, p.method_key): p for p in observations}
    styles = config.method_styles()
    with mpl.rc_context(fname=str(Path(myplot.__file__).with_name(myplot.style_fname))):
        chart = myplot.BarPlot()
        maximum = 0.0
        for key, label in config.LOSS_METHOD_SPECS:
            values = [getattr(lookup[group, size, key], config.LOSS_METRICS[metric]) for size in sizes]
            maximum = max(maximum, max(values))
            chart.insert_yvals(values, label=label, **styles[key])
        chart.plot(xlabels=[str(size) for size in sizes])
        axis = chart.axes[0]
        axis.set_xlabel("Message Size (MB)")
        axis.set_ylabel(r"Packet Loss Rate (\%)")
        myplot.inside_bar_comparison_legend(axis)
        return chart.fig


def _validate_sweep_values(
    groups: Sequence[int],
    message_sizes_mb: Sequence[int],
    swap_ins: Sequence[float],
) -> tuple[tuple[int, ...], tuple[int, ...], tuple[float, ...]]:
    """Validate the Themis packet-loss parameter grid before reading data."""
    groups = tuple(groups)
    message_sizes_mb = tuple(message_sizes_mb)
    swap_ins = tuple(swap_ins)
    for label, values in (("groups", groups), ("message sizes", message_sizes_mb)):
        if (
            not values
            or len(set(values)) != len(values)
            or any(
                not isinstance(value, int)
                or isinstance(value, bool)
                or value <= 0
                for value in values
            )
        ):
            raise DataValidationError(f"{label} must be unique positive integers")
    if message_sizes_mb != tuple(sorted(message_sizes_mb)):
        raise DataValidationError("message sizes must be increasing")
    if (
        not swap_ins
        or len(set(swap_ins)) != len(swap_ins)
        or any(not isinstance(value, (int, float)) or isinstance(value, bool)
               or not math.isfinite(value) or value <= 0 for value in swap_ins)
        or any(value not in themis_variants.SWAP_INS for value in swap_ins)
    ):
        raise DataValidationError(
            "swap-ins must be unique positive values from "
            f"{themis_variants.SWAP_INS}"
        )
    return groups, message_sizes_mb, swap_ins


def _series_specs(swap_ins: Sequence[float]) -> tuple[tuple[str, str], ...]:
    """Return Original Themis once, followed by selected fixed-swap-in variants."""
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
    data_dir: Path | str = config.DEFAULT_DATA_DIR,
    *,
    topology: str = config.DEFAULT_TOPOLOGY,
    groups: Sequence[int] = config.DEFAULT_GROUPS,
    message_sizes_mb: Sequence[int] = THEMIS_SWEEP_MESSAGE_SIZES_MB,
    swap_ins: Sequence[float] = THEMIS_SWEEP_SWAP_INS,
):
    """Load complete switch-loss observations for the selected Themis grid.

    The source method selects the exact BM in the AI workload summary.
    """
    groups, message_sizes_mb, swap_ins = _validate_sweep_values(
        groups, message_sizes_mb, swap_ins,
    )
    if not topology or Path(topology).name != topology or topology in (".", ".."):
        raise DataValidationError("--topology must name one result directory")

    specs = _series_specs(swap_ins)
    data_dir = Path(data_dir).expanduser()
    observations = []
    for group in groups:
        for message_size_mb in message_sizes_mb:
            for key, _label in specs:
                observations.append(
                    load_loss_observation(
                        data_dir,
                        topology,
                        group,
                        message_size_mb,
                        key,
                        key,
                    )
                )
    return tuple(observations)


# ``load_themis_sweep`` is a descriptive alias for callers that distinguish
# this mode from the legacy five-method loader.
load_themis_sweep = load_sweep


def _sweep_lookup(observations):
    lookup = {}
    for point in observations:
        key = (point.group_size, point.message_size_mb, point.method_key)
        if key in lookup:
            raise DataValidationError(f"duplicate loss observation for {key}")
        lookup[key] = point
    return lookup


def build_sweep_figure(
    observations,
    group: int,
    swap_in: float,
    metric: str,
    message_sizes_mb: Sequence[int],
):
    """Build one direct-percent loss panel at a fixed group and swap-in."""
    if metric not in config.LOSS_METRICS:
        raise DataValidationError(
            f"metric must be one of {tuple(config.LOSS_METRICS)}"
        )
    if swap_in not in themis_variants.SWAP_INS:
        raise DataValidationError(
            f"swap-in must be one of {themis_variants.SWAP_INS}"
        )
    message_sizes_mb = tuple(message_sizes_mb)
    if (
        not message_sizes_mb
        or len(set(message_sizes_mb)) != len(message_sizes_mb)
        or any(
            not isinstance(value, int)
            or isinstance(value, bool)
            or value <= 0
            for value in message_sizes_mb
        )
        or message_sizes_mb != tuple(sorted(message_sizes_mb))
    ):
        raise DataValidationError("message sizes must be unique positive integers in increasing order")

    specs = themis_variants.series_specs(swap_in)
    keys = tuple(key for key, _label in specs)
    styles = myplot.comparison_bar_styles(keys, skip_first_color=True)
    lookup = _sweep_lookup(observations)
    field = config.LOSS_METRICS[metric]
    style_path = Path(myplot.__file__).with_name(myplot.style_fname)
    with mpl.rc_context(fname=str(style_path)):
        chart = myplot.BarPlot()
        try:
            maximum = 0.0
            for key, label in specs:
                try:
                    values = [
                        getattr(lookup[(group, size, key)], field)
                        for size in message_sizes_mb
                    ]
                except KeyError as error:
                    raise DataValidationError(
                        f"missing Themis loss observation for "
                        f"group={group}, message size={message_sizes_mb}, swap-in={swap_in}"
                    ) from error
                maximum = max(maximum, max(values))
                chart.insert_yvals(values, label=label, **styles[key])
            chart.plot(xlabels=[f"{size:g}" for size in message_sizes_mb])
            axis = chart.axes[0]
            axis.set_xlabel("Message size (MB)")
            axis.set_ylabel(r"Packet loss rate (\%)")
            axis.set_ylim(0, maximum * 2.6 if maximum else 1)
            return chart.fig
        except Exception:
            plt.close(chart.fig)
            raise


# Match the naming used by the CCT sweep module while keeping the legacy
# ``build_figure`` entry point untouched.
build_themis_figure = build_sweep_figure


def _validate_aux_dir(aux_dir: Path | None, output_dir: Path) -> Path | None:
    if aux_dir is None:
        return None
    aux_dir = Path(aux_dir).expanduser()
    auxiliary = aux_dir.resolve()
    repository_figures = Path(__file__).resolve().parents[4] / "figures"
    publication_dirs = (
        Path(output_dir).expanduser().resolve(),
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


def _write_sweep_auxiliary_outputs(
    aux_dir: Path,
    observations,
    outputs,
    *,
    topology: str,
    groups: Sequence[int],
    message_sizes_mb: Sequence[int],
    swap_ins: Sequence[float],
) -> None:
    """Write opt-in loss rates and source row numbers for the sweep."""
    labels = dict(_series_specs(swap_ins))
    rows = []
    for point in observations:
        parsed = themis_variants.parse_variant(point.method_key)
        row = asdict(point)
        row.update(
            {
                "series_label": labels[point.method_key],
                "swap_in": "" if parsed is None else parsed[0],
                "swap_out": "" if parsed is None else parsed[1],
                "parameter_source_method": point.source_method,
            }
        )
        rows.append(row)

    aux_dir.mkdir(parents=True, exist_ok=True)
    fields = tuple(rows[0])
    with (aux_dir / "source-data.csv").open("w", newline="") as stream:
        writer = csv.DictWriter(stream, fieldnames=fields)
        writer.writeheader()
        writer.writerows(rows)

    provenance = {
        "artifact": "leaf-spine-ai-themis-parameter-packet-loss",
        "topology": topology,
        "groups": list(groups),
        "message_sizes_mb": list(message_sizes_mb),
        "swap_ins": list(swap_ins),
        "swap_outs": list(themis_variants.SWAP_OUTS),
        "series_order_by_swap_in": {
            str(swap_in): list(themis_variants.series_specs(swap_in))
            for swap_in in swap_ins
        },
        "statistics": {
            "switch": "100 * dropped_pkts / arrived_pkts",
            "average": "unweighted arithmetic mean over all leaf and spine switch percentages",
            "worst": "maximum individual leaf or spine switch percentage",
        },
        "normalization": "none; values are direct packet-loss percentages",
        "source_identity": "source_method is the exact BM in the AI workload summary",
        "outputs": [str(path.resolve()) for path in outputs],
        "observations": rows,
    }
    (aux_dir / "provenance.json").write_text(
        json.dumps(provenance, indent=2) + "\n"
    )


def render_themis_sweep(
    data_dir: Path | str = config.DEFAULT_DATA_DIR,
    output_dir: Path | str = config.DEFAULT_OUTPUT_DIR,
    *,
    topology: str = config.DEFAULT_TOPOLOGY,
    groups: Sequence[int] = config.DEFAULT_GROUPS,
    message_sizes_mb: Sequence[int] = THEMIS_SWEEP_MESSAGE_SIZES_MB,
    swap_ins: Sequence[float] = THEMIS_SWEEP_SWAP_INS,
    aux_dir: Path | None = None,
) -> list[Path]:
    """Render average and worst direct-percent panels for every Themis swap-in."""
    groups, message_sizes_mb, swap_ins = _validate_sweep_values(
        groups, message_sizes_mb, swap_ins,
    )
    output_dir = Path(output_dir).expanduser()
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
                for metric in config.LOSS_METRICS:
                    fig = build_sweep_figure(
                        observations,
                        group,
                        swap_in,
                        metric,
                        message_sizes_mb,
                    )
                    stem = (
                        f"leaf-spine-ai-group-{group}-themis-sweep-"
                        f"i{themis_variants.token(swap_in)}-{metric}-packet-loss"
                    )
                    try:
                        output = output_dir / f"{stem}.pdf"
                        myplot.savefig(fig, output, fixed_canvas=True)
                        outputs.append(output)
                        if aux_dir is not None:
                            myplot.savefig(
                                fig,
                                aux_dir / f"{stem}.png",
                                fixed_canvas=True,
                            )
                    finally:
                        plt.close(fig)
    if aux_dir is not None:
        _write_sweep_auxiliary_outputs(
            aux_dir,
            observations,
            outputs,
            topology=topology,
            groups=groups,
            message_sizes_mb=message_sizes_mb,
            swap_ins=swap_ins,
        )
    return outputs


def render_figures(data_dir=config.DEFAULT_DATA_DIR, output_dir=config.DEFAULT_OUTPUT_DIR, *,
                   topology=config.DEFAULT_TOPOLOGY, groups=config.DEFAULT_GROUPS,
                   message_sizes_mb=config.LOSS_MESSAGE_SIZES_MB,
                   themis=config.DEFAULT_THEMIS_KEY, aux_dir=None):
    output_dir = Path(output_dir).expanduser()
    if aux_dir is not None:
        aux_dir = Path(aux_dir).expanduser()
        for root in (output_dir.resolve(), config.DEFAULT_OUTPUT_DIR.resolve(),
                     Path(__file__).resolve().parents[4] / "figures"):
            if aux_dir.resolve().is_relative_to(root):
                raise DataValidationError("aux-dir must be outside publication output directories")
    points = load_comparison(Path(data_dir).expanduser(), topology, groups, message_sizes_mb, themis)
    output_dir.mkdir(parents=True, exist_ok=True)
    if aux_dir is not None:
        aux_dir.mkdir(parents=True, exist_ok=True)
    outputs = []
    panel_pairs = tuple(
        tuple(f"leaf-spine-ai-group-{group}-{metric}-packet-loss.pdf"
              for metric in config.LOSS_METRICS)
        for group in groups
    )
    # Match both PDF bounds and axes geometry before LaTeX scales the panels.
    with myplot.aligned_exports(panel_pairs):
        for group in groups:
            for metric in config.LOSS_METRICS:
                stem = f"leaf-spine-ai-group-{group}-{metric}-packet-loss"
                fig = build_figure(points, group, message_sizes_mb, metric)
                try:
                    output = output_dir / f"{stem}.pdf"
                    myplot.savefig(fig, output, fixed_canvas=True)
                    outputs.append(output)
                    if aux_dir is not None:
                        myplot.savefig(fig, aux_dir / f"{stem}.png", fixed_canvas=True)
                finally:
                    plt.close(fig)
    if aux_dir is not None:
        rows = [asdict(point) for point in points]
        with (aux_dir / "source-data.csv").open("w", newline="") as stream:
            writer = csv.DictWriter(stream, fieldnames=tuple(rows[0]))
            writer.writeheader()
            writer.writerows(rows)
        provenance = dict(topology=topology, groups=list(groups), message_sizes_mb=list(message_sizes_mb),
                          themis=themis, method_order=config.LOSS_METHOD_SPECS,
                          definition="The mean and maximum use 100*dropped_pkts/arrived_pkts for each leaf and spine with equal weight per switch.",
                          boundary="Per-switch packet arrivals include the traffic counted by the simulator, potentially including ACKs and retransmissions; not end-to-end unique-packet loss or independent-run uncertainty.",
                          outputs=[str(p.resolve()) for p in outputs], observations=rows)
        (aux_dir / "provenance.json").write_text(json.dumps(provenance, indent=2) + "\n")
    return outputs


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--data-dir", type=Path, default=config.DEFAULT_DATA_DIR)
    parser.add_argument("--output-dir", type=Path, default=config.DEFAULT_OUTPUT_DIR)
    parser.add_argument("--topology", default=config.DEFAULT_TOPOLOGY)
    parser.add_argument("--groups", type=int, nargs="+", default=None)
    parser.add_argument("--message-sizes", type=int, nargs="+", default=None)
    parser.add_argument("--themis", default=config.DEFAULT_THEMIS_KEY)
    parser.add_argument(
        "--themis-sweep",
        action="store_true",
        help="render direct-percent packet-loss panels for the Themis parameter grid",
    )
    parser.add_argument(
        "--swap-ins",
        type=float,
        nargs="+",
        metavar="RATIO",
        default=None,
        help=f"fixed Themis swap-in values for --themis-sweep (default: {THEMIS_SWEEP_SWAP_INS})",
    )
    parser.add_argument("--aux-dir", type=Path, help="Opt in to PNG, per-case CSV and JSON outside figures/")
    args = parser.parse_args(argv)
    try:
        groups = args.groups if args.groups is not None else config.DEFAULT_GROUPS
        if args.themis_sweep:
            outputs = render_themis_sweep(
                args.data_dir,
                args.output_dir,
                topology=args.topology,
                groups=groups,
                message_sizes_mb=(
                    args.message_sizes
                    if args.message_sizes is not None
                    else THEMIS_SWEEP_MESSAGE_SIZES_MB
                ),
                swap_ins=(
                    args.swap_ins
                    if args.swap_ins is not None
                    else THEMIS_SWEEP_SWAP_INS
                ),
                aux_dir=args.aux_dir,
            )
        else:
            if args.swap_ins is not None:
                parser.error("--swap-ins requires --themis-sweep")
            outputs = render_figures(
                args.data_dir,
                args.output_dir,
                topology=args.topology,
                groups=groups,
                message_sizes_mb=(
                    args.message_sizes
                    if args.message_sizes is not None
                    else config.LOSS_MESSAGE_SIZES_MB
                ),
                themis=args.themis,
                aux_dir=args.aux_dir,
            )
    except DataValidationError as error:
        parser.error(str(error))
    for output in outputs:
        print(output)


if __name__ == "__main__":
    main()
