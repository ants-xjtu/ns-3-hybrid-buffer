#!/usr/bin/env python3

import argparse
import re
import shlex
import subprocess
import sys
from concurrent.futures import FIRST_COMPLETED, ThreadPoolExecutor, wait
from pathlib import Path
from typing import NamedTuple


REPO_ROOT = Path(__file__).resolve().parents[3]
TEST_NAME = "star-sim-backbone-trace"
DEFAULT_RESULT_BASE = REPO_ROOT / "results" / "star-sim-backbone" / "pcap-trace"
DEFAULT_TRACE_ROOT = REPO_ROOT / "examples" / "hybrid-buffer" / "star-sim-backbone-tests" / "traces"
DEFAULT_INPUT = REPO_ROOT / "202604111400.single-node-backbone-10us.csv"
DEFAULT_RESULTS_ROOT = DEFAULT_TRACE_ROOT
DEFAULT_SIM_OUTPUT_ROOT = DEFAULT_RESULT_BASE / TEST_NAME
TRACE_BATCH_SCRIPT = REPO_ROOT / "examples/hybrid-buffer/tools/batch_sample_single_node_backbone_segments.py"
SUMMARY_PLOT_SCRIPT = REPO_ROOT / "examples/hybrid-buffer/tools/plot_pcap_trace_drop_summary.py"
SCENARIO_SUMMARY_PLOT_SCRIPT = REPO_ROOT / "examples/hybrid-buffer/tools/plot_pcap_trace_scenario_summary.py"
FLOW_SIZE_CDF_PLOT_SCRIPT = REPO_ROOT / "examples/hybrid-buffer/tools/plot_pcap_trace_flow_size_cdf.py"
TRAFFIC_HEATMAP_PLOT_SCRIPT = REPO_ROOT / "examples/hybrid-buffer/tools/plot_pcap_trace_traffic_heatmaps.py"
DEFAULT_BINARY = REPO_ROOT / "build" / "examples" / "hybrid-buffer" / "ns3.37-star-sim-backbone-trace-optimized"
PLOT_SCRIPT = REPO_ROOT / "scripts" / "plot-stats.py"
SPLIT_SCRIPT = REPO_ROOT / "scripts" / "split-stats.py"

# Must stay in sync with ConfigBufferManagement() in
# examples/hybrid-buffer/star-sim-backbone-tests/star-sim-backbone-trace.cc
VALID_BMS = ("dt-sram", "dt-evict", "bbm", "occamy", "pushout", "themis", "dt-spill", "dt-bandwidth-aware", "dt-proactive", "bbm-reactive", "bbm-pushout", "bbm-bandwidth-agnostic")
LEGACY_BM_ALIASES = {"bbm-no-bandwidth": "bbm-bandwidth-agnostic"}
COMPARISON_BMS = ("dt-sram", "dt-evict", "bbm", "occamy", "pushout", "themis")
ABLATION_BMS = ("dt-evict", "dt-spill", "dt-bandwidth-aware", "dt-proactive", "bbm", "bbm-reactive", "bbm-pushout", "bbm-bandwidth-agnostic")


class LoadTarget(NamedTuple):
    load_percent: float
    target_gbps: float


def format_number(value: float) -> str:
    return f"{value:g}"


def trace_duration_us(args: argparse.Namespace) -> int:
    return args.segment_us * args.segments_per_trace


def format_duration_us(duration_us: int) -> str:
    if duration_us % 1000 == 0:
        return f"{duration_us // 1000}ms"
    return f"{duration_us}us"


def format_input_bin_us(input_bin_us: int) -> str:
    return f"{input_bin_us}us"


def trace_dir_name(
    link_gbps: float,
    load_percent: float,
    input_bin_us: int,
    total_us: int,
) -> str:
    return (
        f"{format_number(link_gbps)}G-{format_number(load_percent)}%-"
        f"{format_input_bin_us(input_bin_us)}-{format_duration_us(total_us)}"
    )


