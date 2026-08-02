#!/usr/bin/env python3

import argparse
import re
import subprocess
import sys
from pathlib import Path


REPO_ROOT = Path(__file__).resolve().parents[3]
DEFAULT_TRACE_ROOT = REPO_ROOT / "results"
DEFAULT_OUTPUT_ROOT = REPO_ROOT / "results" / "star-sim-backbone" / "pcap-trace" / "star-sim-backbone-trace"
DEFAULT_BINARY = REPO_ROOT / "build" / "examples" / "hybrid-buffer" / "ns3.37-star-sim-backbone-trace-optimized"


def parse_args() -> argparse.Namespace:
    parser = argparse.ArgumentParser(
        description="Batch-run star-sim-backbone-trace across generated trace directories."
    )
    parser.add_argument(
        "--trace-root",
        type=Path,
        default=DEFAULT_TRACE_ROOT,
        help="Root directory containing random-segment-traces-*g-*ms trace directories",
    )
    parser.add_argument(
        "--output-root",
        type=Path,
        default=DEFAULT_OUTPUT_ROOT,
        help="Root directory for per-run simulation outputs",
    )
    parser.add_argument(
        "--binary",
        type=Path,
        default=DEFAULT_BINARY,
        help="Path to the built star-sim-backbone-trace binary",
    )
    parser.add_argument("--topology-yaml", type=Path, default=None, help="Topology YAML passed to the trace scenario")
    parser.add_argument("--start-gbps", type=int, default=30, help="Inclusive starting Gbps to run")
    parser.add_argument("--end-gbps", type=int, default=90, help="Inclusive ending Gbps to run")
    parser.add_argument("--step-gbps", type=int, default=10, help="Step size in Gbps")
    parser.add_argument("--segment-us", type=int, default=1000, help="Segment length in microseconds")
    parser.add_argument("--port-count", type=int, default=32, help="Number of ports / hosts")
    parser.add_argument("--link-delay-us", type=int, default=1, help="One-way link delay in microseconds")
    parser.add_argument("--mtu", type=int, default=1500, help="Link MTU in bytes")
    parser.add_argument("--pkt-size", type=int, default=1000, help="UDP payload size in bytes")
    parser.add_argument("--host-queue-mb", type=int, default=64, help="Per-host queue size in MiB")
    parser.add_argument("--drain-guard-us", type=int, default=10, help="Extra drain time after last event")
    parser.add_argument("--bm", default="DT", help="Buffer management mode")
    parser.add_argument("--enable-8qos", action="store_true", help="Map UDP destination ports across 8 traffic classes")
    parser.add_argument("--default-traffic-class", type=int, default=7, help="Default traffic class when --enable-8qos is not set")
    parser.add_argument("--enable-tracing", action="store_true", help="Enable star-sim tracing")
    parser.add_argument("--dry-run", action="store_true", help="Print commands without executing them")
    return parser.parse_args()


def validate_args(args: argparse.Namespace) -> None:
    if not args.binary.exists():
        raise ValueError(f"binary does not exist: {args.binary}")
    if args.start_gbps <= 0:
        raise ValueError("start-gbps must be positive")
    if args.end_gbps < args.start_gbps:
        raise ValueError("end-gbps must be >= start-gbps")
    if args.step_gbps <= 0:
        raise ValueError("step-gbps must be positive")
    if args.default_traffic_class < 0:
        raise ValueError("default-traffic-class must be non-negative")
    if args.topology_yaml is not None and not args.topology_yaml.exists():
        raise ValueError(f"topology YAML does not exist: {args.topology_yaml}")


def iter_targets(args: argparse.Namespace):
    gbps = args.start_gbps
    while gbps <= args.end_gbps:
        yield gbps
        gbps += args.step_gbps


def build_trace_dir(trace_root: Path, target_gbps: int, segment_us: int) -> Path:
    segment_ms = segment_us // 1000
    return trace_root / f"random-segment-traces-{target_gbps}g-{segment_ms}ms"


def build_output_dir(output_root: Path, target_gbps: int, segment_us: int) -> Path:
    segment_ms = segment_us // 1000
    return output_root / f"{target_gbps}g-{segment_ms}ms"


def ensure_trace_dir(trace_dir: Path) -> None:
    if not trace_dir.is_dir():
        raise ValueError(f"trace directory does not exist: {trace_dir}")
    csv_files = sorted(trace_dir.glob("*.csv"))
    if len(csv_files) != 32:
        raise ValueError(f"trace directory must contain 32 CSV files: {trace_dir}")


def build_command(args: argparse.Namespace, target_gbps: int) -> list[str]:
    trace_dir = build_trace_dir(args.trace_root, target_gbps, args.segment_us)
    ensure_trace_dir(trace_dir)
    output_dir = build_output_dir(args.output_root, target_gbps, args.segment_us)
    output_dir.mkdir(parents=True, exist_ok=True)

    cmd = [
        str(args.binary),
        f"--CsvDir={trace_dir}",
        f"--OutputDir={output_dir}",
        f"--PortRateGbps={target_gbps}",
        f"--PortCount={args.port_count}",
        f"--LinkDelayUs={args.link_delay_us}",
        f"--Mtu={args.mtu}",
        f"--PktSize={args.pkt_size}",
        f"--HostQueueMb={args.host_queue_mb}",
        f"--DrainGuardUs={args.drain_guard_us}",
        f"--bm={args.bm}",
        f"--Enable8Qos={1 if args.enable_8qos else 0}",
        f"--DefaultTrafficClass={args.default_traffic_class}",
        f"--EnableTracing={1 if args.enable_tracing else 0}",
    ]
    if args.topology_yaml is not None:
        cmd.append(f"--TopologyYaml={args.topology_yaml}")
    return cmd


def main() -> int:
    args = parse_args()
    validate_args(args)

    for target_gbps in iter_targets(args):
        cmd = build_command(args, target_gbps)
        print(f"[run] {target_gbps}Gbps")
        print(" ".join(cmd))
        if args.dry_run:
            continue
        subprocess.run(cmd, check=True)

    return 0


if __name__ == "__main__":
    raise SystemExit(main())
