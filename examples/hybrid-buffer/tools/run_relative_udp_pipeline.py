#!/usr/bin/env python3

import argparse
import re
import subprocess
import sys
from concurrent.futures import FIRST_COMPLETED, ThreadPoolExecutor, wait
from pathlib import Path


REPO_ROOT = Path(__file__).resolve().parents[3]
TEST_NAME = "star-sim-backbone-trace"
DEFAULT_RESULT_BASE = REPO_ROOT / "results" / "star-sim-backbone-tests" / "relative-udp-variants"
DEFAULT_TRACE_ROOT = REPO_ROOT / "examples" / "hybrid-buffer" / "star-sim-backbone-tests" / "traces"
DEFAULT_INPUT = REPO_ROOT / "202604111400.single-node-backbone-10us.csv"
DEFAULT_RESULTS_ROOT = DEFAULT_TRACE_ROOT
DEFAULT_SIM_OUTPUT_ROOT = DEFAULT_RESULT_BASE / "runs" / TEST_NAME
TRACE_BATCH_SCRIPT = REPO_ROOT / "examples/hybrid-buffer/tools/batch_sample_single_node_backbone_segments.py"
SUMMARY_PLOT_SCRIPT = REPO_ROOT / "examples/hybrid-buffer/tools/plot_relative_udp_drop_summary.py"
DEFAULT_BINARY = REPO_ROOT / "build" / "examples" / "hybrid-buffer" / "ns3.37-star-sim-backbone-trace-optimized"
PLOT_SCRIPT = REPO_ROOT / "scripts" / "plot-stats.py"
SPLIT_SCRIPT = REPO_ROOT / "scripts" / "split-stats.py"

# Must stay in sync with ConfigBufferManagement() in
# examples/hybrid-buffer/star-sim-backbone-tests/star-sim-backbone-trace.cc
VALID_BMS = ("dt-evict", "bbm", "occamy", "pushout", "dt-spill", "themis")


def infer_test_name(binary: Path) -> str:
    match = re.match(r"ns3\.[^-]+-(.+)-(default|optimized)$", binary.name)
    if match:
        return match.group(1)
    return TEST_NAME


def parse_bm_list(value: str) -> list[str]:
    bms = [item.strip().lower() for item in value.split(",") if item.strip()]
    if not bms:
        raise argparse.ArgumentTypeError("--bm must list at least one BM")
    invalid = [bm for bm in bms if bm not in VALID_BMS]
    if invalid:
        raise argparse.ArgumentTypeError(
            f"invalid BM(s): {invalid}; valid options: {list(VALID_BMS)}"
        )
    seen: set[str] = set()
    deduped: list[str] = []
    for bm in bms:
        if bm in seen:
            continue
        seen.add(bm)
        deduped.append(bm)
    return deduped


def parse_bm_default_traffic_class(value: str) -> dict[str, int]:
    mapping: dict[str, int] = {}
    if not value:
        return mapping
    for item in value.split(","):
        item = item.strip()
        if not item:
            continue
        if "=" not in item:
            raise argparse.ArgumentTypeError(
                "--bm-default-traffic-class entries must use bm=class"
            )
        bm, traffic_class = item.split("=", 1)
        bm = bm.strip().lower()
        if bm not in VALID_BMS:
            raise argparse.ArgumentTypeError(
                f"invalid BM in --bm-default-traffic-class: {bm}"
            )
        try:
            parsed_class = int(traffic_class)
        except ValueError as exc:
            raise argparse.ArgumentTypeError(
                f"invalid traffic class for {bm}: {traffic_class}"
            ) from exc
        if parsed_class < 0:
            raise argparse.ArgumentTypeError("traffic class must be non-negative")
        mapping[bm] = parsed_class
    return mapping