def trace_dir_name_for_args(args: argparse.Namespace, target: LoadTarget) -> str:
    return trace_dir_name(
        args.link_gbps,
        target.load_percent,
        args.input_bin_us,
        trace_duration_us(args),
    )


def scenario_dir_name(args: argparse.Namespace) -> str:
    name = (
        f"{format_number(args.link_gbps)}G-"
        f"{format_duration_us(args.input_bin_us)}-{format_duration_us(trace_duration_us(args))}"
    )
    if args.aggregate:
        name += "-aggregate"
    if getattr(args, "ablation", False):
        name += "-ablation"
    return name


def build_scenario_output_dir(args: argparse.Namespace) -> Path:
    return args.sim_output_root / scenario_dir_name(args)


def summary_dir_name(args: argparse.Namespace) -> str:
    return "summary"


def flow_size_cdf_dir_name(args: argparse.Namespace) -> str:
    return "flow-size-cdf"


def build_flow_size_cdf_output_dir(args: argparse.Namespace) -> Path:
    return build_scenario_output_dir(args) / flow_size_cdf_dir_name(args)


def build_traffic_heatmap_output_dir(args: argparse.Namespace) -> Path:
    return build_scenario_output_dir(args) / "traffic-matrix-heat-map"


def uses_legacy_gbps_range(args: argparse.Namespace) -> bool:
    return getattr(args, "start_gbps", None) is not None or getattr(args, "end_gbps", None) is not None or getattr(args, "step_gbps", None) is not None


def infer_test_name(binary: Path) -> str:
    match = re.match(r"ns3\.[^-]+-(.+)-(default|optimized)$", binary.name)
    if match:
        return match.group(1)
    return TEST_NAME


def parse_bm_list(value: str) -> list[str]:
    bms = [
        LEGACY_BM_ALIASES.get(item.strip().lower(), item.strip().lower())
        for item in value.split(",")
        if item.strip()
    ]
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
        description="Generate pcap-trace traces and run star-sim-backbone-trace with bounded parallelism."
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
    parser.add_argument("--link-gbps", type=float, default=100.0, help="Fixed link rate in Gbps")
    parser.add_argument("--start-load-percent", type=float, default=20.0, help="Inclusive start offered load percentage")
    parser.add_argument("--end-load-percent", type=float, default=90.0, help="Inclusive end offered load percentage")
    parser.add_argument("--step-load-percent", type=float, default=10.0, help="Offered load percentage step")
    parser.add_argument("--start-gbps", type=float, default=None, help=argparse.SUPPRESS)
    parser.add_argument("--end-gbps", type=float, default=None, help=argparse.SUPPRESS)
    parser.add_argument("--step-gbps", type=float, default=None, help=argparse.SUPPRESS)
    parser.add_argument("--num-segments", type=int, default=32, help="Number of trace files / ports")
    parser.add_argument("--segments-per-trace", type=int, default=1, help="Number of sampled segments concatenated into each trace file")
    parser.add_argument("--segment-us", type=int, default=1000, help="Segment length in microseconds")
    parser.add_argument("--input-bin-us", type=int, default=10, help="Input bin size in microseconds")
    parser.add_argument("--scale-window-us", type=int, default=1000, help="Scaling window in microseconds")
    parser.add_argument("--min-total-bytes", type=int, default=1, help="Minimum total bytes per segment")
    parser.add_argument("--seed", type=int, default=11, help="Random seed")
    parser.add_argument(
        "--parallel",
        type=int,
        default=35,
        help="Maximum number of concurrent simulations across all selected BMs and loads",
    )
    parser.add_argument("--port-count", type=int, default=32, help="Number of ports / hosts")
    parser.add_argument("--link-delay-us", type=int, default=1, help="One-way link delay in microseconds")
    parser.add_argument("--mtu", type=int, default=1000, help="Link MTU in bytes")
    parser.add_argument("--pkt-size", type=int, default=972, help="UDP payload size in bytes")
    parser.add_argument(
        "--aggregate",
        action="store_true",
        help="Aggregate all trace bins into one finite flow per source/destination",
    )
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
        default=None,
        help=(
            "Comma-separated list of buffer management modes. Overrides the mode-specific "
            "default list."
        ),
    )
    parser.add_argument(
        "--ablation",
        action="store_true",
        help="Run the BBM ablation BM list and write to a scenario directory suffixed with -ablation",
    )
    parser.add_argument("--enable-tracing", action="store_true", help="Enable star-sim tracing")
    parser.add_argument(
        "--auto-summary",
        action="store_true",
        help="Automatically render summary plots after simulations complete",
    )
    parser.add_argument(
        "--postprocess",
        action="store_true",
        help="Split traces, render plots, and build the summary after simulation completes",
    )
    parser.add_argument("--skip-generate", action="store_true", help="Skip trace generation and only run simulations")
    parser.add_argument("--dry-run", action="store_true", help="Print commands without executing them")
    parser.add_argument("--progress", action="store_true", help="Pass progress through to trace generation")
    args = parser.parse_args()
    if args.bm is None:
        args.bm = list(ABLATION_BMS if args.ablation else COMPARISON_BMS)
    return args


