"""Plot backbone packet-loss and peak-occupancy summaries."""

from __future__ import annotations

import argparse
import csv
import json
from dataclasses import dataclass
from pathlib import Path
from typing import Iterable, Mapping, Sequence

import matplotlib.pyplot as plt
from matplotlib.axes import Axes
from matplotlib.figure import Figure

import scripts.lib.py.plot.plot as myplot
from scripts.hybrid_buffer.exp.backbone.config import (
    DEFAULT_DATA_DIR,
    DEFAULT_OUTPUT_DIR,
    DEFAULT_THEMIS_KEY,
    WORKLOADS,
)
from scripts.hybrid_buffer.exp.backbone.summary import DataValidationError, load_summary

DEFAULT_AUX_DIR = Path("results/backbone")
METHOD_SPECS = (
    ("bbm", "BBM"),
    ("dt", "DT-Hybrid"),
    ("themis", "Themis"),
    ("occamy", "Occamy-Hybrid"),
    ("pushout", "LQD-Hybrid"),
)
METHOD_COLORS = myplot.INITIAL_COLORS[:len(METHOD_SPECS)]


@dataclass(frozen=True)
class Observation:
    workload: str
    method_key: str
    method_label: str
    offered_load_percent: float
    packet_loss_percent: float
    peak_sram_bytes: float
    peak_dram_bytes: float
    peak_wcache_bytes: float
    source_summary: str
    summary_row: int

    @property
    def peak_sram_mb(self) -> float:
        return self.peak_sram_bytes / 1_000_000

    @property
    def peak_dram_mb(self) -> float:
        return self.peak_dram_bytes / 1_000_000

    @property
    def peak_wcache_mb(self) -> float:
        return self.peak_wcache_bytes / 1_000_000


@dataclass(frozen=True)
class WorkloadData:
    workload: str
    source_summary: Path
    observations: tuple[Observation, ...]
    loads_percent: tuple[float, ...]
    themis_key: str

    def by_method(self, method_key: str) -> tuple[Observation, ...]:
        return tuple(point for point in self.observations if point.method_key == method_key)


def load_workload(
    data_dir: Path | str,
    workload: str,
    themis_key: str = DEFAULT_THEMIS_KEY,
) -> WorkloadData:
    """Load the selected five methods from the authoritative summary table."""
    if workload not in WORKLOADS:
        raise DataValidationError(
            "unknown workload {!r}; expected one of {}".format(workload, ", ".join(WORKLOADS))
        )
    if not themis_key or themis_key in {"bbm", "occamy", "pushout", "dt"}:
        raise DataValidationError(
            "Themis source key must identify a distinct BM, got {!r}".format(
                themis_key
            )
        )

    source_bm_by_method = {
        key: themis_key if key == "themis" else key for key, _ in METHOD_SPECS
    }
    methods = tuple(source_bm_by_method.values())
    rows = load_summary(
        Path(data_dir).expanduser(), workload, methods,
        required=(
            "drop_rate",
            "peak_sram_buffered_bytes",
            "peak_dram_buffered_bytes",
            "peak_wcache_bytes",
        ),
    )
    reference_loads = tuple(sorted({load for _, load in rows}))
    observations: list[Observation] = []
    for method_key, method_label in METHOD_SPECS:
        source_bm = source_bm_by_method[method_key]
        for load in reference_loads:
            row = rows[(source_bm, load)]
            observations.append(
                Observation(
                    workload=workload,
                    method_key=method_key,
                    method_label=method_label,
                    offered_load_percent=load,
                    packet_loss_percent=row.percent("drop_rate"),
                    peak_sram_bytes=row.number("peak_sram_buffered_bytes"),
                    peak_dram_bytes=row.number("peak_dram_buffered_bytes"),
                    peak_wcache_bytes=row.number("peak_wcache_bytes"),
                    source_summary=str(row.source),
                    summary_row=row.line,
                )
            )
    source_summary = rows[(methods[0], reference_loads[0])].source
    return WorkloadData(
        workload=workload,
        source_summary=source_summary,
        observations=tuple(observations),
        loads_percent=reference_loads,
        themis_key=themis_key,
    )


def collect_data(
    data_dir: Path | str,
    workloads: Iterable[str] = WORKLOADS,
    themis_key: str = DEFAULT_THEMIS_KEY,
) -> dict[str, WorkloadData]:
    requested = tuple(workloads)
    if not requested or len(set(requested)) != len(requested):
        raise DataValidationError("workload selection must be nonempty and unique")
    return {workload: load_workload(data_dir, workload, themis_key) for workload in requested}


def _metric_value(point: Observation, metric: str) -> float:
    return getattr(point, metric)


METRICS = (
    ("packet_loss_percent", "packet-loss", r"Packet Loss Rate (\%)"),
    ("peak_sram_mb", "sram-occupancy", "Occupancy (MB)"),
    ("peak_dram_mb", "dram-occupancy", "Occupancy (MB)"),
    ("peak_wcache_mb", "wcache-occupancy", "Occupancy (MB)"),
)


