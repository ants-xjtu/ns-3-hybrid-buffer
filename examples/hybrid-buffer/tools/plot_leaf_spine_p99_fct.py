#!/usr/bin/env python3

import argparse
import csv
import math
import re
from dataclasses import dataclass
from pathlib import Path

import matplotlib

matplotlib.use("Agg")
import matplotlib.pyplot as plt


BM_ORDER = ["dt-evict", "bbm", "occamy", "pushout", "themis"]
BM_LABELS = {
    "dt-evict": "DT-EVICT",
    "bbm": "BBM",
    "occamy": "OCCAMY",
    "pushout": "PUSHOUT",
    "themis": "THEMIS",
}
BM_STYLES = {
    "dt-evict": {"color": "#a00000", "marker": "o"},
    "bbm": {"color": "#00a000", "marker": "x"},
    "occamy": {"color": "#5060d0", "marker": ">"},
    "pushout": {"color": "#f25900", "marker": "+"},
    "themis": {"color": "#500050", "marker": "*"},
}
JCT_TRACE_PATTERN = re.compile(r"^ai-jct-(?P<sim_name>.+)\.csv$")
SCENARIO_SIZE_PATTERN = re.compile(r"^(?P<scenario>.+)-(?:rx|msg)(?P<message_size_mb>\d+)mb$", re.IGNORECASE)
MMU_TRACE_PATTERN = re.compile(
    r"^mmu-stats-(?P<sim_name>.+)-(?P<role>leaf|spine)-(?P<index>\d+)\.csv$"
)
TIME_UNITS = {
    "ns": (1.0, "ns"),
    "us": (1_000.0, "us"),
    "ms": (1_000_000.0, "ms"),
    "s": (1_000_000_000.0, "s"),
}
BUFFER_BYTES_SCALE = 1024.0 * 1024.0
METRIC_SPECS = [
    {
        "field": "p99_fct_ns",
        "title": "Leaf-Spine p99 FCT vs Message Size",
        "ylabel": "p99 FCT",
        "output_stem": "leaf-spine-p99-fct-vs-msgsize",
    },
    {
        "field": "avg_fct_ns",
        "title": "Leaf-Spine Average FCT vs Message Size",
        "ylabel": "Average FCT",
        "output_stem": "leaf-spine-avg-fct-vs-msgsize",
    },
    {
        "field": "p99_jct_ns",
        "title": "Leaf-Spine p99 JCT vs Message Size",
        "ylabel": "p99 JCT",
        "output_stem": "leaf-spine-p99-jct-vs-msgsize",
    },
    {
        "field": "avg_jct_ns",
        "title": "Leaf-Spine Average JCT vs Message Size",
        "ylabel": "Average JCT",
        "output_stem": "leaf-spine-avg-jct-vs-msgsize",
    },
]
SWITCH_METRIC_SPECS = [
    {
        "field": "total_dropped_pkts",
        "title": "Dropped Packets",
        "ylabel": "Packets",
        "scale": 1.0,
    },
    {
        "field": "drop_rate",
        "title": "Drop Rate",
        "ylabel": "Fraction",
        "scale": 1.0,
    },
    {
        "field": "sram_dropped_pkts",
        "title": "SRAM Dropped Packets",
        "ylabel": "Packets",
        "scale": 1.0,
    },
    {
        "field": "dram_dropped_pkts",
        "title": "DRAM Dropped Packets",
        "ylabel": "Packets",
        "scale": 1.0,
    },
    {
        "field": "avg_total_buffered_bytes",
        "title": "Average Buffer Bytes",
        "ylabel": "MiB",
        "scale": BUFFER_BYTES_SCALE,
    },
    {
        "field": "avg_sram_buffered_bytes",
        "title": "Average SRAM Buffer Bytes",
        "ylabel": "MiB",
        "scale": BUFFER_BYTES_SCALE,
    },
    {
        "field": "avg_dram_buffered_bytes",
        "title": "Average DRAM Buffer Bytes",
        "ylabel": "MiB",
        "scale": BUFFER_BYTES_SCALE,
    },
]


@dataclass(frozen=True)
class SweepTrace:
    scenario: str
    rx_size_mb: int
    bm: str
    sim_name: str
    run_dir: Path
    fct_path: Path
    jct_path: Path