def validate_args(args: argparse.Namespace) -> None:
    if args.link_gbps <= 0:
        raise ValueError("link-gbps must be positive")
    if uses_legacy_gbps_range(args):
        if args.start_gbps is None or args.end_gbps is None or args.step_gbps is None:
            raise ValueError("legacy --start-gbps/--end-gbps/--step-gbps must be supplied together")
        if args.start_gbps <= 0:
            raise ValueError("start-gbps must be positive")
        if args.end_gbps < args.start_gbps:
            raise ValueError("end-gbps must be greater than or equal to start-gbps")
        if args.step_gbps <= 0:
            raise ValueError("step-gbps must be positive")
    else:
        if args.start_load_percent <= 0:
            raise ValueError("start-load-percent must be positive")
        if args.end_load_percent < args.start_load_percent:
            raise ValueError("end-load-percent must be greater than or equal to start-load-percent")
        if args.step_load_percent <= 0:
            raise ValueError("step-load-percent must be positive")
    if args.parallel <= 0:
        raise ValueError("parallel must be positive")
    if args.segments_per_trace <= 0:
        raise ValueError("segments-per-trace must be positive")
    if args.default_traffic_class < 0:
        raise ValueError("default-traffic-class must be non-negative")
    if not args.input.exists() and not args.skip_generate:
        raise ValueError(f"input CSV does not exist: {args.input}")
    if not args.binary.exists() and not args.dry_run:
        raise ValueError(f"binary does not exist: {args.binary}")
    if args.topology_yaml is not None and not args.topology_yaml.exists():
        raise ValueError(f"topology YAML does not exist: {args.topology_yaml}")


def iter_targets(args: argparse.Namespace):
    if uses_legacy_gbps_range(args):
        target = args.start_gbps
        assert target is not None and args.end_gbps is not None and args.step_gbps is not None
        while target <= args.end_gbps + 1e-9:
            yield LoadTarget(load_percent=target / args.link_gbps * 100.0, target_gbps=target)
            target += args.step_gbps
        return

    load_percent = args.start_load_percent
    while load_percent <= args.end_load_percent + 1e-9:
        yield LoadTarget(
            load_percent=load_percent,
            target_gbps=args.link_gbps * load_percent / 100.0,
        )
        load_percent += args.step_load_percent


