#!/usr/bin/env python3

import argparse
import logging
import sys
from pathlib import Path

SCRIPT_DIR = Path(__file__).resolve().parent
if str(SCRIPT_DIR) not in sys.path:
    sys.path.insert(0, str(SCRIPT_DIR))

import plot_pcap_trace_drop_summary as common


DEFAULT_RESULTS_ROOT = common.DEFAULT_RESULTS_ROOT
DEFAULT_OUTPUT_DIR = common.DEFAULT_OUTPUT_DIR
LOGGER = logging.getLogger("pcap_trace_scenario_summary")


def parse_args() -> argparse.Namespace:
    parser = argparse.ArgumentParser(
        description=(
            "Generate one congested-VOQ-over-time figure per load with all BM modes "
            "on the same figure."
        )
    )
    parser.add_argument(
        "--results-root",
        type=Path,
        default=DEFAULT_RESULTS_ROOT,
        help="Root directory containing <bm>/<load>% results",
    )
    parser.add_argument(
        "--output-dir",
        type=Path,
        default=DEFAULT_OUTPUT_DIR,
        help="Directory for per-load congested VOQ plots",
    )
    parser.add_argument(
        "--segment-ms",
        type=int,
        default=1,
        help="Total trace length encoded in result directory names, e.g. 1 for <link>G-<load>%-10us-1ms",
    )
    parser.add_argument(
        "--segment-us",
        type=int,
        default=None,
        help="Total trace length in microseconds. Overrides --segment-ms and supports sub-millisecond traces.",
    )
    parser.add_argument(
        "--input-bin-us",
        type=int,
        default=10,
        help="Input trace bin size used in result directory names. Default: 10",
    )
    parser.add_argument(
        "--link-gbps",
        type=float,
        default=None,
        help="Only include new-format run directories with this link rate, e.g. 100 for 100G",
    )
    parser.add_argument(
        "--bm",
        type=common.parse_bm_filter,
        default=list(common.SUMMARY_BMS),
        help="BM list to include, comma- or space-separated. Default: all known BMs",
    )
    parser.add_argument(
        "--test-name",
        default=None,
        help="Scenario test name. Defaults to auto-detect per run directory.",
    )
    parser.add_argument(
        "--log-level",
        default="INFO",
        choices=("DEBUG", "INFO", "WARNING", "ERROR"),
        help="Logging verbosity for progress reporting.",
    )
    return parser.parse_args()


def main() -> int:
    args = parse_args()
    common.configure_logging(getattr(args, "log_level", "INFO"))
    total_us = args.segment_us if args.segment_us is not None else args.segment_ms * 1000
    args.output_dir = common.resolve_output_dir(
        args.output_dir,
        args.link_gbps,
        getattr(args, "input_bin_us", 10),
        total_us,
    )
    LOGGER.info(
        "Starting pcap-trace scenario summary: results_root=%s output_dir=%s "
        "total_us=%d input_bin_us=%s link_gbps=%s bm=%s test_name=%s",
        args.results_root,
        args.output_dir,
        total_us,
        args.input_bin_us,
        args.link_gbps,
        args.bm,
        args.test_name,
    )
    congested_voq_series = common.collect_congested_voq_series(
        args.results_root,
        total_us,
        args.test_name,
        args.link_gbps,
        args.bm,
        args.input_bin_us,
    )
    written = common.write_scenario_congested_voq_outputs(
        congested_voq_series,
        args.output_dir,
    )
    LOGGER.info("Finished pcap-trace scenario summary for %s", args.results_root)
    if written:
        scenario_dir = args.output_dir / "scenario"
        print(f"Wrote scenario congested VOQ plots to {scenario_dir}")
    else:
        print("No matching congested VOQ traces found; no plots written")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