def parse_args(argv: list[str] | None = None) -> argparse.Namespace:
    parser = argparse.ArgumentParser(
        description=(
            "Summarize leaf-spine message-size sweep results and plot p99/average FCT/JCT vs message size."
        )
    )
    parser.add_argument(
        "results_dir",
        nargs="?",
        type=Path,
        default=None,
        help="Optional positional alias for --results-dir.",
    )
    parser.add_argument(
        "--results-dir",
        dest="results_dir_flag",
        type=Path,
        default=None,
        help="Result directory to scan recursively for message-size sweep outputs.",
    )
    parser.add_argument(
        "--output-dir",
        type=Path,
        default=None,
        help="Directory for generated outputs. Defaults to <results_dir>/analysis.",
    )
    parser.add_argument(
        "--scenario",
        default=None,
        help="Only summarize one scenario prefix such as alltoallv-g8-skew08.",
    )
    parser.add_argument(
        "--min-message-size-mb",
        "--min-rx-mb",
        dest="min_rx_mb",
        type=int,
        default=2,
        help="Minimum message size in MB to include. Default: 2.",
    )
    parser.add_argument(
        "--max-message-size-mb",
        "--max-rx-mb",
        dest="max_rx_mb",
        type=int,
        default=64,
        help="Maximum message size in MB to include. Default: 64.",
    )
    parser.add_argument(
        "--time-unit",
        default="ms",
        choices=sorted(TIME_UNITS.keys()),
        help="Unit used on the y-axis.",
    )
    args = parser.parse_args(argv)
    args.results_dir = (
        args.results_dir_flag
        or args.results_dir
        or Path("results/leaf-spine-ai-workload/leaf-spine-ai-workload-8x8x16-message-size-sweep")
    )
    delattr(args, "results_dir_flag")
    return args


def natural_sort_key(value: str) -> list[int | str]:
    parts = re.split(r"(\d+)", value)
    key: list[int | str] = []
    for part in parts:
        if not part:
            continue
        key.append(int(part) if part.isdigit() else part.lower())
    return key


def bm_sort_key(bm: str) -> tuple[int, str]:
    try:
        return (BM_ORDER.index(bm), bm)
    except ValueError:
        return (len(BM_ORDER), bm)


def role_sort_key(role: str) -> tuple[int, str]:
    order = {"leaf": 0, "spine": 1}
    return (order.get(role, len(order)), role)


def role_label(role: str) -> str:
    return "Leaf" if role == "leaf" else "Spine"


def sanitize_filename(value: str) -> str:
    return re.sub(r"[^0-9A-Za-z_.-]+", "-", value)


def discover_sweep_traces(
    results_dir: Path,
    min_rx_mb: int,
    max_rx_mb: int,
    scenario: str | None = None,
) -> list[SweepTrace]:
    traces: list[SweepTrace] = []
    for jct_path in sorted(results_dir.rglob("ai-jct-*.csv")):
        match = JCT_TRACE_PATTERN.fullmatch(jct_path.name)
        if match is None:
            continue

        bm_dir = jct_path.parent
        scenario_rx_dir = bm_dir.parent
        scenario_match = SCENARIO_SIZE_PATTERN.fullmatch(scenario_rx_dir.name)
        if scenario_match is None:
            continue

        rx_size_mb = int(scenario_match.group("message_size_mb"))
        if rx_size_mb < min_rx_mb or rx_size_mb > max_rx_mb:
            continue

        scenario_name = scenario_match.group("scenario")
        if scenario is not None and scenario_name != scenario:
            continue

        sim_name = match.group("sim_name")
        fct_path = bm_dir / "rdma" / f"rdma-fct-{sim_name}.csv"
        if not fct_path.is_file():
            continue

        traces.append(
            SweepTrace(
                scenario=scenario_name,
                rx_size_mb=rx_size_mb,
                bm=bm_dir.name,
                sim_name=sim_name,
                run_dir=bm_dir,
                fct_path=fct_path,
                jct_path=jct_path,
            )
        )

    return sorted(
        traces,
        key=lambda trace: (
            natural_sort_key(trace.scenario),
            trace.rx_size_mb,
            bm_sort_key(trace.bm),
            natural_sort_key(trace.sim_name),
        ),
    )


def load_metric_values(csv_path: Path, column: str) -> list[int]:
    values: list[int] = []
    with csv_path.open(newline="", encoding="ascii") as handle:
        reader = csv.DictReader(handle)
        if reader.fieldnames is None:
            raise ValueError(f"{csv_path} is missing a CSV header")
        if column not in reader.fieldnames:
            raise ValueError(f"{csv_path} does not contain column {column!r}")
        for row in reader:
            values.append(int(row[column]))
    return values