def build_trace_generate_command(args: argparse.Namespace) -> list[str]:
    cmd = [
        sys.executable,
        str(TRACE_BATCH_SCRIPT),
        "--input",
        str(args.input),
        "--results-root",
        str(args.results_root),
        "--link-gbps",
        format_number(args.link_gbps),
    ]
    if uses_legacy_gbps_range(args):
        cmd.extend([
            "--start-gbps",
            format_number(args.start_gbps),
            "--end-gbps",
            format_number(args.end_gbps),
            "--step-gbps",
            format_number(args.step_gbps),
        ])
    else:
        cmd.extend([
            "--start-load-percent",
            format_number(args.start_load_percent),
            "--end-load-percent",
            format_number(args.end_load_percent),
            "--step-load-percent",
            format_number(args.step_load_percent),
        ])
    cmd.extend([
        "--num-segments",
        str(args.num_segments),
        "--segments-per-trace",
        str(args.segments_per_trace),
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
        "--port-count",
        str(args.port_count),
    ])
    if args.progress:
        cmd.append("--progress")
    return cmd


def load_dir_name(target: LoadTarget) -> str:
    return f"{format_number(target.load_percent)}%"


def build_run_dir(args: argparse.Namespace, target: LoadTarget, bm: str) -> Path:
    return build_scenario_output_dir(args) / bm / load_dir_name(target)


def build_run_grid(args: argparse.Namespace) -> list[tuple[str, LoadTarget]]:
    return [(bm, target) for bm in args.bm for target in iter_targets(args)]


def build_sim_command(args: argparse.Namespace, target: LoadTarget, bm: str) -> list[str]:
    default_traffic_class = args.bm_default_traffic_class.get(bm, args.default_traffic_class)
    test_name = infer_test_name(args.binary)
    cmd = [
        str(args.binary),
        f"--CsvDir={args.results_root / trace_dir_name_for_args(args, target)}",
        f"--SimName={test_name}",
        f"--OutputDir={build_run_dir(args, target, bm)}",
        f"--PortRateGbps={format_number(args.link_gbps)}",
        f"--PortCount={args.port_count}",
        f"--LinkDelayUs={args.link_delay_us}",
        f"--Mtu={args.mtu}",
        f"--PktSize={args.pkt_size}",
        f"--HostQueueMb={args.host_queue_mb}",
        f"--DrainGuardUs={args.drain_guard_us}",
        f"--Enable8Qos={1 if args.enable_8qos else 0}",
        f"--DefaultTrafficClass={default_traffic_class}",
        f"--Aggregate={1 if args.aggregate else 0}",
        f"--bm={bm}",
        f"--EnableTracing={1 if args.enable_tracing else 0}",
    ]
    if args.topology_yaml is not None:
        cmd.append(f"--TopologyYaml={args.topology_yaml}")
    return cmd


def build_summary_output_dir(args: argparse.Namespace) -> Path:
    return build_scenario_output_dir(args) / summary_dir_name(args)


def build_summary_command(
    args: argparse.Namespace,
    test_name: str,
    bms: list[str] | None = None,
) -> list[str]:
    selected_bms = args.bm if bms is None else bms
    return [
        sys.executable,
        str(SUMMARY_PLOT_SCRIPT),
        "--results-root",
        str(build_scenario_output_dir(args)),
        "--output-dir",
        str(build_summary_output_dir(args)),
        "--segment-us",
        str(trace_duration_us(args)),
        "--input-bin-us",
        str(args.input_bin_us),
        "--link-gbps",
        format_number(args.link_gbps),
        "--bm",
        ",".join(selected_bms),
        "--test-name",
        test_name,
    ]


def build_flow_size_cdf_command(args: argparse.Namespace) -> list[str]:
    return [
        sys.executable,
        str(FLOW_SIZE_CDF_PLOT_SCRIPT),
        "--results-root",
        str(build_scenario_output_dir(args)),
        "--output-dir",
        str(build_flow_size_cdf_output_dir(args)),
        "--link-gbps",
        format_number(args.link_gbps),
        "--input-bin-us",
        str(args.input_bin_us),
        "--segment-us",
        str(trace_duration_us(args)),
    ]


