#!/usr/bin/env python3
"""Plot traffic-matrix generated flow-size CDFs for every rate/load directory."""

import argparse
import csv
import logging
import re
from collections import defaultdict
from pathlib import Path

import matplotlib

matplotlib.use("Agg")
import matplotlib.pyplot as plt


REPO_ROOT = Path(__file__).resolve().parents[3]
DEFAULT_RESULTS_ROOT = REPO_ROOT / "results" / "star-sim-backbone" / "traffic-matrix"
DEFAULT_OUTPUT_DIR = DEFAULT_RESULTS_ROOT / "flow-size-cdf"
LOGGER = logging.getLogger("traffic_matrix_flow_size_cdf")
RATE_LOAD_RE = re.compile(r"[0-9]+(?:\.[0-9]+)?G-[0-9]+(?:\.[0-9]+)?%")
FLOW_CSV_NAME = "generated-traffic-flows.csv"
TOPOLOGY_KINDS = ("brain", "geant22", "germany17", "germany50")


def parse_args() -> argparse.Namespace:
    parser = argparse.ArgumentParser(
        description="Plot generated traffic-matrix flow-size CDFs and write mean/P99 statistics."
    )
    parser.add_argument("--results-root", type=Path, default=DEFAULT_RESULTS_ROOT)
    parser.add_argument("--output-dir", type=Path, default=DEFAULT_OUTPUT_DIR)
    parser.add_argument(
        "--log-level",
        default="INFO",
        choices=("DEBUG", "INFO", "WARNING", "ERROR"),
    )
    return parser.parse_args()


def configure_logging(level_name: str) -> None:
    logging.basicConfig(
        level=getattr(logging, level_name),
        format="%(asctime)s %(levelname)s %(message)s",
        datefmt="%H:%M:%S",
    )


def scenario_label(results_root: Path) -> str:
    for path in (results_root, *results_root.parents):
        name = path.name.lower()
        for kind in TOPOLOGY_KINDS:
            if kind in name:
                return kind
    return results_root.name


def find_rate_load_dir(flow_csv: Path, results_root: Path) -> Path | None:
    for parent in (flow_csv.parent, *flow_csv.parents):
        if parent == results_root.parent:
            break
        if RATE_LOAD_RE.fullmatch(parent.name):
            return parent
    return None


def read_flow_sizes(flow_csv: Path) -> list[int]:
    with flow_csv.open(newline="", encoding="ascii") as handle:
        reader = csv.DictReader(handle)
        if "flow_size_bytes" not in (reader.fieldnames or []):
            raise ValueError(f"missing flow_size_bytes column in {flow_csv}")
        return [int(row["flow_size_bytes"]) for row in reader]


def collect_flow_sizes(results_root: Path) -> dict[str, list[int]]:
    candidates: dict[str, list[Path]] = defaultdict(list)
    for flow_csv in sorted(results_root.rglob(FLOW_CSV_NAME)):
        rate_load_dir = find_rate_load_dir(flow_csv, results_root)
        if rate_load_dir is not None:
            candidates[rate_load_dir.name].append(flow_csv)

    grouped: dict[str, list[int]] = {}
    for rate_load, files in sorted(candidates.items()):
        # Every BM run for one rate/load uses the same generated matrix flows. Use one
        # representative instead of weighting the CDF by the number of BM variants.
        grouped[rate_load] = read_flow_sizes(files[0])
        if len(files) > 1:
            LOGGER.info("Using %s as the representative for %s (%d matching runs)",
                        files[0], rate_load, len(files))
    return grouped


def percentile_99(values: list[int]) -> int:
    if not values:
        return 0
    ordered = sorted(values)
    return ordered[max(0, (99 * len(ordered) + 99) // 100 - 1)]


def write_outputs(flow_sizes: dict[str, list[int]], output_dir: Path, scenario: str) -> None:
    output_dir.mkdir(parents=True, exist_ok=True)
    summary_path = output_dir / "traffic-matrix-flow-size-summary.csv"
    with summary_path.open("w", newline="", encoding="ascii") as handle:
        writer = csv.DictWriter(
            handle,
            fieldnames=("rate_load", "flow_count", "avg_flow_size_bytes", "p99_flow_size_bytes"),
        )
        writer.writeheader()
        for rate_load, values in sorted(flow_sizes.items()):
            if not values:
                continue
            writer.writerow(
                {
                    "rate_load": rate_load,
                    "flow_count": len(values),
                    "avg_flow_size_bytes": sum(values) / len(values),
                    "p99_flow_size_bytes": percentile_99(values),
                }
            )

    for rate_load, values in sorted(flow_sizes.items()):
        if not values:
            continue
        ordered = sorted(values)
        cdf = [100.0 * (index + 1) / len(ordered) for index in range(len(ordered))]
        figure, axis = plt.subplots()
        axis.step(ordered, cdf, where="post")
        axis.set_title(f"Traffic Matrix ({scenario}) Flow Size CDF ({rate_load})")
        axis.set_xlabel("Flow Size (B)")
        axis.set_ylabel("CDF (%)")
        axis.set_ylim(0.0, 100.0)
        axis.grid(True, alpha=0.3)
        figure.tight_layout()
        stem = output_dir / f"traffic-matrix-flow-size-cdf-{rate_load}"
        figure.savefig(stem.with_suffix(".png"))
        figure.savefig(stem.with_suffix(".pdf"))
        plt.close(figure)


def main() -> int:
    args = parse_args()
    configure_logging(args.log_level)
    flow_sizes = collect_flow_sizes(args.results_root)
    if not flow_sizes:
        LOGGER.warning("No %s files found under %s", FLOW_CSV_NAME, args.results_root)
        return 0
    write_outputs(flow_sizes, args.output_dir, scenario_label(args.results_root))
    LOGGER.info("Wrote flow-size CDFs and summary to %s", args.output_dir)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