def load_csv_rows(csv_path: Path) -> list[dict[str, str]]:
    with csv_path.open(newline="", encoding="ascii") as handle:
        reader = csv.DictReader(handle)
        if reader.fieldnames is None:
            raise ValueError(f"{csv_path} is missing a CSV header")
        return list(reader)


def average_numeric(values: list[float | int]) -> float | int:
    average = sum(float(value) for value in values) / len(values)
    return int(average) if average.is_integer() else average


def summarize_mmu_file(csv_path: Path) -> dict[str, float | int] | None:
    required_columns = {
        "sram_buffered_bytes",
        "dram_buffered_bytes",
        "total_buffered_bytes",
        "total_dropped_pkts",
        "sram_dropped_pkts",
        "dram_dropped_pkts",
    }
    with csv_path.open(newline="", encoding="ascii") as handle:
        reader = csv.DictReader(handle)
        if reader.fieldnames is None:
            raise ValueError(f"{csv_path} is missing a CSV header")
        missing = required_columns.difference(reader.fieldnames)
        if missing:
            missing_list = ", ".join(sorted(missing))
            raise ValueError(f"{csv_path} is missing required columns: {missing_list}")

        row_count = 0
        total_buffer_sum = 0.0
        sram_buffer_sum = 0.0
        dram_buffer_sum = 0.0
        total_dropped_pkts = 0
        sram_dropped_pkts = 0
        dram_dropped_pkts = 0

        for row in reader:
            row_count += 1
            total_buffer_sum += float(row["total_buffered_bytes"])
            sram_buffer_sum += float(row["sram_buffered_bytes"])
            dram_buffer_sum += float(row["dram_buffered_bytes"])
            total_dropped_pkts = max(total_dropped_pkts, int(float(row["total_dropped_pkts"])))
            sram_dropped_pkts = max(sram_dropped_pkts, int(float(row["sram_dropped_pkts"])))
            dram_dropped_pkts = max(dram_dropped_pkts, int(float(row["dram_dropped_pkts"])))

    if row_count == 0:
        return None

    return {
        "total_dropped_pkts": total_dropped_pkts,
        "sram_dropped_pkts": sram_dropped_pkts,
        "dram_dropped_pkts": dram_dropped_pkts,
        "avg_total_buffered_bytes": total_buffer_sum / row_count,
        "avg_sram_buffered_bytes": sram_buffer_sum / row_count,
        "avg_dram_buffered_bytes": dram_buffer_sum / row_count,
    }


def percentile_lower(values: list[int], fraction: float) -> int:
    if not values:
        raise ValueError("percentile requires at least one value")
    if not 0.0 < fraction <= 1.0:
        raise ValueError("fraction must be within (0, 1]")
    sorted_values = sorted(values)
    index = max(0, math.floor(len(sorted_values) * fraction) - 1)
    return sorted_values[index]


def summarize_sweep_traces(traces: list[SweepTrace]) -> list[dict[str, object]]:
    grouped: dict[tuple[str, int, str], list[SweepTrace]] = {}
    for trace in traces:
        grouped.setdefault((trace.scenario, trace.rx_size_mb, trace.bm), []).append(trace)

    rows: list[dict[str, object]] = []
    for scenario, rx_size_mb, bm in sorted(
        grouped,
        key=lambda item: (natural_sort_key(item[0]), item[1], bm_sort_key(item[2])),
    ):
        fct_values: list[int] = []
        jct_values: list[int] = []
        for trace in grouped[(scenario, rx_size_mb, bm)]:
            fct_values.extend(load_metric_values(trace.fct_path, "fct_ns"))
            jct_values.extend(load_metric_values(trace.jct_path, "jct_ns"))
        if not fct_values or not jct_values:
            continue
        rows.append(
            {
                "scenario": scenario,
                "message_size_mb": rx_size_mb,
                "rx_size_mb": rx_size_mb,
                "bm": bm,
                "trace_count": len(grouped[(scenario, rx_size_mb, bm)]),
                "flow_count": len(fct_values),
                "job_count": len(jct_values),
                "p99_fct_ns": percentile_lower(fct_values, 0.99),
                "avg_fct_ns": sum(fct_values) / len(fct_values),
                "p99_jct_ns": percentile_lower(jct_values, 0.99),
                "avg_jct_ns": sum(jct_values) / len(jct_values),
            }
        )
    return rows