def build_traffic_heatmap_command(args: argparse.Namespace) -> list[str]:
    return [
        sys.executable,
        str(TRAFFIC_HEATMAP_PLOT_SCRIPT),
        "--results-root",
        str(build_scenario_output_dir(args)),
        "--output-dir",
        str(build_traffic_heatmap_output_dir(args)),
        "--port-count",
        str(args.port_count),
        "--link-gbps",
        format_number(args.link_gbps),
        "--input-bin-us",
        str(args.input_bin_us),
        "--segment-us",
        str(trace_duration_us(args)),
    ]


def build_scenario_summary_command(
    args: argparse.Namespace,
    test_name: str,
    bms: list[str] | None = None,
) -> list[str]:
    selected_bms = args.bm if bms is None else bms
    return [
        sys.executable,
        str(SCENARIO_SUMMARY_PLOT_SCRIPT),
        "--results-root",
        str(build_scenario_output_dir(args)),
        "--output-dir",
        str(build_summary_output_dir(args)),
        "--segment-us",
        str(trace_duration_us(args)),
        "--input-bin-us",
        str(args.input_bin_us),
        "--link-gbps",
        format_number(args.link_gbps),
        "--bm",
        ",".join(selected_bms),
        "--test-name",
        test_name,
    ]


def run_command(cmd: list[str], log_path: Path | None = None) -> None:
    if log_path is None:
        subprocess.run(cmd, check=True, cwd=REPO_ROOT)
        return

    log_path.parent.mkdir(parents=True, exist_ok=True)
    with log_path.open("w", encoding="utf-8") as handle:
        handle.write("[command]\n")
        handle.write(" ".join(shlex.quote(part) for part in cmd))
        handle.write("\n\n")
        handle.write(f"[cwd]\n{REPO_ROOT}\n\n")
        handle.write("[output]\n")
        handle.flush()
        try:
            subprocess.run(
                cmd,
                check=True,
                cwd=REPO_ROOT,
                stdout=handle,
                stderr=subprocess.STDOUT,
            )
        except subprocess.CalledProcessError as exc:
            handle.write("\n[failed]\n")
            handle.write(f"returncode={exc.returncode}\n")
            handle.flush()
            raise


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


def run_summary_plots(
    args: argparse.Namespace,
    test_name: str,
    include_scenario_summary: bool = True,
) -> None:
    summary_cmd = build_summary_command(args, test_name)
    print("[summary]", flush=True)
    print(" ".join(summary_cmd), flush=True)
    summary_output_dir = build_summary_output_dir(args)
    run_command(summary_cmd, summary_output_dir / "summary.log")

    if include_scenario_summary:
        scenario_summary_cmd = build_scenario_summary_command(args, test_name)
        print("[summary-scenario]", flush=True)
        print(" ".join(scenario_summary_cmd), flush=True)
        run_command(
            scenario_summary_cmd,
            summary_output_dir / "scenario-summary.log",
        )

def postprocess_all_runs(args: argparse.Namespace, grid: list[tuple[str, LoadTarget]], test_name: str) -> None:
    if not args.enable_tracing or not args.postprocess:
        return

    if not args.auto_summary:
        run_summary_plots(args, test_name)

    failures: list[tuple[str, LoadTarget]] = []
    with ThreadPoolExecutor(max_workers=args.parallel) as executor:
        in_flight: dict = {}
        grid_iter = iter(grid)

        while True:
            while len(in_flight) < args.parallel:
                try:
                    bm, target = next(grid_iter)
                except StopIteration:
                    break
                run_dir = build_run_dir(args, target, bm)
                print(f"[postprocess] bm={bm} load={format_number(target.load_percent)}% target={format_number(target.target_gbps)}Gbps", flush=True)
                future = executor.submit(postprocess_one_run, run_dir, test_name)
                in_flight[future] = (bm, target)

            if not in_flight:
                break

            done, _ = wait(in_flight.keys(), return_when=FIRST_COMPLETED)
            for future in done:
                bm, target = in_flight.pop(future)
                try:
                    future.result()
                    print(f"[postprocess-done] bm={bm} load={format_number(target.load_percent)}% target={format_number(target.target_gbps)}Gbps", flush=True)
                except Exception:
                    failures.append((bm, target))
                    print(f"[postprocess-failed] bm={bm} load={format_number(target.load_percent)}% target={format_number(target.target_gbps)}Gbps", file=sys.stderr, flush=True)

    if failures:
        formatted = ", ".join(f"{bm}@{format_number(target.load_percent)}%/{format_number(target.target_gbps)}Gbps" for bm, target in sorted(failures, key=lambda item: (item[0], item[1].target_gbps)))
        raise RuntimeError(f"postprocess failed for: {formatted}")


