#!/usr/bin/env python3
"""Plot selected traffic-matrix destination load against port egress rate."""

import argparse
import csv
import re
from pathlib import Path

import matplotlib

matplotlib.use("Agg")
import matplotlib.pyplot as plt
import numpy as np


EPOCH_RE = re.compile(r"epoch-(\d+)-.+\.txt$")


def parse_args() -> argparse.Namespace:
    parser = argparse.ArgumentParser(
        description="Plot destination-port load relative to each port's egress rate."
    )
    parser.add_argument("--matrix-dir", type=Path, required=True)
    parser.add_argument("--selection-file", type=Path, required=True)
    parser.add_argument("--output-dir", type=Path, required=True)
    parser.add_argument(
        "--data-dir",
        type=Path,
        default=None,
        help="CSV output directory; defaults to --output-dir for compatibility.",
    )
    parser.add_argument("--mode", default="converted")
    return parser.parse_args()


def read_matrix(path: Path) -> np.ndarray:
    lines = [line.strip() for line in path.read_text(encoding="ascii").splitlines() if line.strip()]
    try:
        num_ports = int(next(line.split()[1] for line in lines if line.startswith("num_ports ")))
        epoch_start = lines.index("epoch 0") + 1
    except (StopIteration, ValueError) as error:
        raise ValueError(f"invalid converted matrix file {path}") from error
    matrix = np.array(
        [[float(value) for value in lines[epoch_start + row].split()] for row in range(num_ports)],
        dtype=float,
    )
    if matrix.shape != (num_ports, num_ports):
        raise ValueError(f"unexpected matrix dimensions in {path}")
    return matrix


def read_port_rate_gbps(path: Path) -> float:
    for line in path.read_text(encoding="ascii").splitlines():
        fields = line.split()
        if len(fields) == 2 and fields[0] == "port_rate_gbps":
            try:
                port_rate_gbps = float(fields[1])
            except ValueError as error:
                raise ValueError(f"invalid port_rate_gbps in {path}") from error
            if port_rate_gbps <= 0.0:
                raise ValueError(f"port_rate_gbps must be positive in {path}")
            return port_rate_gbps
    raise ValueError(f"port_rate_gbps missing from {path}")


def selected_part_names(selection_file: Path) -> list[str]:
    names = [line.strip() for line in selection_file.read_text(encoding="ascii").splitlines()]
    names = [name for name in names if name]
    if not names:
        raise ValueError(f"no selected parts in {selection_file}")
    for name in names:
        if EPOCH_RE.fullmatch(name) is None:
            raise ValueError(f"invalid epoch matrix name in {selection_file}: {name}")
    return names


def destination_port_load(
    destination_totals: np.ndarray,
    epoch_count: int,
    port_rate_gbps: float,
) -> tuple[np.ndarray, np.ndarray]:
    if epoch_count <= 0:
        raise ValueError("epoch count must be positive")
    if port_rate_gbps <= 0.0:
        raise ValueError("port egress rate must be positive")
    average_ingress = destination_totals / epoch_count
    egress_load_percent = average_ingress * 100.0 / port_rate_gbps
    return average_ingress, egress_load_percent


def write_csv(
    output_path: Path,
    destination_totals: np.ndarray,
    epoch_count: int,
    port_rate_gbps: float,
) -> None:
    average_ingress, egress_load_percent = destination_port_load(
        destination_totals, epoch_count, port_rate_gbps
    )
    hotspot_order = np.argsort(-egress_load_percent, kind="stable")
    rank_by_port = np.empty(len(hotspot_order), dtype=int)
    rank_by_port[hotspot_order] = np.arange(1, len(hotspot_order) + 1)
    with output_path.open("w", newline="", encoding="ascii") as handle:
        writer = csv.DictWriter(
            handle,
            fieldnames=(
                "rank",
                "port_index",
                "average_ingress_gbps",
                "port_egress_rate_gbps",
                "egress_load_percent",
            ),
        )
        writer.writeheader()
        for port_index in range(len(egress_load_percent)):
            writer.writerow(
                {
                    "rank": int(rank_by_port[port_index]),
                    "port_index": int(port_index),
                    "average_ingress_gbps": f"{average_ingress[port_index]:.12g}",
                    "port_egress_rate_gbps": f"{port_rate_gbps:.12g}",
                    "egress_load_percent": f"{egress_load_percent[port_index]:.12g}",
                }
            )


def plot_distribution(
    output_path: Path,
    destination_totals: np.ndarray,
    epoch_count: int,
    port_rate_gbps: float,
    mode: str,
) -> None:
    _, egress_load_percent = destination_port_load(
        destination_totals, epoch_count, port_rate_gbps
    )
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
    axis.set_title(f"{mode}: destination port load ({epoch_count} selected epoch(s))")
    axis.set_xlabel("Destination port")
    axis.set_ylabel("Offered ingress load (% of port egress rate)")
    axis.set_xlim(-0.75, len(ports) - 0.25)
    axis.set_ylim(bottom=0.0)
    axis.grid(axis="y", alpha=0.25)
    axis.legend(loc="best")
    figure.savefig(output_path, dpi=180)
    plt.close(figure)


def main() -> int:
    args = parse_args()
    part_names = selected_part_names(args.selection_file)
    destination_totals: np.ndarray | None = None
    port_rate_gbps: float | None = None
    for part_name in part_names:
        matrix_path = args.matrix_dir / part_name
        matrix = read_matrix(matrix_path)
        matrix_port_rate_gbps = read_port_rate_gbps(matrix_path)
        ingress = matrix.sum(axis=0)
        if destination_totals is None:
            destination_totals = np.zeros_like(ingress)
            port_rate_gbps = matrix_port_rate_gbps
        elif matrix.shape != (len(destination_totals), len(destination_totals)):
            raise SystemExit("selected matrices use different port counts")
        elif matrix_port_rate_gbps != port_rate_gbps:
            raise SystemExit("selected matrices use different port egress rates")
        destination_totals += ingress
    if destination_totals is None or port_rate_gbps is None or destination_totals.sum() <= 0.0:
        raise SystemExit("selected matrices have no traffic")

    data_dir = args.data_dir if args.data_dir is not None else args.output_dir
    args.output_dir.mkdir(parents=True, exist_ok=True)
    data_dir.mkdir(parents=True, exist_ok=True)
    write_csv(
        data_dir / "hotspot-share-distribution.csv",
        destination_totals,
        len(part_names),
        port_rate_gbps,
    )
    plot_distribution(
        args.output_dir / "hotspot-share-distribution.png",
        destination_totals,
        len(part_names),
        port_rate_gbps,
        args.mode,
    )
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
