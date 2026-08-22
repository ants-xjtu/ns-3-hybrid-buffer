#!/usr/bin/env python3
"""Plot generated pcap-trace flow-size CDFs and write mean/P99 summaries."""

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
DEFAULT_RESULTS_ROOT = REPO_ROOT / "results" / "star-sim-backbone" / "pcap-trace"
DEFAULT_OUTPUT_DIR = DEFAULT_RESULTS_ROOT / "flow-size-cdf"
LOGGER = logging.getLogger("pcap_trace_flow_size_cdf")
FLOW_CSV_NAME = "generated-traffic-flows.csv"
RATE_LOAD_RE = re.compile(r"[0-9]+(?:\.[0-9]+)?G-[0-9]+(?:\.[0-9]+)?%(?:-.+)?")
LOAD_PERCENT_RE = re.compile(r"[0-9]+(?:\.[0-9]+)?%")
DURATION_RE = r"([0-9]+(?:\.[0-9]+)?)(us|ms)"
RUN_DIR_RE = re.compile(
    rf"^([0-9]+(?:\.[0-9]+)?)G-([0-9]+(?:\.[0-9]+)?)%-{DURATION_RE}-{DURATION_RE}$",
    re.IGNORECASE,
)
SCENARIO_DIR_RE = re.compile(
    rf"^[0-9]+(?:\.[0-9]+)?G-{DURATION_RE}-{DURATION_RE}"
    rf"(?:-timeslice-{DURATION_RE})?(?:-aggregate)?$",
    re.IGNORECASE,
)
DESTINATION_DIR_RE = re.compile(
    r"^(?:ip|prefix|pure-ecmp|prefix-ecmp-[0-9]+way)$", re.IGNORECASE
)


def format_number(value: float) -> str:
    return f"{value:g}"


def format_duration_us(duration_us: int) -> str:
    if duration_us % 1000 == 0:
        return f"{duration_us // 1000}ms"
    return f"{duration_us}us"


def parse_duration_us(value: str, unit: str) -> int:
    return int(round(float(value) * (1 if unit.lower() == "us" else 1000)))


def parse_run_dir(run_dir: Path) -> tuple[float, int, int] | None:
    match = RUN_DIR_RE.fullmatch(run_dir.name)
    if match is None:
        return None
    return (
        float(match.group(1)),
        parse_duration_us(match.group(3), match.group(4)),
        parse_duration_us(match.group(5), match.group(6)),
    )


def flow_size_cdf_dir_name(link_gbps: float, input_bin_us: int, total_us: int) -> str:
    return (
        f"flow-size-cdf-{format_number(link_gbps)}G-"
        f"{format_duration_us(input_bin_us)}-{format_duration_us(total_us)}"
    )


def resolve_output_dir(
    output_dir: Path,
    link_gbps: float | None,
    input_bin_us: int | None,
    total_us: int | None,
) -> Path:
    parent = output_dir.parent
    parent_is_scenario = SCENARIO_DIR_RE.fullmatch(parent.name)
    parent_is_destination = (
        DESTINATION_DIR_RE.fullmatch(parent.name)
        and SCENARIO_DIR_RE.fullmatch(parent.parent.name)
    )
    parent_is_run_group = (
        parent.name in {"comparison", "ablation"}
        and (
            SCENARIO_DIR_RE.fullmatch(parent.parent.name)
            or (
                DESTINATION_DIR_RE.fullmatch(parent.parent.name)
                and SCENARIO_DIR_RE.fullmatch(parent.parent.parent.name)
            )
        )
    )
    if (
        output_dir.name != "flow-size-cdf"
        or parent_is_scenario
        or parent_is_destination
        or parent_is_run_group
        or link_gbps is None
        or input_bin_us is None
        or total_us is None
    ):
        return output_dir
    return output_dir.parent / flow_size_cdf_dir_name(link_gbps, input_bin_us, total_us)


def parse_args() -> argparse.Namespace:
    parser = argparse.ArgumentParser(
        description="Plot generated pcap-trace flow-size CDFs and write mean/P99 statistics."
    )
    parser.add_argument("--results-root", type=Path, default=DEFAULT_RESULTS_ROOT)
    parser.add_argument("--output-dir", type=Path, default=DEFAULT_OUTPUT_DIR)
    parser.add_argument("--link-gbps", type=float, default=None)
    parser.add_argument("--input-bin-us", type=int, default=None)
    parser.add_argument(
        "--segment-us",
        type=int,
        default=None,
        help="Total trace duration in microseconds.",
    )
    parser.add_argument(
        "--segment-ms",
        type=int,
        default=None,
        help="Deprecated millisecond duration alternative to --segment-us.",
    )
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