def run_simulations(args: argparse.Namespace, grid: list[tuple[str, LoadTarget]], test_name: str) -> None:
    build_scenario_output_dir(args).mkdir(parents=True, exist_ok=True)

    if args.dry_run:
        for bm, target in grid:
            cmd = build_sim_command(args, target, bm)
            print(f"[run] bm={bm} link={format_number(args.link_gbps)}Gbps load={format_number(target.load_percent)}% target={format_number(target.target_gbps)}Gbps", flush=True)
            print(" ".join(cmd), flush=True)
        if args.auto_summary or (args.enable_tracing and args.postprocess):
            print("[summary]", flush=True)
            print(" ".join(build_summary_command(args, test_name)), flush=True)
            if not args.auto_summary:
                print("[summary-scenario]", flush=True)
                print(
                    " ".join(build_scenario_summary_command(args, test_name)),
                    flush=True,
                )
            print("[flow-size-cdf]", flush=True)
            print(" ".join(build_flow_size_cdf_command(args)), flush=True)
            print("[traffic-matrix-heat-map]", flush=True)
            print(" ".join(build_traffic_heatmap_command(args)), flush=True)
        if args.enable_tracing and args.postprocess:
            for bm, target in grid:
                print(f"[postprocess] bm={bm} load={format_number(target.load_percent)}% target={format_number(target.target_gbps)}Gbps", flush=True)
        return

    failures: list[tuple[str, LoadTarget]] = []
    with ThreadPoolExecutor(max_workers=args.parallel) as executor:
        in_flight: dict = {}
        grid_iter = iter(grid)

        while True:
            while len(in_flight) < args.parallel:
                try:
                    bm, target = next(grid_iter)
                except StopIteration:
                    break
                run_dir = build_run_dir(args, target, bm)
                cmd = build_sim_command(args, target, bm)
                print(f"[run] bm={bm} link={format_number(args.link_gbps)}Gbps load={format_number(target.load_percent)}% target={format_number(target.target_gbps)}Gbps", flush=True)
                print(" ".join(cmd), flush=True)
                future = executor.submit(
                    run_one_target,
                    cmd,
                    run_dir / "run.log",
                )
                in_flight[future] = (bm, target)

            if not in_flight:
                break

            done, _ = wait(in_flight.keys(), return_when=FIRST_COMPLETED)
            for future in done:
                bm, target = in_flight.pop(future)
                try:
                    future.result()
                    print(f"[done] bm={bm} load={format_number(target.load_percent)}% target={format_number(target.target_gbps)}Gbps", flush=True)
                except Exception:
                    failures.append((bm, target))
                    run_dir = build_run_dir(args, target, bm)
                    print(
                        f"[failed] bm={bm} load={format_number(target.load_percent)}% "
                        f"target={format_number(target.target_gbps)}Gbps log={run_dir / 'run.log'}",
                        file=sys.stderr,
                        flush=True,
                    )

    if failures:
        formatted = ", ".join(f"{bm}@{format_number(target.load_percent)}%/{format_number(target.target_gbps)}Gbps" for bm, target in sorted(failures, key=lambda item: (item[0], item[1].target_gbps)))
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
        if args.auto_summary:
            run_summary_plots(args, test_name, include_scenario_summary=False)
        postprocess_all_runs(args, grid, test_name)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