def _apply_axis_style(ax: Axes) -> None:
    ax.minorticks_on()
    ax.grid(
        visible=True,
        axis="both",
        which="major",
        ls=(0, (0.2, 2)),
        linewidth=2,
        alpha=0.8,
    )


def _style_for_method(index: int, label: str) -> dict[str, object]:
    style = dict(myplot.markerstyles[index])
    style.update({
        "color": METHOD_COLORS[index],
        "linestyle": "-",
        "label": label,
        "zorder": 100,
        "clip_on": False,
    })
    return style


def _scales(
    data: Mapping[str, WorkloadData],
) -> tuple[tuple[float, float], dict[str, float]]:
    loads = [
        point.offered_load_percent
        for workload in data.values()
        for point in workload.observations
    ]
    x_min = max(0.0, min(loads) - 5.0)
    x_max = max(loads) + 5.0
    y_max: dict[str, float] = {}
    for metric, _, _ in METRICS:
        maximum = max(
            _metric_value(point, metric)
            for workload in data.values()
            for point in workload.observations
        )
        y_max[metric] = 1.0 if maximum <= 0 else maximum * 1.08
    return (x_min, x_max), y_max


def make_figure(
    workload: WorkloadData,
    metric: str,
    ylabel: str,
    x_limits: tuple[float, float],
    y_max: Mapping[str, float],
) -> Figure:
    """Build one independent metric figure without writing it to disk."""

    style_path = Path(myplot.__file__).with_name(myplot.style_fname)
    plt.style.use(str(style_path))
    fig, ax = plt.subplots()
    _apply_axis_style(ax)
    ax.set_xlim(*x_limits)
    ax.set_xticks(workload.loads_percent)
    ax.set_ylim(0.0, y_max[metric])
    ax.set_ylabel(ylabel)
    ax.set_xlabel(r"Load (\%)")
    for method_index, (method_key, method_label) in enumerate(METHOD_SPECS):
        points = workload.by_method(method_key)
        ax.plot(
            [point.offered_load_percent for point in points],
            [_metric_value(point, metric) for point in points],
            **_style_for_method(method_index, method_label),
        )

    # Plotting follows METHOD_SPECS, so ax.legend() preserves that order while
    # taking all legend appearance and placement settings from the shared style.
    ax.legend()
    # Fixed margins align the eight independent PDFs with legends inside axes.
    fig.subplots_adjust(
        left=0.21,
        right=0.97,
        bottom=0.19,
        top=0.96,
    )
    return fig


def _write_source_csv(workload: WorkloadData, path: Path) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    fields = (
        "workload", "method_key", "method", "offered_load_percent", "packet_loss_percent",
        "peak_sram_mb", "peak_dram_mb", "peak_wcache_mb", "peak_sram_bytes",
        "peak_dram_bytes", "peak_wcache_bytes", "source_summary", "summary_row",
    )
    with path.open("w", newline="", encoding="utf-8") as stream:
        writer = csv.DictWriter(stream, fieldnames=fields)
        writer.writeheader()
        for point in workload.observations:
            writer.writerow({
                "workload": point.workload, "method_key": point.method_key,
                "method": point.method_label, "offered_load_percent": point.offered_load_percent,
                "packet_loss_percent": point.packet_loss_percent,
                "peak_sram_mb": point.peak_sram_mb, "peak_dram_mb": point.peak_dram_mb,
                "peak_wcache_mb": point.peak_wcache_mb,
                "peak_sram_bytes": point.peak_sram_bytes,
                "peak_dram_bytes": point.peak_dram_bytes,
                "peak_wcache_bytes": point.peak_wcache_bytes,
                "source_summary": point.source_summary, "summary_row": point.summary_row,
            })


def _write_provenance(
    workload: WorkloadData,
    path: Path,
    outputs: Mapping[str, Mapping[str, str]],
) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    payload = {
        "schema": 3,
        "workload": workload.workload,
        "source_summary": str(workload.source_summary),
        "themis_source_key": workload.themis_key,
        "method_order": [label for _, label in METHOD_SPECS],
        "method_source_keys": {
            label: workload.themis_key if key == "themis" else key
            for key, label in METHOD_SPECS
        },
        "loads_percent": list(workload.loads_percent),
        "outputs": dict(outputs),
        "normalization": {
            "packet_loss": "100 * summary.drop_rate",
            "occupancy_mb": "summary peak_*_bytes / 1000000",
        },
        "observations": [
            {
                "method": point.method_label, "method_key": point.method_key,
                "load_percent": point.offered_load_percent, "summary_row": point.summary_row,
            }
            for point in workload.observations
        ],
    }
    path.write_text(json.dumps(payload, indent=2, sort_keys=True) + "\n", encoding="utf-8")


def _validate_aux_dir(output_dir: Path, aux_dir: Path | None) -> None:
    if aux_dir is None:
        return
    auxiliary = aux_dir.expanduser().resolve()
    publication_dirs = (
        output_dir.expanduser().resolve(), DEFAULT_OUTPUT_DIR.resolve(),
        (Path(__file__).resolve().parents[4] / "figures").resolve(),
    )
    for publication_dir in publication_dirs:
        try:
            auxiliary.relative_to(publication_dir)
        except ValueError:
            continue
        raise DataValidationError("--aux-dir must be outside the PDF output directory and figures/")