def summarize_switch_trace(trace: SweepTrace) -> list[dict[str, object]]:
    mmu_dir = trace.run_dir / "mmu"
    if not mmu_dir.is_dir():
        return []

    rows: list[dict[str, object]] = []
    for mmu_path in sorted(mmu_dir.glob(f"mmu-stats-{trace.sim_name}-*.csv")):
        match = MMU_TRACE_PATTERN.fullmatch(mmu_path.name)
        if match is None:
            continue
        mmu_summary = summarize_mmu_file(mmu_path)
        if mmu_summary is None:
            continue
        rows.append(
            {
                "scenario": trace.scenario,
                "message_size_mb": trace.rx_size_mb,
                "rx_size_mb": trace.rx_size_mb,
                "bm": trace.bm,
                "sim_name": trace.sim_name,
                "role": match.group("role"),
                "index": int(match.group("index")),
                "total_dropped_pkts": mmu_summary["total_dropped_pkts"],
                "sram_dropped_pkts": mmu_summary["sram_dropped_pkts"],
                "dram_dropped_pkts": mmu_summary["dram_dropped_pkts"],
                "avg_total_buffered_bytes": mmu_summary["avg_total_buffered_bytes"],
                "avg_sram_buffered_bytes": mmu_summary["avg_sram_buffered_bytes"],
                "avg_dram_buffered_bytes": mmu_summary["avg_dram_buffered_bytes"],
                # Current message-size sweep outputs include node-local drop counters but not per-node
                # forwarded packet totals, so drop_rate falls back to the node's share of all
                # switch drops within the same run.
                "drop_rate": 0.0,
                "drop_rate_method": "share_of_run_drops",
            }
        )

    total_run_drops = sum(int(row["total_dropped_pkts"]) for row in rows)
    for row in rows:
        row["drop_rate"] = (
            float(row["total_dropped_pkts"]) / total_run_drops if total_run_drops else 0.0
        )
    return rows


def summarize_switch_traces(traces: list[SweepTrace]) -> list[dict[str, object]]:
    grouped: dict[tuple[str, int, str, str, int], list[dict[str, object]]] = {}
    for trace in traces:
        for row in summarize_switch_trace(trace):
            key = (
                str(row["scenario"]),
                int(row["rx_size_mb"]),
                str(row["bm"]),
                str(row["role"]),
                int(row["index"]),
            )
            grouped.setdefault(key, []).append(row)

    summary_rows: list[dict[str, object]] = []
    for scenario, rx_size_mb, bm, role, index in sorted(
        grouped,
        key=lambda item: (
            natural_sort_key(item[0][0]),
            item[0][1],
            bm_sort_key(item[0][2]),
            role_sort_key(item[0][3]),
            item[0][4],
        ),
    ):
        group_rows = grouped[(scenario, rx_size_mb, bm, role, index)]
        summary_rows.append(
            {
                "scenario": scenario,
                "message_size_mb": rx_size_mb,
                "rx_size_mb": rx_size_mb,
                "bm": bm,
                "role": role,
                "index": index,
                "run_count": len(group_rows),
                "total_dropped_pkts": average_numeric(
                    [row["total_dropped_pkts"] for row in group_rows]
                ),
                "drop_rate": sum(float(row["drop_rate"]) for row in group_rows) / len(group_rows),
                "sram_dropped_pkts": average_numeric(
                    [row["sram_dropped_pkts"] for row in group_rows]
                ),
                "dram_dropped_pkts": average_numeric(
                    [row["dram_dropped_pkts"] for row in group_rows]
                ),
                "avg_total_buffered_bytes": average_numeric(
                    [row["avg_total_buffered_bytes"] for row in group_rows]
                ),
                "avg_sram_buffered_bytes": average_numeric(
                    [row["avg_sram_buffered_bytes"] for row in group_rows]
                ),
                "avg_dram_buffered_bytes": average_numeric(
                    [row["avg_dram_buffered_bytes"] for row in group_rows]
                ),
                "drop_rate_method": str(group_rows[0]["drop_rate_method"]),
            }
        )
    return summary_rows


def write_summary_csv(rows: list[dict[str, object]], output_csv: Path) -> None:
    output_csv.parent.mkdir(parents=True, exist_ok=True)
    with output_csv.open("w", newline="", encoding="ascii") as handle:
        writer = csv.DictWriter(
            handle,
            fieldnames=[
                "scenario",
                "message_size_mb",
                "rx_size_mb",
                "bm",
                "trace_count",
                "flow_count",
                "job_count",
                "p99_fct_ns",
                "avg_fct_ns",
                "p99_jct_ns",
                "avg_jct_ns",
            ],
        )
        writer.writeheader()
        writer.writerows(rows)


