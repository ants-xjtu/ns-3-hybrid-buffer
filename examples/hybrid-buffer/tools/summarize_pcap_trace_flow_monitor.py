#!/usr/bin/env python3

import argparse
import csv
import re
import xml.etree.ElementTree as ET
from pathlib import Path


REPO_ROOT = Path(__file__).resolve().parents[3]
DEFAULT_RESULTS_ROOT = REPO_ROOT / "results" / "star-sim-backbone" / "pcap-trace" / "star-sim-backbone-trace"
DEFAULT_OUTPUT_CSV = DEFAULT_RESULTS_ROOT / "summary" / "pcap-trace-flow-monitor-summary.csv"
TEST_NAME = "star-sim-backbone-trace"
THEMIS_SBM_BMS = [
    f"themis-sbm-o{swap_out}-i{swap_in}"
    for swap_out in (16, 8, 4, 2)
    for swap_in in ("1", "0p5", "0p25", "0p125")
]
BMS = [
    "dt-sram",
    "dt",
    "bbm",
    "occamy",
    "pushout",
    "themis",
    *THEMIS_SBM_BMS,
    "dt-spill",
    "dt-bandwidth-aware",
    "dt-proactive",
    "bbm-reactive",
    "bbm-pushout",
    "bbm-bandwidth-agnostic",
]
DT_VARIANT_BMS = ("dt-spill", "dt-bandwidth-aware", "dt-proactive")
BBM_VARIANT_BMS = ("bbm-reactive", "bbm-pushout", "bbm-bandwidth-agnostic")
SUMMARY_BMS = [bm for bm in BMS if bm not in DT_VARIANT_BMS + BBM_VARIANT_BMS]


def parse_bm_filter(value: str) -> list[str]:
    requested = [item.strip().lower() for item in value.replace(",", " ").split() if item.strip()]
    invalid = [bm for bm in requested if bm not in BMS]
    if invalid:
        raise argparse.ArgumentTypeError(f"invalid BM(s): {invalid}; valid options: {BMS}")
    return list(dict.fromkeys(requested))


def parse_args() -> argparse.Namespace:
    parser = argparse.ArgumentParser(
        description="Summarize per-run flow-monitor XML totals for pcap-trace star-sim results."
    )
    parser.add_argument(
        "--results-root",
        type=Path,
        default=DEFAULT_RESULTS_ROOT,
        help="Root directory containing <bm>/<gbps>g-1ms/flow-monitor/flow-monitor-*.xml",
    )
    parser.add_argument(
        "--output",
        type=Path,
        default=DEFAULT_OUTPUT_CSV,
        help="Output summary CSV path",
    )
    parser.add_argument(
        "--bm",
        type=parse_bm_filter,
        default=list(SUMMARY_BMS),
        help="BM list to include, comma- or space-separated. Default: non-BBM-ablation modes.",
    )
    parser.add_argument(
        "--segment-ms",
        type=int,
        default=1,
        help="Segment length encoded in result directory names, e.g. 1 for <gbps>g-1ms",
    )
    return parser.parse_args()


def _flow_stats(xml_path: Path) -> ET.Element:
    # Classifiers also contain Flow elements, but those carry no packet counters.
    try:
        stats = ET.parse(xml_path).getroot().find("FlowStats")
    except ET.ParseError as error:
        raise ValueError(f"{xml_path}: invalid FlowMonitor XML: {error}") from error
    if stats is None:
        raise ValueError(f"FlowStats section missing in {xml_path}")
    return stats


def transmitted_packets(xml_path: Path) -> int:
    """Read a strict TX denominator independent of receiver and loss accounting."""
    total = 0
    for flow in _flow_stats(xml_path).iterfind("Flow"):
        try:
            count = int(flow.attrib["txPackets"])
        except (KeyError, ValueError) as error:
            raise ValueError(f"{xml_path}: missing or invalid txPackets: {error}") from error
        if count < 0:
            raise ValueError(f"{xml_path}: negative txPackets")
        total += count
    if not total:
        raise ValueError(f"{xml_path}: no transmitted packets in FlowStats")
    return total


def summarize_flow_monitor(xml_path: Path) -> dict[str, int]:
    totals = {
        "tx_packets": 0,
        "rx_packets": 0,
        "lost_packets": 0,
        "tx_bytes": 0,
        "rx_bytes": 0,
    }
    for flow in _flow_stats(xml_path).iterfind("Flow"):
        lost_packets = int(flow.attrib.get("lostPackets", 0))
        if lost_packets != 0:
            flow_id = flow.attrib.get("flowId", "unknown")
            raise ValueError(
                f"FlowMonitor lostPackets must be zero: {xml_path} "
                f"(flowId={flow_id}, lostPackets={lost_packets})"
            )
        totals["tx_packets"] += int(flow.attrib.get("txPackets", 0))
        totals["rx_packets"] += int(flow.attrib.get("rxPackets", 0))
        totals["lost_packets"] += lost_packets
        totals["tx_bytes"] += int(flow.attrib.get("txBytes", 0))
        totals["rx_bytes"] += int(flow.attrib.get("rxBytes", 0))
    return totals


