#!/usr/bin/env python3
"""Plot pcap-trace offered-traffic heatmaps from generated flow CSVs."""

import argparse
import csv
import re
from pathlib import Path

import matplotlib

matplotlib.use("Agg")
import matplotlib.pyplot as plt
from matplotlib.colors import PowerNorm
import numpy as np


REPO_ROOT = Path(__file__).resolve().parents[3]
DEFAULT_RESULTS_ROOT = REPO_ROOT / "results" / "star-sim-backbone" / "pcap-trace"
FLOW_CSV_NAME = "generated-traffic-flows.csv"
LOAD_PERCENT_RE = re.compile(r"[0-9]+(?:\.[0-9]+)?%")


def format_number(value: float) -> str:
    return f"{value:g}"


def format_duration_us(duration_us: int) -> str:
    if duration_us % 1000 == 0:
        return f"{duration_us // 1000}ms"
    return f"{duration_us}us"


def parse_args() -> argparse.Namespace:
    parser = argparse.ArgumentParser(
        description="Plot pcap-trace offered-traffic heatmaps from generated flow CSVs."
    )
    parser.add_argument("--results-root", type=Path, default=DEFAULT_RESULTS_ROOT)
    parser.add_argument(
        "--output-dir",
        type=Path,
        default=None,
        help="Output directory. Defaults to <results-root>/traffic-matrix-heat-map.",
    )
    parser.add_argument("--port-count", type=int, default=None)
    parser.add_argument("--link-gbps", type=float, default=None)
    parser.add_argument("--input-bin-us", type=int, default=None)
    parser.add_argument("--segment-us", type=int, default=None)
    return parser.parse_args()


def find_load_dir(flow_csv: Path, results_root: Path) -> Path | None:
    for parent in (flow_csv.parent, *flow_csv.parents):
        if parent == results_root.parent:
            break
        if LOAD_PERCENT_RE.fullmatch(parent.name):
            return parent
    return None


def representative_flow_files(results_root: Path) -> dict[str, Path]:
    representatives: dict[str, Path] = {}
    for flow_csv in sorted(results_root.rglob(FLOW_CSV_NAME)):
        load_dir = find_load_dir(flow_csv, results_root)
        if load_dir is not None:
            representatives.setdefault(load_dir.name, flow_csv)
    return representatives


def read_flow_records(flow_csv: Path) -> list[tuple[int, int, int]]:
    with flow_csv.open(newline="", encoding="ascii") as handle:
        reader = csv.DictReader(handle)
        required = {"src_port", "dst_port", "flow_size_bytes"}
        if not required.issubset(reader.fieldnames or []):
            raise ValueError(f"missing required flow columns in {flow_csv}")
        return [
            (int(row["src_port"]), int(row["dst_port"]), int(row["flow_size_bytes"]))
            for row in reader
        ]


def build_demand_matrix(flow_csv: Path, port_count: int | None = None) -> np.ndarray:
    records = read_flow_records(flow_csv)
    if not records:
        raise ValueError(f"no generated flows in {flow_csv}")

    inferred_port_count = max(max(src, dst) for src, dst, _ in records) + 1
    matrix_size = port_count if port_count is not None else inferred_port_count
    if matrix_size < inferred_port_count:
        raise ValueError(
            f"--port-count {matrix_size} is smaller than a port index in {flow_csv}"
        )

    matrix = np.zeros((matrix_size, matrix_size), dtype=float)
    for src, dst, flow_size_bytes in records:
        matrix[src, dst] += flow_size_bytes
    return matrix


def plot_heatmap(matrix: np.ndarray, output_path: Path, title: str) -> None:
    total = float(matrix.sum())
    if total <= 0.0:
        raise ValueError("pcap trace has no offered traffic")
    shares = matrix * 100.0 / total
    positive_values = shares[shares > 0.0]
    if positive_values.size == 0:
        raise ValueError("pcap trace has no positive OD demand")

    figure, axis = plt.subplots(figsize=(8, 7), constrained_layout=True)
    norm = PowerNorm(gamma=0.55, vmin=0.0, vmax=float(np.percentile(positive_values, 99.0)))
    image = axis.imshow(shares, cmap="Reds", norm=norm, aspect="auto")
    axis.set_title(title)
    axis.set_xlabel("Destination port")
    axis.set_ylabel("Source port")
    figure.colorbar(
        image,
        ax=axis,
        label="OD demand share (% of total; P99-clipped color scale)",
    )
    figure.savefig(output_path, dpi=180)
    plt.close(figure)


def destination_port_load(
    matrix: np.ndarray,
    duration_us: int,
    port_rate_gbps: float,
) -> tuple[np.ndarray, np.ndarray, np.ndarray]:
    if duration_us <= 0:
        raise ValueError("trace duration must be positive")
    if port_rate_gbps <= 0.0:
        raise ValueError("port egress rate must be positive")
    ingress_bytes = matrix.sum(axis=0)
    average_ingress_gbps = ingress_bytes * 8.0 / (duration_us * 1000.0)
    egress_load_percent = average_ingress_gbps * 100.0 / port_rate_gbps
    return ingress_bytes, average_ingress_gbps, egress_load_percent