def render_figures(
    data_dir: Path | str = DEFAULT_DATA_DIR,
    output_dir: Path | str = DEFAULT_OUTPUT_DIR,
    workload: str = "all",
    themis_key: str = DEFAULT_THEMIS_KEY,
    aux_dir: Path | str | None = DEFAULT_AUX_DIR,
) -> list[Path]:
    """Render packet-loss and occupancy PDFs from summary CSV files."""
    if workload == "all":
        selected_workloads = WORKLOADS
    elif workload in WORKLOADS:
        selected_workloads = (workload,)
    else:
        raise DataValidationError(
            "unknown workload {!r}; expected sndlib, mawi-trace, or all".format(workload)
        )
    output_root = Path(output_dir).expanduser()
    auxiliary_root = Path(aux_dir).expanduser() if aux_dir is not None else None
    _validate_aux_dir(output_root, auxiliary_root)
    loaded = collect_data(data_dir, selected_workloads, themis_key)
    x_limits, y_max = _scales(loaded)
    output_root.mkdir(parents=True, exist_ok=True)
    if auxiliary_root is not None:
        auxiliary_root.mkdir(parents=True, exist_ok=True)
    outputs: list[Path] = []
    for workload_name in selected_workloads:
        workload_data = loaded[workload_name]
        slug = "mawi" if workload_name == "mawi-trace" else "sndlib"
        source_csv = auxiliary_root / f"backbone-{slug}-data.csv" if auxiliary_root else None
        provenance = auxiliary_root / f"backbone-{slug}-provenance.json" if auxiliary_root else None
        workload_outputs: dict[str, dict[str, str]] = {}
        for metric, metric_slug, ylabel in METRICS:
            stem = f"backbone-{slug}-{metric_slug}"
            pdf_path = output_root / f"{stem}.pdf"
            fig = make_figure(workload_data, metric, ylabel, x_limits, y_max)
            try:
                myplot.savefig(fig, pdf_path, facecolor=fig.get_facecolor())
                if auxiliary_root is not None:
                    preview_path = auxiliary_root / f"{stem}.png"
                    myplot.savefig(fig, preview_path, dpi=150, facecolor=fig.get_facecolor())
            finally:
                plt.close(fig)
            workload_outputs[metric] = {"pdf": str(pdf_path)}
            if auxiliary_root is not None:
                workload_outputs[metric]["preview_png"] = str(preview_path)
            outputs.append(pdf_path)
        if auxiliary_root is not None:
            assert source_csv is not None and provenance is not None
            _write_source_csv(workload_data, source_csv)
            _write_provenance(workload_data, provenance, workload_outputs)
    return outputs


def _parser() -> argparse.ArgumentParser:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--themis-sweep", action="store_true", help="plot Themis parameter sweep")
    parser.add_argument("--sram-hit-rate", action="store_true", help="render Figures 26 and 30")
    parser.add_argument("--data-dir", type=Path, default=DEFAULT_DATA_DIR)
    parser.add_argument("--output-dir", type=Path, default=DEFAULT_OUTPUT_DIR)
    parser.add_argument("--workload", choices=("sndlib", "mawi-trace", "all"), default="all")
    parser.add_argument("--themis", default=DEFAULT_THEMIS_KEY)
    parser.add_argument("--aux-dir", type=Path)
    parser.add_argument("--require-original", action="store_true")
    return parser


def main(argv: Sequence[str] | None = None) -> int:
    parser = _parser()
    args = parser.parse_args(argv)
    if args.themis_sweep and args.sram_hit_rate:
        parser.error("--themis-sweep and --sram-hit-rate are mutually exclusive")
    if (args.themis_sweep or args.sram_hit_rate) and args.themis != DEFAULT_THEMIS_KEY:
        parser.error("--themis applies to the five-method comparison only")
    if args.require_original and not (args.themis_sweep or args.sram_hit_rate):
        parser.error("--require-original requires --themis-sweep or --sram-hit-rate")
    common = dict(data_dir=args.data_dir, output_dir=args.output_dir, workload=args.workload)
    try:
        if args.themis_sweep:
            from . import themis_sweep

            outputs = themis_sweep.render_figures(
                **common, aux_dir=args.aux_dir, require_original=args.require_original
            )
        elif args.sram_hit_rate:
            from . import original_themis_hit, selected_themis_hit

            outputs = []
            for name, module in (("original", original_themis_hit), ("selected", selected_themis_hit)):
                auxiliary = args.aux_dir / name if args.aux_dir else None
                outputs.extend(module.render_figures(**common, aux_dir=auxiliary))
        else:
            outputs = render_figures(
                **common, themis_key=args.themis, aux_dir=args.aux_dir or DEFAULT_AUX_DIR
            )
    except (OSError, RuntimeError, ValueError) as error:
        parser.error(str(error))
    for output in outputs:
        print(output)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