def derive_drop_totals(totals: dict[str, int]) -> tuple[int, int]:
    dropped_packets = totals["tx_packets"] - totals["rx_packets"]
    dropped_bytes = totals["tx_bytes"] - totals["rx_bytes"]
    if dropped_packets < 0 or dropped_bytes < 0:
        raise ValueError(f"flow-monitor totals are inconsistent: {totals}")
    return dropped_packets, dropped_bytes


DURATION_RE = r"([0-9]+(?:\.[0-9]+)?)(us|ms)"


def parse_duration_us(value: str, unit: str) -> int:
    multiplier = 1 if unit.lower() == "us" else 1000
    return int(round(float(value) * multiplier))


def parse_run_gbps(run_dir: Path, segment_ms: int) -> float | None:
    detailed_match = re.match(
        rf"^([0-9]+(?:\.[0-9]+)?)G-([0-9]+(?:\.[0-9]+)?)%-{DURATION_RE}-{DURATION_RE}$",
        run_dir.name,
        re.IGNORECASE,
    )
    if detailed_match:
        total_us = parse_duration_us(detailed_match.group(5), detailed_match.group(6))
        if total_us != segment_ms * 1000:
            return None
        return float(detailed_match.group(1)) * float(detailed_match.group(2)) / 100.0

    load_match = re.match(
        r"^([0-9]+(?:\.[0-9]+)?)G-([0-9]+(?:\.[0-9]+)?)%-([0-9]+)ms$",
        run_dir.name,
        re.IGNORECASE,
    )
    if load_match:
        if int(load_match.group(3)) != segment_ms:
            return None
        return float(load_match.group(1)) * float(load_match.group(2)) / 100.0

    legacy_match = re.match(r"^([0-9]+(?:\.[0-9]+)?)g-([0-9]+)ms$", run_dir.name, re.IGNORECASE)
    if legacy_match:
        if int(legacy_match.group(2)) != segment_ms:
            return None
        return float(legacy_match.group(1))

    return None


def collect_rows(
    results_root: Path,
    segment_ms: int,
    bms: list[str] | None = None,
) -> list[dict[str, object]]:
    rows: list[dict[str, object]] = []
    for bm in BMS if bms is None else bms:
        bm_dir = results_root / bm
        if not bm_dir.is_dir():
            continue

        for run_dir in sorted(path for path in bm_dir.iterdir() if path.is_dir()):
            gbps = parse_run_gbps(run_dir, segment_ms)
            if gbps is None:
                continue
            xml_path = run_dir / "flow-monitor" / f"flow-monitor-{TEST_NAME}.xml"
            if not xml_path.is_file():
                continue

            totals = summarize_flow_monitor(xml_path)
            tx_packets = totals["tx_packets"]
            rx_packets = totals["rx_packets"]
            dropped_packets, dropped_bytes = derive_drop_totals(totals)
            rows.append(
                {
                    "bm": bm,
                    "gbps": gbps,
                    **totals,
                    "total_dropped_packets": dropped_packets,
                    "total_dropped_bytes": dropped_bytes,
                    "delivery_ratio": (rx_packets / tx_packets) if tx_packets else 0.0,
                    "drop_rate": (dropped_packets / tx_packets) if tx_packets else 0.0,
                }
            )

    rows.sort(key=lambda row: (row["bm"], row["gbps"]))
    return rows


def write_rows(rows: list[dict[str, object]], output_csv: Path) -> None:
    output_csv.parent.mkdir(parents=True, exist_ok=True)
    with output_csv.open("w", newline="", encoding="ascii") as handle:
        writer = csv.DictWriter(
            handle,
            fieldnames=[
                "bm",
                "gbps",
                "tx_packets",
                "rx_packets",
                "lost_packets",
                "total_dropped_packets",
                "tx_bytes",
                "rx_bytes",
                "total_dropped_bytes",
                "delivery_ratio",
                "drop_rate",
            ],
        )
        writer.writeheader()
        writer.writerows(rows)


def main() -> int:
    args = parse_args()
    rows = collect_rows(args.results_root, args.segment_ms, args.bm)
    if not rows:
        raise ValueError(f"no matching flow-monitor XML files found under {args.results_root}")
    write_rows(rows, args.output)
    print(f"Wrote {len(rows)} rows to {args.output}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