def parse_args() -> argparse.Namespace:
    parser = argparse.ArgumentParser(
        description="Generate relative-UDP traces and run star-sim-backbone-trace with bounded parallelism."
    )
    parser.add_argument("--input", type=Path, default=DEFAULT_INPUT, help="Input wide CSV")
    parser.add_argument(
        "--results-root",
        type=Path,
        default=DEFAULT_RESULTS_ROOT,
        help="Root for generated trace directories",
    )
    parser.add_argument(
        "--sim-output-root",
        type=Path,
        default=DEFAULT_SIM_OUTPUT_ROOT,
        help="Root for per-run simulation outputs",
    )
    parser.add_argument("--binary", type=Path, default=DEFAULT_BINARY, help="Path to the built star-sim binary")
    parser.add_argument("--topology-yaml", type=Path, default=None, help="Topology YAML passed to the trace scenario")
    parser.add_argument("--start-gbps", type=int, default=30, help="Inclusive start Gbps")
    parser.add_argument("--end-gbps", type=int, default=90, help="Inclusive end Gbps")
    parser.add_argument("--step-gbps", type=int, default=10, help="Gbps step")
    parser.add_argument("--num-segments", type=int, default=32, help="Number of sampled segments")
    parser.add_argument("--segment-us", type=int, default=1000, help="Segment length in microseconds")
    parser.add_argument("--input-bin-us", type=int, default=10, help="Input bin size in microseconds")
    parser.add_argument("--scale-window-us", type=int, default=1000, help="Scaling window in microseconds")
    parser.add_argument("--min-total-bytes", type=int, default=1, help="Minimum total bytes per segment")
    parser.add_argument("--seed", type=int, default=11, help="Random seed")
    parser.add_argument("--jobs", type=int, default=2, help="Maximum number of concurrent simulations")
    parser.add_argument("--port-count", type=int, default=32, help="Number of ports / hosts")
    parser.add_argument("--link-delay-us", type=int, default=1, help="One-way link delay in microseconds")
    parser.add_argument("--mtu", type=int, default=1000, help="Link MTU in bytes")
    parser.add_argument("--pkt-size", type=int, default=972, help="UDP payload size in bytes")
    parser.add_argument("--host-queue-mb", type=int, default=64, help="Per-host queue size in MiB")
    parser.add_argument("--drain-guard-us", type=int, default=10000, help="Extra drain time after last event")
    parser.add_argument("--enable-8qos", action="store_true", help="Map UDP destination ports across 8 traffic classes")
    parser.add_argument("--default-traffic-class", type=int, default=7, help="Default traffic class when --enable-8qos is not set")
    parser.add_argument(
        "--bm-default-traffic-class",
        type=parse_bm_default_traffic_class,
        default={},
        help="Comma-separated per-BM override list, for example dt-evict=7,bbm=3",
    )
    parser.add_argument(
        "--bm",
        type=parse_bm_list,
        default=parse_bm_list(",".join(VALID_BMS)),
        help=(
            "Comma-separated list of buffer management modes. Valid values: "
            f"{', '.join(VALID_BMS)}. Default runs all listed modes."
        ),
    )
    parser.add_argument("--enable-tracing", action="store_true", help="Enable star-sim tracing")
    parser.add_argument(
        "--postprocess",
        action="store_true",
        help="Split traces, render plots, and build the summary after simulation completes",
    )
    parser.add_argument("--skip-generate", action="store_true", help="Skip trace generation and only run simulations")
    parser.add_argument("--dry-run", action="store_true", help="Print commands without executing them")
    parser.add_argument("--progress", action="store_true", help="Pass progress through to trace generation")
    return parser.parse_args()


