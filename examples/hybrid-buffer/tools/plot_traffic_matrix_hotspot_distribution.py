#!/usr/bin/env python3
"""Plot the selected traffic matrix destination-hotspot distribution."""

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
        description="Plot selected traffic-matrix destination shares in descending order."
    )
    parser.add_argument("--matrix-dir", type=Path, required=True)
    parser.add_argument("--selection-file", type=Path, required=True)
    parser.add_argument("--output-dir", type=Path, required=True)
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


def selected_part_names(selection_file: Path) -> list[str]:
    names = [line.strip() for line in selection_file.read_text(encoding="ascii").splitlines()]
    names = [name for name in names if name]
    if not names:
        raise ValueError(f"no selected parts in {selection_file}")
    for name in names:
        if EPOCH_RE.fullmatch(name) is None:
            raise ValueError(f"invalid epoch matrix name in {selection_file}: {name}")
    return names


def write_csv(output_path: Path, destination_totals: np.ndarray, epoch_count: int) -> None:
    average_ingress = destination_totals / epoch_count
    share_percent = destination_totals * 100.0 / destination_totals.sum()
    order = np.argsort(-share_percent, kind="stable")
    with output_path.open("w", newline="", encoding="ascii") as handle:
        writer = csv.DictWriter(
            handle,
            fieldnames=("rank", "port_index", "average_ingress_gbps", "share_percent"),
        )
        writer.writeheader()
        for rank, port_index in enumerate(order, start=1):
            writer.writerow(
                {
                    "rank": rank,
                    "port_index": int(port_index),
                    "average_ingress_gbps": f"{average_ingress[port_index]:.12g}",
                    "share_percent": f"{share_percent[port_index]:.12g}",
                }
            )


def plot_distribution(
    output_path: Path, destination_totals: np.ndarray, epoch_count: int, mode: str
) -> None:
    shares = destination_totals * 100.0 / destination_totals.sum()
    sorted_shares = np.sort(shares)[::-1]
    ranks = np.arange(1, len(sorted_shares) + 1)
    figure, axis = plt.subplots(figsize=(11, 6), constrained_layout=True)
    axis.bar(ranks, sorted_shares, color="#3b82f6", width=0.8)
    axis.plot(ranks, sorted_shares, color="#1d4ed8", linewidth=1.2)
    axis.set_title(f"{mode}: destination hotspot shares ({epoch_count} selected epoch(s))")
    axis.set_xlabel("Destination port rank (highest share first)")
    axis.set_ylabel("Average ingress share (% of total traffic)")
    axis.set_xlim(0.25, len(sorted_shares) + 0.75)
    axis.grid(axis="y", alpha=0.25)
    figure.savefig(output_path, dpi=180)
    plt.close(figure)


def main() -> int:
    args = parse_args()
    part_names = selected_part_names(args.selection_file)
    destination_totals: np.ndarray | None = None
    for part_name in part_names:
        matrix = read_matrix(args.matrix_dir / part_name)
        ingress = matrix.sum(axis=0)
        if destination_totals is None:
            destination_totals = np.zeros_like(ingress)
        destination_totals += ingress
    if destination_totals is None or destination_totals.sum() <= 0.0:
        raise SystemExit("selected matrices have no traffic")

    args.output_dir.mkdir(parents=True, exist_ok=True)
    write_csv(
        args.output_dir / "hotspot-share-distribution.csv",
        destination_totals,
        len(part_names),
    )
    plot_distribution(
        args.output_dir / "hotspot-share-distribution.png",
        destination_totals,
        len(part_names),
        args.mode,
    )
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
