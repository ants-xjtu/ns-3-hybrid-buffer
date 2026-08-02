#!/usr/bin/env python3
"""Plot heatmaps directly from already generated traffic-matrix experiment inputs."""

import argparse
import re
from pathlib import Path

import matplotlib

matplotlib.use("Agg")
import matplotlib.pyplot as plt
from matplotlib.colors import PowerNorm
import numpy as np


REPO_ROOT = Path(__file__).resolve().parents[3]
DEFAULT_RESULTS_ROOT = REPO_ROOT / "results" / "star-sim-backbone" / "traffic-matrix"
RATE_LOAD_RE = re.compile(r"[0-9]+(?:\.[0-9]+)?G-[0-9]+(?:\.[0-9]+)?%")


def parse_args() -> argparse.Namespace:
    parser = argparse.ArgumentParser(
        description="Plot traffic-matrix heatmaps from existing input-matrix.txt files."
    )
    parser.add_argument("--results-root", type=Path, default=DEFAULT_RESULTS_ROOT)
    parser.add_argument(
        "--output-dir",
        type=Path,
        default=None,
        help="Output directory. Defaults to <results-root>/traffic-matrix-heat-map.",
    )
    return parser.parse_args()


def read_average_matrix(path: Path) -> np.ndarray:
    lines = [line.strip() for line in path.read_text(encoding="ascii").splitlines() if line.strip()]
    try:
        num_ports = int(next(line.split()[1] for line in lines if line.startswith("num_ports ")))
        num_epochs = int(next(line.split()[1] for line in lines if line.startswith("num_epochs ")))
    except StopIteration as error:
        raise ValueError(f"missing matrix metadata in {path}") from error

    matrices = []
    for epoch in range(num_epochs):
        try:
            start = lines.index(f"epoch {epoch}") + 1
        except ValueError as error:
            raise ValueError(f"missing epoch {epoch} in {path}") from error
        matrix = np.array(
            [[float(value) for value in lines[start + row].split()] for row in range(num_ports)],
            dtype=float,
        )
        if matrix.shape != (num_ports, num_ports):
            raise ValueError(f"unexpected matrix dimensions in {path}")
        matrices.append(matrix)
    return np.mean(matrices, axis=0)


def find_rate_load_dir(path: Path, results_root: Path) -> Path | None:
    for parent in (path.parent, *path.parents):
        if parent == results_root.parent:
            return None
        if RATE_LOAD_RE.fullmatch(parent.name):
            return parent
    return None


def representative_inputs(results_root: Path) -> dict[str, Path]:
    inputs: dict[str, Path] = {}
    for matrix_path in sorted(results_root.rglob("input-matrix.txt")):
        rate_load_dir = find_rate_load_dir(matrix_path, results_root)
        if rate_load_dir is not None:
            inputs.setdefault(rate_load_dir.name, matrix_path)
    return inputs


def plot_heatmap(matrix: np.ndarray, output_path: Path, title: str) -> None:
    total = float(matrix.sum())
    if total <= 0.0:
        raise ValueError("traffic matrix has no offered traffic")
    shares = matrix * 100.0 / total
    figure, axis = plt.subplots(figsize=(8, 7), constrained_layout=True)
    positive_values = shares[shares > 0.0]
    if positive_values.size == 0:
        raise ValueError("traffic matrix has no positive OD demand")
    norm = PowerNorm(gamma=0.55, vmin=0.0, vmax=float(np.percentile(positive_values, 99.0)))
    image = axis.imshow(shares, cmap="Reds", norm=norm, aspect="auto")
    axis.set_title(title)
    axis.set_xlabel("Destination port")
    axis.set_ylabel("Source port")
    figure.colorbar(
        image,
        ax=axis,
        label="Average OD demand share (% of total; P99-clipped color scale)",
    )
    figure.savefig(output_path, dpi=180)
    plt.close(figure)


def main() -> int:
    args = parse_args()
    output_dir = args.output_dir or args.results_root / "traffic-matrix-heat-map"
    inputs = representative_inputs(args.results_root)
    if not inputs:
        raise SystemExit(f"no input-matrix.txt files found under {args.results_root}")

    for rate_load, matrix_path in inputs.items():
        target_dir = output_dir / rate_load
        target_dir.mkdir(parents=True, exist_ok=True)
        plot_heatmap(
            read_average_matrix(matrix_path),
            target_dir / "input-matrix-heatmap.png",
            f"{args.results_root.name}: input traffic matrix ({rate_load})",
        )
    print(f"wrote {len(inputs)} traffic-matrix heatmap(s) to {output_dir}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
