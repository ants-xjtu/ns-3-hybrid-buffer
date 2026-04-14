#!/usr/bin/env python3

import argparse
import csv
from pathlib import Path

import matplotlib.pyplot as plt


REPO_ROOT = Path(__file__).resolve().parents[3]
DEFAULT_RESULTS_ROOT = REPO_ROOT / "results" / "star-sim-test-04-relative-udp"
DEFAULT_OUTPUT_DIR = DEFAULT_RESULTS_ROOT / "summary"
TEST_NAME = "star-sim-test-04-relative-udp"
BMS = ["dt-evict", "bbm", "occamy", "dt-spill"]


def parse_args() -> argparse.Namespace:
    parser = argparse.ArgumentParser(
        description="Plot total dropped packets/bytes across bandwidth for the four relative-UDP BM modes."
    )
    parser.add_argument(
        "--results-root",
        type=Path,
        default=DEFAULT_RESULTS_ROOT,
        help="Root directory containing <bm>/<gbps>g-1ms/tm-stats-*.csv results",
    )
    parser.add_argument(
        "--output-dir",
        type=Path,
        default=DEFAULT_OUTPUT_DIR,
        help="Directory for summary CSV and plots",
    )
    parser.add_argument(
        "--segment-ms",
        type=int,
        default=1,
        help="Segment length encoded in result directory names, e.g. 1 for <gbps>g-1ms",
    )
    return parser.parse_args()


def read_last_row(csv_path: Path) -> dict[str, str]:
    with csv_path.open(newline="", encoding="ascii") as handle:
        reader = csv.DictReader(handle)
        last_row = None
        for row in reader:
            last_row = row
    if last_row is None:
        raise ValueError(f"CSV has no data rows: {csv_path}")
    return last_row


def collect_rows(results_root: Path, segment_ms: int) -> list[dict[str, object]]:
    rows: list[dict[str, object]] = []
    for bm in BMS:
        bm_dir = results_root / bm
        if not bm_dir.is_dir():
            continue

        for run_dir in sorted(bm_dir.glob(f"*g-{segment_ms}ms")):
            name = run_dir.name
            gbps_text = name.split("g-", 1)[0]
            gbps = int(gbps_text)
            tm_stats = run_dir / f"tm-stats-{TEST_NAME}.csv"
            if not tm_stats.is_file():
                continue

            last_row = read_last_row(tm_stats)
            rows.append(
                {
                    "bm": bm,
                    "gbps": gbps,
                    "total_dropped_pkts": int(float(last_row["total_dropped_pkts"])),
                    "total_dropped_bytes": int(float(last_row["total_dropped_bytes"])),
                }
            )

    rows.sort(key=lambda row: (row["bm"], row["gbps"]))
    return rows


def write_summary_csv(rows: list[dict[str, object]], output_csv: Path) -> None:
    output_csv.parent.mkdir(parents=True, exist_ok=True)
    with output_csv.open("w", newline="", encoding="ascii") as handle:
        writer = csv.DictWriter(
            handle,
            fieldnames=["bm", "gbps", "total_dropped_pkts", "total_dropped_bytes"],
        )
        writer.writeheader()
        writer.writerows(rows)


def plot_metric(rows: list[dict[str, object]], metric: str, output_png: Path, title: str, ylabel: str) -> None:
    output_png.parent.mkdir(parents=True, exist_ok=True)
    plt.figure(figsize=(10, 6))
    for bm in BMS:
        bm_rows = [row for row in rows if row["bm"] == bm]
        if not bm_rows:
            continue
        x = [row["gbps"] for row in bm_rows]
        y = [row[metric] for row in bm_rows]
        plt.plot(x, y, marker="o", linewidth=2, label=bm)

    plt.title(title)
    plt.xlabel("Bandwidth (Gbps)")
    plt.ylabel(ylabel)
    plt.grid(True, linestyle="--", alpha=0.5)
    plt.legend()
    plt.tight_layout()
    plt.savefig(output_png, dpi=300)
    plt.close()


def main() -> int:
    args = parse_args()
    rows = collect_rows(args.results_root, args.segment_ms)
    if not rows:
        raise ValueError(f"no matching tm-stats files found under {args.results_root}")

    output_csv = args.output_dir / "relative-udp-drop-summary.csv"
    write_summary_csv(rows, output_csv)

    plot_metric(
        rows,
        "total_dropped_pkts",
        args.output_dir / "drop-pkts-vs-gbps.png",
        "Relative UDP Total Dropped Packets vs Bandwidth",
        "Total Dropped Packets",
    )
    plot_metric(
        rows,
        "total_dropped_bytes",
        args.output_dir / "drop-bytes-vs-gbps.png",
        "Relative UDP Total Dropped Bytes vs Bandwidth",
        "Total Dropped Bytes",
    )

    print(f"Wrote summary CSV to {output_csv}")
    print(f"Wrote plots to {args.output_dir}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