def write_switch_summary_csv(rows: list[dict[str, object]], output_csv: Path) -> None:
    output_csv.parent.mkdir(parents=True, exist_ok=True)
    with output_csv.open("w", newline="", encoding="ascii") as handle:
        writer = csv.DictWriter(
            handle,
            fieldnames=[
                "scenario",
                "message_size_mb",
                "rx_size_mb",
                "bm",
                "role",
                "index",
                "run_count",
                "total_dropped_pkts",
                "drop_rate",
                "sram_dropped_pkts",
                "dram_dropped_pkts",
                "avg_total_buffered_bytes",
                "avg_sram_buffered_bytes",
                "avg_dram_buffered_bytes",
                "drop_rate_method",
            ],
        )
        writer.writeheader()
        writer.writerows(rows)


def plot_metric(
    rows: list[dict[str, object]],
    metric_spec: dict[str, str],
    output_png: Path,
    time_unit: str,
) -> Path:
    if not rows:
        raise ValueError("no summary rows supplied")

    time_scale, time_unit_label = TIME_UNITS[time_unit]
    scenarios = sorted({str(row["scenario"]) for row in rows}, key=natural_sort_key)
    rx_ticks = sorted({int(row["rx_size_mb"]) for row in rows})

    fig, axes = plt.subplots(
        nrows=len(scenarios),
        ncols=1,
        sharex=True,
        figsize=(7.2, max(3.8, 3.2 * len(scenarios))),
    )
    if len(scenarios) == 1:
        axes = [axes]

    legend_handles = []
    legend_labels: list[str] = []
    field = metric_spec["field"]
    for axis, scenario in zip(axes, scenarios, strict=True):
        scenario_rows = [row for row in rows if str(row["scenario"]) == scenario]
        for bm in sorted({str(row["bm"]) for row in scenario_rows}, key=bm_sort_key):
            bm_rows = sorted(
                [row for row in scenario_rows if str(row["bm"]) == bm],
                key=lambda row: int(row["rx_size_mb"]),
            )
            x_values = [int(row["rx_size_mb"]) for row in bm_rows]
            y_values = [float(row[field]) / time_scale for row in bm_rows]
            (line,) = axis.plot(
                x_values,
                y_values,
                linewidth=1.8,
                markersize=7,
                label=BM_LABELS.get(bm, bm),
                **BM_STYLES.get(bm, {}),
            )
            label = BM_LABELS.get(bm, bm)
            if label not in legend_labels:
                legend_handles.append(line)
                legend_labels.append(label)

        axis.set_title(scenario)
        axis.set_ylabel(f"{metric_spec['ylabel']} ({time_unit_label})")
        axis.set_xscale("log", base=2)
        axis.set_xticks(rx_ticks, [f"{tick}MB" for tick in rx_ticks])
        axis.grid(True, linestyle=":", linewidth=0.8, alpha=0.7)
        axis.set_axisbelow(True)

    axes[-1].set_xlabel("Message Size")
    fig.suptitle(metric_spec["title"])
    if legend_handles:
        fig.legend(legend_handles, legend_labels, loc="upper center", ncol=len(legend_labels))
        fig.tight_layout(rect=(0, 0, 1, 0.93))
    else:
        fig.tight_layout()

    output_png.parent.mkdir(parents=True, exist_ok=True)
    output_pdf = output_png.with_suffix(".pdf")
    fig.savefig(output_png, dpi=300)
    fig.savefig(output_pdf)
    plt.close(fig)
    return output_png