def validate_args(args: argparse.Namespace) -> None:
    if args.start_gbps <= 0:
        raise ValueError("start-gbps must be positive")
    if args.end_gbps < args.start_gbps:
        raise ValueError("end-gbps must be greater than or equal to start-gbps")
    if args.step_gbps <= 0:
        raise ValueError("step-gbps must be positive")
    if args.jobs <= 0:
        raise ValueError("jobs must be positive")
    if args.default_traffic_class < 0:
        raise ValueError("default-traffic-class must be non-negative")
    if not args.input.exists() and not args.skip_generate:
        raise ValueError(f"input CSV does not exist: {args.input}")
    if not args.binary.exists() and not args.dry_run:
        raise ValueError(f"binary does not exist: {args.binary}")
    if args.topology_yaml is not None and not args.topology_yaml.exists():
        raise ValueError(f"topology YAML does not exist: {args.topology_yaml}")


def iter_targets(args: argparse.Namespace):
    target = args.start_gbps
    while target <= args.end_gbps:
        yield target
        target += args.step_gbps


def build_trace_generate_command(args: argparse.Namespace) -> list[str]:
    cmd = [
        sys.executable,
        str(TRACE_BATCH_SCRIPT),
        "--input",
        str(args.input),
        "--results-root",
        str(args.results_root),
        "--start-gbps",
        str(args.start_gbps),
        "--end-gbps",
        str(args.end_gbps),
        "--step-gbps",
        str(args.step_gbps),
        "--num-segments",
        str(args.num_segments),
        "--segment-us",
        str(args.segment_us),
        "--input-bin-us",
        str(args.input_bin_us),
        "--scale-window-us",
        str(args.scale_window_us),
        "--min-total-bytes",
        str(args.min_total_bytes),
        "--seed",
        str(args.seed),
    ]
    if args.progress:
        cmd.append("--progress")
    return cmd


def build_run_dir(args: argparse.Namespace, target_gbps: int, bm: str) -> Path:
    return args.sim_output_root / bm / f"{target_gbps}g-{args.segment_us // 1000}ms"


def build_run_grid(args: argparse.Namespace) -> list[tuple[str, int]]:
    return [(bm, target) for bm in args.bm for target in iter_targets(args)]


def build_sim_command(args: argparse.Namespace, target_gbps: int, bm: str) -> list[str]:
    default_traffic_class = args.bm_default_traffic_class.get(bm, args.default_traffic_class)
    test_name = infer_test_name(args.binary)
    cmd = [
        str(args.binary),
        f"--CsvDir={args.results_root / f'random-segment-traces-{target_gbps}g-{args.segment_us // 1000}ms'}",
        f"--SimName={test_name}",
        f"--OutputDir={build_run_dir(args, target_gbps, bm)}",
        f"--PortRateGbps={target_gbps}",
        f"--PortCount={args.port_count}",
        f"--LinkDelayUs={args.link_delay_us}",
        f"--Mtu={args.mtu}",
        f"--PktSize={args.pkt_size}",
        f"--HostQueueMb={args.host_queue_mb}",
        f"--DrainGuardUs={args.drain_guard_us}",
        f"--Enable8Qos={1 if args.enable_8qos else 0}",
        f"--DefaultTrafficClass={default_traffic_class}",
        f"--bm={bm}",
        f"--EnableTracing={1 if args.enable_tracing else 0}",
    ]
    if args.topology_yaml is not None:
        cmd.append(f"--TopologyYaml={args.topology_yaml}")
    return cmd


