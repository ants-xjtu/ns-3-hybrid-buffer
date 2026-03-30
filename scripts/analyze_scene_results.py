#!/usr/bin/env python3

import argparse
import shutil
from pathlib import Path

import matplotlib as mpl
mpl.use("Agg")
import matplotlib.pyplot as plt
import pandas as pd

from hybrid_buffer_analysis_config import build_plot_jobs, guess_x_axis

MARKERS = ["o", "s", "^", "D", "v", "P", "X", "*", "<", ">", "h", "8"]


def parse_args() -> argparse.Namespace:
    parser = argparse.ArgumentParser(description="Merge and plot multi-BM scene results")
    parser.add_argument(
        "--scene-dir",
        required=True,
        help="Scene result directory, e.g. res/star-sim-test/star-sim-test-04",
    )
    return parser.parse_args()


def clean_dataframe(csv_path: Path) -> pd.DataFrame:
    df = pd.read_csv(csv_path, dtype=str)
    if df.empty:
        return df

    duplicate_header_mask = pd.Series(True, index=df.index)
    for column in df.columns:
        duplicate_header_mask &= df[column].astype(str) == column
    df = df.loc[~duplicate_header_mask].copy()

    for column in df.columns:
        converted = pd.to_numeric(df[column], errors="coerce")
        if converted.notna().any():
            df[column] = converted

    return df


def collect_csv_groups(scene_dir: Path) -> tuple[list[str], dict[str, list[tuple[str, Path]]]]:
    csv_groups: dict[str, list[tuple[str, Path]]] = {}
    algorithms: list[str] = []

    for subdir in sorted(scene_dir.iterdir()):
        if not subdir.is_dir() or subdir.name == "analyse":
            continue
        algorithms.append(subdir.name)
        for csv_path in sorted(subdir.glob("*.csv")):
            csv_groups.setdefault(csv_path.name, []).append((subdir.name, csv_path))

    return algorithms, csv_groups


def merge_scene_csvs(scene_dir: Path, analyse_dir: Path) -> list[Path]:
    _, csv_groups = collect_csv_groups(scene_dir)
    merged_paths: list[Path] = []

    for csv_name, sources in sorted(csv_groups.items()):
        merged_frames: list[pd.DataFrame] = []
        for algorithm, csv_path in sources:
            df = clean_dataframe(csv_path)
            if df.empty:
                continue
            df.insert(0, "algorithm", algorithm)
            merged_frames.append(df)

        if not merged_frames:
            continue

        merged_df = pd.concat(merged_frames, ignore_index=True)
        merged_output = analyse_dir / csv_name
        merged_df.to_csv(merged_output, index=False)
        merged_paths.append(merged_output)
        print(f"[merge] {merged_output}")

    return merged_paths


def build_metric_output(output_name: str, metric: str) -> str:
    output_path = Path(output_name)
    return f"{output_path.stem}-{metric}{output_path.suffix}"


def plot_grouped_lines(merged_csv: Path, output_path: Path, x_axis: str, y_axis: str, title: str) -> bool:
    df = clean_dataframe(merged_csv)
    if df.empty or "algorithm" not in df.columns:
        return False

    if x_axis not in df.columns:
        x_axis = guess_x_axis(df.columns.tolist())

    if x_axis not in df.columns:
        return False

    algorithms = sorted(df["algorithm"].dropna().astype(str).unique())
    if not algorithms:
        return False

    plt.figure(figsize=(12, 7))
    mpl.rcParams["agg.path.chunksize"] = 10000

    plotted_count = 0
    if y_axis not in df.columns:
        plt.close()
        return False

    for index, algorithm in enumerate(algorithms):
        algo_df = df[df["algorithm"] == algorithm].copy()
        algo_df[x_axis] = pd.to_numeric(algo_df[x_axis], errors="coerce")
        algo_df[y_axis] = pd.to_numeric(algo_df[y_axis], errors="coerce")
        algo_df = algo_df.dropna(subset=[x_axis, y_axis])
        if algo_df.empty:
            continue
        plt.plot(
            algo_df[x_axis],
            algo_df[y_axis],
            label=algorithm,
            linewidth=1.5,
            marker=MARKERS[index % len(MARKERS)],
            markersize=4,
            markevery=max(len(algo_df) // 20, 1),
        )
        plotted_count += 1

    if plotted_count == 0:
        plt.close()
        return False

    plt.title(title, fontsize=14)
    plt.xlabel(x_axis, fontsize=12)
    plt.ylabel(y_axis, fontsize=12)
    plt.grid(True, linestyle="--", alpha=0.6)
    plt.legend(loc="best")
    plt.ylim(bottom=0)
    plt.savefig(output_path, dpi=300, bbox_inches="tight")
    plt.close()
    print(f"[plot] {output_path}")
    return True


def plot_scene_csvs(merged_paths: list[Path], analyse_dir: Path) -> None:
    for merged_csv in sorted(merged_paths):
        for job in build_plot_jobs(merged_csv.name):
            for y_axis in job["y_axes"]:
                plot_grouped_lines(
                    merged_csv=merged_csv,
                    output_path=analyse_dir / build_metric_output(job["output"], y_axis),
                    x_axis=job["x_axis"],
                    y_axis=y_axis,
                    title=f'{job["title"]}-{y_axis}',
                )


def prepare_analyse_dir(scene_dir: Path) -> Path:
    analyse_dir = scene_dir / "analyse"
    if analyse_dir.exists():
        shutil.rmtree(analyse_dir)
    analyse_dir.mkdir(parents=True, exist_ok=True)
    return analyse_dir


def main() -> int:
    args = parse_args()
    scene_dir = Path(args.scene_dir).resolve()

    if not scene_dir.is_dir():
        raise SystemExit(f"scene dir not found: {scene_dir}")

    analyse_dir = prepare_analyse_dir(scene_dir)
    merged_paths = merge_scene_csvs(scene_dir, analyse_dir)
    plot_scene_csvs(merged_paths, analyse_dir)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