def find_rate_load_dir(flow_csv: Path, results_root: Path) -> Path | None:
    for parent in (flow_csv.parent, *flow_csv.parents):
        if parent == results_root.parent:
            break
        if RATE_LOAD_RE.fullmatch(parent.name) or LOAD_PERCENT_RE.fullmatch(parent.name):
            return parent
    return None


def read_flow_sizes(flow_csv: Path) -> list[int]:
    with flow_csv.open(newline="", encoding="ascii") as handle:
        reader = csv.DictReader(handle)
        if "flow_size_bytes" not in (reader.fieldnames or []):
            raise ValueError(f"missing flow_size_bytes column in {flow_csv}")
        return [int(row["flow_size_bytes"]) for row in reader]


def collect_flow_sizes(
    results_root: Path,
    link_gbps: float | None = None,
    input_bin_us: int | None = None,
    total_us: int | None = None,
) -> dict[str, list[int]]:
    candidates: dict[str, list[Path]] = defaultdict(list)
    for flow_csv in sorted(results_root.rglob(FLOW_CSV_NAME)):
        rate_load_dir = find_rate_load_dir(flow_csv, results_root)
        if rate_load_dir is None:
            continue
        metadata = parse_run_dir(rate_load_dir)
        rate_load = rate_load_dir.name
        load_only_match = LOAD_PERCENT_RE.fullmatch(rate_load_dir.name)
        if metadata is None and load_only_match and all(
            value is not None for value in (link_gbps, input_bin_us, total_us)
        ):
            load_percent = float(load_only_match.group().removesuffix("%"))
            metadata = (link_gbps, input_bin_us, total_us)
            rate_load = f"{format_number(link_gbps)}G-{format_number(load_percent)}%"
        if any(value is not None for value in (link_gbps, input_bin_us, total_us)):
            if metadata is None:
                continue
            run_link_gbps, run_input_bin_us, run_total_us = metadata
            if (
                (link_gbps is not None and abs(run_link_gbps - link_gbps) > 1e-9)
                or (input_bin_us is not None and run_input_bin_us != input_bin_us)
                or (total_us is not None and run_total_us != total_us)
            ):
                continue
        candidates[rate_load].append(flow_csv)

    grouped: dict[str, list[int]] = {}
    for rate_load, files in sorted(candidates.items()):
        # Buffer-management variants share the same generated trace demand;
        # retain one representative so they do not change the CDF weighting.
        grouped[rate_load] = read_flow_sizes(files[0])
        if len(files) > 1:
            LOGGER.info(
                "Using %s as the representative for %s (%d matching runs)",
                files[0],
                rate_load,
                len(files),
            )
    return grouped


def percentile_99(values: list[int]) -> int:
    if not values:
        return 0
    ordered = sorted(values)
    return ordered[max(0, (99 * len(ordered) + 99) // 100 - 1)]


def write_outputs(flow_sizes: dict[str, list[int]], output_dir: Path) -> None:
    output_dir.mkdir(parents=True, exist_ok=True)
    summary_path = output_dir / "pcap-trace-flow-size-summary.csv"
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
        axis.set_title(f"PCAP Trace Flow Size CDF ({rate_load})")
        axis.set_xlabel("Flow Size (B)")
        axis.set_ylabel("CDF (%)")
        axis.set_ylim(0.0, 100.0)
        axis.grid(True, alpha=0.3)
        figure.tight_layout()
        stem = output_dir / f"pcap-trace-flow-size-cdf-{rate_load}"
        figure.savefig(stem.with_suffix(".png"))
        figure.savefig(stem.with_suffix(".pdf"))
        plt.close(figure)


def main() -> int:
    args = parse_args()
    configure_logging(args.log_level)
    total_us = args.segment_us
    if total_us is None and args.segment_ms is not None:
        total_us = args.segment_ms * 1000
    args.output_dir = resolve_output_dir(
        args.output_dir, args.link_gbps, args.input_bin_us, total_us
    )
    flow_sizes = collect_flow_sizes(
        args.results_root, args.link_gbps, args.input_bin_us, total_us
    )
    if not flow_sizes:
        LOGGER.warning("No %s files found under %s", FLOW_CSV_NAME, args.results_root)
        return 0
    write_outputs(flow_sizes, args.output_dir)
    LOGGER.info("Wrote pcap-trace flow-size CDFs and summary to %s", args.output_dir)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