def build_summary_command(args: argparse.Namespace, test_name: str) -> list[str]:
    return [
        sys.executable,
        str(SUMMARY_PLOT_SCRIPT),
        "--results-root",
        str(args.sim_output_root),
        "--output-dir",
        str(args.sim_output_root / "summary"),
        "--segment-ms",
        str(args.segment_us // 1000),
        "--test-name",
        test_name,
    ]


def run_command(cmd: list[str], log_path: Path | None = None) -> None:
    if log_path is None:
        subprocess.run(cmd, check=True)
        return

    log_path.parent.mkdir(parents=True, exist_ok=True)
    with log_path.open("w", encoding="utf-8") as handle:
        subprocess.run(cmd, check=True, stdout=handle, stderr=subprocess.STDOUT)


def append_log(log_path: Path, message: str) -> None:
    log_path.parent.mkdir(parents=True, exist_ok=True)
    with log_path.open("a", encoding="utf-8") as handle:
        handle.write(message)
        if not message.endswith("\n"):
            handle.write("\n")


def plot_if_exists(input_file: Path, output_file: Path, x_axis: str, y_axes: list[str], title: str) -> None:
    if not input_file.is_file():
        return
    output_file.parent.mkdir(parents=True, exist_ok=True)
    subprocess.run(
        [
            sys.executable,
            str(PLOT_SCRIPT),
            "-f",
            str(input_file),
            "-x",
            x_axis,
            "-y",
            *y_axes,
            "-o",
            str(output_file),
            "--title",
            title,
        ],
        check=True,
    )


def split_stats_if_exists(stats_dir: Path, stats_name: str, keys: list[str], test_name: str) -> None:
    input_file = stats_dir / f"{stats_name}-{test_name}.csv"
    if not input_file.is_file():
        return
    subprocess.run(
        [
            sys.executable,
            str(SPLIT_SCRIPT),
            "-t",
            test_name,
            "-s",
            stats_name,
            "-k",
            *keys,
            "-d",
            str(stats_dir),
        ],
        check=True,
    )


def postprocess_run(run_dir: Path, test_name: str) -> None:
    plots_dir = run_dir / "plots"
    stats_dir = run_dir / "stats"
    port_dir = run_dir / "port"
    sram_dir = run_dir / "sram"
    dram_dir = run_dir / "dram"
    wbuffer_dir = run_dir / "wbuffer"

    split_stats_if_exists(stats_dir, "voq-stats", ["port", "priority"], test_name)
    split_stats_if_exists(stats_dir, "packet-read-latency", ["port"], test_name)
    split_stats_if_exists(run_dir, "egress-buffer-usage", ["port"], test_name)

    for file in stats_dir.glob(f"voq-stats-{test_name}-port-*-priority-*.csv"):
        suffix = file.stem.removeprefix(f"voq-stats-{test_name}-")
        plot_if_exists(
            file,
            plots_dir / f"voq-buffered-pkts-{suffix}.png",
            "time",
            ["sram_buffered_pkts", "dram_buffered_pkts", "total_buffered_pkts"],
            f"voq-buffered-pkts-{suffix}",
        )
        plot_if_exists(
            file,
            plots_dir / f"voq-buffered-bytes-{suffix}.png",
            "time",
            ["sram_buffered_bytes", "dram_buffered_bytes", "total_buffered_bytes"],
            f"voq-buffered-bytes-{suffix}",
        )
        plot_if_exists(
            file,
            plots_dir / f"voq-drop-bytes-{suffix}.png",
            "time",
            ["total_dropped_bytes"],
            f"voq-drop-bytes-{suffix}",
        )
        plot_if_exists(
            file,
            plots_dir / f"voq-drop-pkts-{suffix}.png",
            "time",
            ["total_dropped_pkts"],
            f"voq-drop-pkts-{suffix}",
        )

    plot_if_exists(
        run_dir / f"tm-stats-{test_name}.csv",
        plots_dir / "tm-buffer-bytes.png",
        "time",
        ["sram_buffered_bytes", "dram_buffered_bytes", "total_buffered_bytes"],
        "tm-buffer-bytes",
    )
    plot_if_exists(
        run_dir / f"tm-stats-{test_name}.csv",
        plots_dir / "tm-buffer-pkts.png",
        "time",
        ["sram_buffered_pkts", "dram_buffered_pkts", "total_buffered_pkts"],
        "tm-buffer-pkts",
    )
    plot_if_exists(
        run_dir / f"tm-stats-{test_name}.csv",
        plots_dir / "tm-drop-bytes.png",
        "time",
        ["total_dropped_bytes"],
        "tm-drop-bytes",
    )
    plot_if_exists(
        run_dir / f"tm-stats-{test_name}.csv",
        plots_dir / "tm-drop-pkts.png",
        "time",
        ["total_dropped_pkts"],
        "tm-drop-pkts",
    )

    plot_if_exists(
        sram_dir / f"sram-buffer-usage-{test_name}.csv",
        plots_dir / "sram-usage.png",
        "time",
        ["allocated_sram_bytes"],
        "sram-usage",
    )
    plot_if_exists(
        sram_dir / f"sram-throughput-{test_name}.csv",
        plots_dir / "sram-throughput.png",
        "end",
        ["read_rate", "write_rate", "total_rate"],
        "sram-throughput",
    )
    plot_if_exists(
        dram_dir / f"dram-buffer-usage-{test_name}.csv",
        plots_dir / "dram-usage.png",
        "time",
        ["allocated_dram_bytes"],
        "dram-usage",
    )
    plot_if_exists(
        dram_dir / f"dram-throughput-{test_name}.csv",
        plots_dir / "dram-throughput.png",
        "end",
        ["read_rate", "write_rate", "total_rate"],
        "dram-throughput",
    )
    plot_if_exists(
        wbuffer_dir / f"wcache-usage-{test_name}.csv",
        plots_dir / "wcache-usage.png",
        "time",
        ["allocated_wbuffer_bytes"],
        "wcache-usage",
    )
    plot_if_exists(
        wbuffer_dir / f"wcache-throughput-{test_name}.csv",
        plots_dir / "wcache-throughput.png",
        "end",
        ["read_rate", "write_rate", "total_rate"],
        "wcache-throughput",
    )

    for file in port_dir.glob(f"port-throughput-{test_name}-port-*.csv"):
        port = file.stem.rsplit("-port-", 1)[-1]
        plot_if_exists(
            file,
            plots_dir / f"port-{port}-throughput.png",
            "end",
            ["send_rate"],
            f"port-{port}-throughput",
        )

    for file in stats_dir.glob(f"packet-read-latency-{test_name}-port-*.csv"):
        port = file.stem.rsplit("-port-", 1)[-1]
        plot_if_exists(
            file,
            plots_dir / f"packet-read-latency-port-{port}.png",
            "time",
            ["delay", "queuing_delay", "memory_delay", "actual_delay"],
            f"packet-read-latency-port-{port}",
        )

    plot_if_exists(
        stats_dir / f"dram-scheduler-stats-{test_name}.csv",
        plots_dir / "dram-scheduler-stats.png",
        "time",
        [
            "recv_write_bytes",
            "recv_write_pkts",
            "issue_write_bytes",
            "issue_write_pkts",
            "cancel_write_bytes",
            "cancel_write_pkts",
            "recv_read_bytes",
            "recv_read_pkts",
            "issue_read_bytes",
            "issue_read_pkts",
            "forward_read_bytes",
            "forward_read_pkts",
        ],
        "dram-scheduler-stats",
    )

    for file in run_dir.glob(f"egress-buffer-usage-{test_name}-port-*.csv"):
        port = file.stem.rsplit("-port-", 1)[-1]
        plot_if_exists(
            file,
            plots_dir / f"egress-buffer-usage-port-{port}.png",
            "time",
            ["egress_buffer_usage"],
            f"egress-buffer-usage-port-{port}",
        )


def run_one_target(cmd: list[str], log_path: Path) -> None:
    run_command(cmd, log_path)


def postprocess_one_run(run_dir: Path, test_name: str) -> None:
    append_log(run_dir / "run.log", "[postprocess] splitting and plotting traces")
    postprocess_run(run_dir, test_name)


def postprocess_all_runs(args: argparse.Namespace, grid: list[tuple[str, int]], test_name: str) -> None:
    if not args.enable_tracing or not args.postprocess:
        return

    summary_cmd = build_summary_command(args, test_name)
    print("[summary]", flush=True)
    print(" ".join(summary_cmd), flush=True)
    run_command(summary_cmd, args.sim_output_root / "summary" / "summary.log")

    failures: list[tuple[str, int]] = []
    with ThreadPoolExecutor(max_workers=args.jobs) as executor:
        in_flight: dict = {}
        grid_iter = iter(grid)

        while True:
            while len(in_flight) < args.jobs:
                try:
                    bm, target_gbps = next(grid_iter)
                except StopIteration:
                    break
                run_dir = build_run_dir(args, target_gbps, bm)
                print(f"[postprocess] bm={bm} {target_gbps}Gbps", flush=True)
                future = executor.submit(postprocess_one_run, run_dir, test_name)
                in_flight[future] = (bm, target_gbps)

            if not in_flight:
                break

            done, _ = wait(in_flight.keys(), return_when=FIRST_COMPLETED)
            for future in done:
                bm, target_gbps = in_flight.pop(future)
                try:
                    future.result()
                    print(f"[postprocess-done] bm={bm} {target_gbps}Gbps", flush=True)
                except Exception:
                    failures.append((bm, target_gbps))
                    print(f"[postprocess-failed] bm={bm} {target_gbps}Gbps", file=sys.stderr, flush=True)

    if failures:
        formatted = ", ".join(f"{bm}@{gbps}Gbps" for bm, gbps in sorted(failures))
        raise RuntimeError(f"postprocess failed for: {formatted}")


def run_simulations(args: argparse.Namespace, grid: list[tuple[str, int]], test_name: str) -> None:
    args.sim_output_root.mkdir(parents=True, exist_ok=True)

    if args.dry_run:
        for bm, target_gbps in grid:
            cmd = build_sim_command(args, target_gbps, bm)
            print(f"[run] bm={bm} {target_gbps}Gbps", flush=True)
            print(" ".join(cmd), flush=True)
        if args.enable_tracing and args.postprocess:
            print("[summary]", flush=True)
            print(" ".join(build_summary_command(args, test_name)), flush=True)
            for bm, target_gbps in grid:
                print(f"[postprocess] bm={bm} {target_gbps}Gbps", flush=True)
        return

    failures: list[tuple[str, int]] = []
    with ThreadPoolExecutor(max_workers=args.jobs) as executor:
        in_flight: dict = {}
        grid_iter = iter(grid)

        while True:
            while len(in_flight) < args.jobs:
                try:
                    bm, target_gbps = next(grid_iter)
                except StopIteration:
                    break
                run_dir = build_run_dir(args, target_gbps, bm)
                cmd = build_sim_command(args, target_gbps, bm)
                print(f"[run] bm={bm} {target_gbps}Gbps", flush=True)
                print(" ".join(cmd), flush=True)
                future = executor.submit(
                    run_one_target,
                    cmd,
                    run_dir / "run.log",
                )
                in_flight[future] = (bm, target_gbps)

            if not in_flight:
                break

            done, _ = wait(in_flight.keys(), return_when=FIRST_COMPLETED)
            for future in done:
                bm, target_gbps = in_flight.pop(future)
                try:
                    future.result()
                    print(f"[done] bm={bm} {target_gbps}Gbps", flush=True)
                except Exception:
                    failures.append((bm, target_gbps))
                    print(f"[failed] bm={bm} {target_gbps}Gbps", file=sys.stderr, flush=True)

    if failures:
        formatted = ", ".join(f"{bm}@{gbps}Gbps" for bm, gbps in sorted(failures))
        raise RuntimeError(f"simulations failed for: {formatted}")


def main() -> int:
    args = parse_args()
    validate_args(args)
    test_name = infer_test_name(args.binary)
    grid = build_run_grid(args)

    if not args.skip_generate:
        generate_cmd = build_trace_generate_command(args)
        print("[generate]", flush=True)
        print(" ".join(generate_cmd), flush=True)
        if not args.dry_run:
            run_command(generate_cmd)

    run_simulations(args, grid, test_name)
    if not args.dry_run:
        postprocess_all_runs(args, grid, test_name)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