def write_hotspot_distribution_csv(
    output_path: Path,
    matrix: np.ndarray,
    duration_us: int,
    port_rate_gbps: float,
) -> None:
    ingress_bytes, average_ingress_gbps, egress_load_percent = destination_port_load(
        matrix, duration_us, port_rate_gbps
    )
    if float(ingress_bytes.sum()) <= 0.0:
        raise ValueError("pcap trace has no offered traffic")

    order = np.argsort(-egress_load_percent, kind="stable")
    with output_path.open("w", newline="", encoding="ascii") as handle:
        writer = csv.DictWriter(
            handle,
            fieldnames=(
                "rank",
                "port_index",
                "ingress_bytes",
                "average_ingress_gbps",
                "port_egress_rate_gbps",
                "egress_load_percent",
            ),
        )
        writer.writeheader()
        for rank, port_index in enumerate(order, start=1):
            writer.writerow(
                {
                    "rank": rank,
                    "port_index": int(port_index),
                    "ingress_bytes": f"{ingress_bytes[port_index]:.12g}",
                    "average_ingress_gbps": f"{average_ingress_gbps[port_index]:.12g}",
                    "port_egress_rate_gbps": format_number(port_rate_gbps),
                    "egress_load_percent": f"{egress_load_percent[port_index]:.12g}",
                }
            )


def plot_hotspot_distribution(
    matrix: np.ndarray,
    output_path: Path,
    title: str,
    duration_us: int,
    port_rate_gbps: float,
) -> None:
    _, _, egress_load_percent = destination_port_load(
        matrix, duration_us, port_rate_gbps
    )
    if float(matrix.sum()) <= 0.0:
        raise ValueError("pcap trace has no offered traffic")

    ports = np.arange(len(egress_load_percent))
    figure, axis = plt.subplots(figsize=(11, 6), constrained_layout=True)
    axis.bar(
        ports,
        egress_load_percent,
        color="#3b82f6",
        width=0.8,
        label="Offered ingress load",
    )
    axis.plot(ports, egress_load_percent, color="#1d4ed8", linewidth=1.2)
    axis.axhline(
        100.0,
        color="#dc2626",
        linestyle="--",
        linewidth=1.2,
        label="Port egress capacity",
    )
    axis.set_title(f"{title}: destination port load vs egress capacity")
    axis.set_xlabel("Destination port")
    axis.set_ylabel("Offered ingress load (% of port egress rate)")
    axis.set_xlim(-0.75, len(ports) - 0.25)
    axis.set_ylim(bottom=0.0)
    axis.grid(axis="y", alpha=0.25)
    axis.legend(loc="best")
    figure.savefig(output_path, dpi=180)
    plt.close(figure)


def scenario_label(args: argparse.Namespace) -> str:
    if (
        args.link_gbps is not None
        and args.input_bin_us is not None
        and args.segment_us is not None
    ):
        return (
            f"{format_number(args.link_gbps)}G-{args.input_bin_us}us-"
            f"{format_duration_us(args.segment_us)}"
        )
    return args.results_root.name


def main() -> int:
    args = parse_args()
    if args.port_count is not None and args.port_count < 2:
        raise SystemExit("--port-count must be at least 2")
    if args.segment_us is None or args.segment_us <= 0:
        raise SystemExit("--segment-us must be positive to calculate per-port load")
    if args.link_gbps is None or args.link_gbps <= 0.0:
        raise SystemExit("--link-gbps must be positive to calculate per-port load")

    output_dir = args.output_dir or args.results_root / "traffic-matrix-heat-map"
    representatives = representative_flow_files(args.results_root)
    if not representatives:
        raise SystemExit(f"no {FLOW_CSV_NAME} files found under {args.results_root}")

    for load_percent, flow_csv in representatives.items():
        target_dir = output_dir / load_percent
        target_dir.mkdir(parents=True, exist_ok=True)
        title = f"PCAP trace traffic demand ({scenario_label(args)}, load {load_percent})"
        matrix = build_demand_matrix(flow_csv, args.port_count)
        plot_heatmap(matrix, target_dir / "traffic-demand-heatmap.png", title)
        write_hotspot_distribution_csv(
            target_dir / "hotspot-share-distribution.csv",
            matrix,
            args.segment_us,
            args.link_gbps,
        )
        plot_hotspot_distribution(
            matrix,
            target_dir / "hotspot-share-distribution.png",
            title,
            args.segment_us,
            args.link_gbps,
        )
    print(f"wrote {len(representatives)} pcap-trace heatmap(s) to {output_dir}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