def plot_switch_summary(
    rows: list[dict[str, object]],
    scenario: str,
    role: str,
    index: int,
    output_png: Path,
) -> Path:
    node_rows = [
        row
        for row in rows
        if str(row["scenario"]) == scenario
        and str(row["role"]) == role
        and int(row["index"]) == index
    ]
    if not node_rows:
        raise ValueError(f"no switch summary rows supplied for {scenario} {role} {index}")

    rx_ticks = sorted({int(row["rx_size_mb"]) for row in node_rows})
    fig, axes = plt.subplots(nrows=4, ncols=2, sharex=True, figsize=(11.5, 12.5))
    axes_list = axes.flatten().tolist()

    legend_handles = []
    legend_labels: list[str] = []
    for axis, metric_spec in zip(axes_list, SWITCH_METRIC_SPECS):
        field = metric_spec["field"]
        for bm in sorted({str(row["bm"]) for row in node_rows}, key=bm_sort_key):
            bm_rows = sorted(
                [row for row in node_rows if str(row["bm"]) == bm],
                key=lambda row: int(row["rx_size_mb"]),
            )
            x_values = [int(row["rx_size_mb"]) for row in bm_rows]
            y_values = [float(row[field]) / float(metric_spec["scale"]) for row in bm_rows]
            (line,) = axis.plot(
                x_values,
                y_values,
                linewidth=1.8,
                markersize=7,
                label=BM_LABELS.get(bm, bm),
                **BM_STYLES.get(bm, {}),
            )
            label = BM_LABELS.get(bm, bm)
            if label not in legend_labels:
                legend_handles.append(line)
                legend_labels.append(label)

        axis.set_title(metric_spec["title"])
        axis.set_ylabel(metric_spec["ylabel"])
        axis.set_xscale("log", base=2)
        axis.set_xticks(rx_ticks, [f"{tick}MB" for tick in rx_ticks])
        axis.grid(True, linestyle=":", linewidth=0.8, alpha=0.7)
        axis.set_axisbelow(True)

    for axis in axes_list[len(SWITCH_METRIC_SPECS) :]:
        axis.set_visible(False)

    for axis in axes[-1]:
        if axis.get_visible():
            axis.set_xlabel("Message Size")

    fig.suptitle(f"{scenario} {role_label(role)} {index} Summary")
    if legend_handles:
        fig.legend(legend_handles, legend_labels, loc="upper center", ncol=len(legend_labels))
        fig.tight_layout(rect=(0, 0, 1, 0.95))
    else:
        fig.tight_layout()

    output_png.parent.mkdir(parents=True, exist_ok=True)
    output_pdf = output_png.with_suffix(".pdf")
    fig.savefig(output_png, dpi=300)
    fig.savefig(output_pdf)
    plt.close(fig)
    return output_png


def write_switch_summary_plots(rows: list[dict[str, object]], output_dir: Path) -> list[Path]:
    output_paths: list[Path] = []
    node_keys = sorted(
        {
            (str(row["scenario"]), str(row["role"]), int(row["index"]))
            for row in rows
        },
        key=lambda item: (natural_sort_key(item[0]), role_sort_key(item[1]), item[2]),
    )
    for scenario, role, index in node_keys:
        output_png = output_dir / (
            f"leaf-spine-switch-summary-{sanitize_filename(scenario)}-{role}-{index}.png"
        )
        output_paths.append(plot_switch_summary(rows, scenario, role, index, output_png))
    return output_paths


def main(argv: list[str] | None = None) -> int:
    args = parse_args(argv)
    output_dir = args.output_dir if args.output_dir is not None else args.results_dir / "analysis"
    traces = discover_sweep_traces(
        args.results_dir,
        args.min_rx_mb,
        args.max_rx_mb,
        args.scenario,
    )
    if not traces:
        raise SystemExit(
            "No leaf-spine message-size sweep traces found. Expected ai-jct-*.csv and matching "
            "rdma/rdma-fct-*.csv files under <scenario>-msg<size>mb/<bm>/ or legacy <scenario>-rx<size>mb/<bm>/."
        )

    summary_rows = summarize_sweep_traces(traces)
    if not summary_rows:
        raise SystemExit("No non-empty FCT/JCT traces found to summarize.")

    output_csv = output_dir / "leaf-spine-message-size-sweep-summary.csv"
    write_summary_csv(summary_rows, output_csv)
    print(f"[summary] {output_csv}")
    for metric_spec in METRIC_SPECS:
        output_png = output_dir / f"{metric_spec['output_stem']}.png"
        plot_path = plot_metric(summary_rows, metric_spec, output_png, args.time_unit)
        print(f"[plot] {plot_path}")

    switch_summary_rows = summarize_switch_traces(traces)
    if switch_summary_rows:
        switch_summary_csv = output_dir / "leaf-spine-switch-summary.csv"
        write_switch_summary_csv(switch_summary_rows, switch_summary_csv)
        print(f"[summary] {switch_summary_csv}")
        for plot_path in write_switch_summary_plots(
            switch_summary_rows,
            output_dir / "switch-summary",
        ):
            print(f"[plot] {plot_path}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
