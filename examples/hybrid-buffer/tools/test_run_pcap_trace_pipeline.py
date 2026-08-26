#!/usr/bin/env python3

import contextlib
import importlib.util
import io
import tempfile
import threading
import unittest
from unittest import mock
from pathlib import Path


REPO_ROOT = Path(__file__).resolve().parents[3]
SCRIPT = REPO_ROOT / "examples/hybrid-buffer/tools/run_pcap_trace_pipeline.py"


def load_script_module():
    spec = importlib.util.spec_from_file_location("run_pcap_trace_pipeline", SCRIPT)
    module = importlib.util.module_from_spec(spec)
    assert spec.loader is not None
    spec.loader.exec_module(module)
    return module


def make_args(module, tmp: Path, **overrides):
    values = {
        "input": tmp / "input.csv",
        "packet_input": None,
        "traffic_mode": "destination-only",
        "destination_key": "ip",
        "ecmp_width": 8,
        "hash_time_slice_us": 0,
        "results_root": tmp / "results",
        "sim_output_root": tmp / "sim-results",
        "run_group": None,
        "binary": tmp / "binary",
        "topology_yaml": None,
        "link_gbps": 100.0,
        "start_load_percent": 20.0,
        "end_load_percent": 90.0,
        "step_load_percent": 10.0,
        "start_gbps": None,
        "end_gbps": None,
        "step_gbps": None,
        "num_segments": 32,
        "segments_per_trace": 1,
        "segment_us": 1000,
        "input_bin_us": 10,
        "scale_window_us": 1000,
        "min_total_bytes": 1,
        "seed": 11,
        "parallel": 2,
        "summary_parallel": 2,
        "port_count": 32,
        "link_delay_us": 1,
        "mtu": 1500,
        "pkt_size": 1000,
        "flow_start_mode": "random",
        "flow_start_mean_us": 0.0,
        "host_queue_mb": 64,
        "drain_guard_us": 10,
        "enable_8qos": False,
        "default_traffic_class": 7,
        "bm_default_traffic_class": {},
        "bm": ["dt"],
        "enable_tracing": False,
        "aggregate": False,
        "auto_summary": False,
        "ablation_groups": False,
        "ablation_stacked_area": False,
        "auto_flow_size_cdf": False,
        "auto_heatmap": False,
        "postprocess": False,
        "skip_generate": False,
        "dry_run": False,
        "progress": False,
    }
    values.update(overrides)
    return module.argparse.Namespace(**values)


class RunPcapTracePipelineTest(unittest.TestCase):
    def test_themis_sweep_maps_cases_groups_and_explicit_thresholds(self):
        module = load_script_module()

        self.assertEqual(len(module.THEMIS_SWEEP_CASES), 12)
        self.assertEqual(len(module.THEMIS_SWEEP_BMS), 13)
        self.assertEqual(module.THEMIS_SWEEP_BMS[-1], "themis")
        self.assertEqual(
            module.THEMIS_SWEEP_GROUPS,
            {
                "fixed-out-o8": (
                    "pw-o8-i1",
                    "pw-o8-i0p5",
                    "pw-o8-i0p25",
                    "pw-o8-i0p125",
                ),
                "fixed-out-o4": (
                    "pw-o4-i1",
                    "pw-o4-i0p5",
                    "pw-o4-i0p25",
                    "pw-o4-i0p125",
                ),
                "fixed-out-o2": (
                    "pw-o2-i1",
                    "pw-o2-i0p5",
                    "pw-o2-i0p25",
                    "pw-o2-i0p125",
                ),
            },
        )

        with tempfile.TemporaryDirectory() as tmpdir:
            tmp = Path(tmpdir)
            args = make_args(
                module,
                tmp,
                run_group="themis-sweep",
                bm=list(module.THEMIS_SWEEP_BMS),
            )
            target = module.LoadTarget(load_percent=80.0, target_gbps=80.0)
            command = module.build_sim_command(args, target, "pw-o4-i0p5")

            self.assertIn("--bm=themis-portwise", command)
            self.assertIn("--ThemisPortwiseSwapOutAlpha=4", command)
            self.assertIn("--ThemisPortwiseSwapInAlpha=0.5", command)
            self.assertIn(
                "--OutputDir="
                + str(
                    tmp
                    / "sim-results/100G-10us-1ms/ip/themis-sweep/pw-o4-i0p5/80%"
                ),
                command,
            )

            summary_groups = module.summary_bm_groups(args)
            self.assertEqual(
                summary_groups,
                [
                    (group, [*cases, "themis"])
                    for group, cases in module.THEMIS_SWEEP_GROUPS.items()
                ],
            )
            self.assertEqual(
                module.run_metadata_for_bm("pw-o4-i0p5"),
                {
                    "case_id": "pw-o4-i0p5",
                    "base_bm": "themis-portwise",
                    "swap_out_alpha": "4",
                    "swap_in_alpha": "0.5",
                    "groups": "fixed-out-o4",
                },
            )

    def test_destination_key_cli_has_exact_four_choices(self):
        module = load_script_module()
        self.assertEqual(
            module.DESTINATION_KEY_CHOICES,
            ("ip", "prefix", "pure-ecmp", "prefix-ecmp"),
        )

    def test_themis_sweep_has_one_global_drop_rate_stage(self):
        module = load_script_module()
        with tempfile.TemporaryDirectory() as tmpdir:
            args = make_args(
                module,
                Path(tmpdir),
                run_group="themis-sweep",
                bm=list(module.THEMIS_SWEEP_BMS),
                auto_summary=True,
            )
            jobs = module.build_summary_plot_jobs(args)
            names = [name for name, _, _ in jobs]
            self.assertEqual(names[0], "drop-rate")
            self.assertEqual(
                names[1:],
                [
                    f"{group}-{stage}"
                    for group in module.THEMIS_SWEEP_GROUPS
                    for stage in ("congested-voq", "across-load")
                ],
            )
            drop_rate_cmd = jobs[0][1]
            self.assertIn("--drop-rate", drop_rate_cmd)
            self.assertNotIn("--themis-group", drop_rate_cmd)
            self.assertEqual(
                drop_rate_cmd[drop_rate_cmd.index("--bm") + 1],
                ",".join(module.THEMIS_SWEEP_BMS),
            )

    def test_build_trace_generate_command_contains_expected_flags(self):
        module = load_script_module()
        with tempfile.TemporaryDirectory() as tmpdir:
            tmp = Path(tmpdir)
            input_csv = tmp / "input.csv"
            input_csv.write_text("time_us\n", encoding="ascii")
            args = make_args(module, tmp, input=input_csv, progress=True)
            cmd = module.build_trace_generate_command(args)
            self.assertEqual(cmd[0], module.sys.executable)
            self.assertEqual(cmd[1], str(module.TRACE_BATCH_SCRIPT))
            self.assertIn("--progress", cmd)
            self.assertIn("--segments-per-trace", cmd)

    def test_source_destination_mode_forwards_inputs_and_isolates_paths(self):
        module = load_script_module()
        with tempfile.TemporaryDirectory() as tmpdir:
            tmp = Path(tmpdir)
            packet_input = tmp / "packets.csv"
            args = make_args(
                module,
                tmp,
                packet_input=packet_input,
                traffic_mode="source-destination",
                destination_key="prefix-ecmp",
                ecmp_width=16,
                hash_time_slice_us=100,
            )

            generate_cmd = module.build_trace_generate_command(args)
            self.assertIn("--packet-input", generate_cmd)
            self.assertIn(str(packet_input), generate_cmd)
            self.assertIn("--traffic-mode", generate_cmd)
            self.assertIn("source-destination", generate_cmd)
            self.assertIn("--destination-key", generate_cmd)
            self.assertEqual(
                generate_cmd[generate_cmd.index("--destination-key") + 1],
                "prefix-ecmp",
            )
            self.assertEqual(
                generate_cmd[generate_cmd.index("--ecmp-width") + 1],
                "16",
            )
            self.assertEqual(
                generate_cmd[generate_cmd.index("--hash-time-slice-us") + 1],
                "100",
            )

            target = module.LoadTarget(load_percent=60.0, target_gbps=60.0)
            sim_cmd = module.build_sim_command(args, target, "dt")
            self.assertIn(
                "--CsvDir="
                + str(tmp / "results/100G-10us-1ms/prefix-ecmp-16way-timeslice-100us/60%"),
                sim_cmd,
            )
            self.assertEqual(
                module.build_scenario_output_dir(args),
                tmp / "sim-results/100G-10us-1ms-timeslice-100us/prefix-ecmp-16way",
            )
    def test_trace_root_groups_all_loads_by_destination_key(self):
        module = load_script_module()
        with tempfile.TemporaryDirectory() as tmpdir:
            tmp = Path(tmpdir)
            prefix_args = make_args(
                module,
                tmp,
                destination_key="prefix-ecmp",
                ecmp_width=16,
            )
            pure_args = make_args(module, tmp, destination_key="pure-ecmp")

            self.assertEqual(
                module.trace_root_for_args(prefix_args),
                tmp / "results/100G-10us-1ms/prefix-ecmp-16way",
            )
            self.assertEqual(
                module.trace_root_for_args(pure_args),
                tmp / "results/100G-10us-1ms/pure-ecmp",
            )

    def test_build_sim_command_points_to_matching_trace_and_output_dirs(self):
        module = load_script_module()
        with tempfile.TemporaryDirectory() as tmpdir:
            tmp = Path(tmpdir)
            args = make_args(module, tmp, bm=["bbm", "occamy"], enable_tracing=True, segments_per_trace=10)
            cmd = module.build_sim_command(args, module.LoadTarget(load_percent=70.0, target_gbps=70.0), "bbm")
            self.assertEqual(cmd[0], str(args.binary))
            self.assertIn("--CsvDir=" + str(tmp / "results/100G-10us-10ms/ip/70%"), cmd)
            self.assertIn("--OutputDir=" + str(tmp / "sim-results/100G-10us-10ms/ip/bbm/70%"), cmd)
            self.assertIn("--PortRateGbps=100", cmd)
            self.assertIn("--bm=bbm", cmd)
            self.assertIn("--Enable8Qos=0", cmd)
            self.assertIn("--DefaultTrafficClass=7", cmd)
            self.assertIn("--EnableTracing=1", cmd)
            self.assertIn("--Aggregate=0", cmd)
            self.assertIn("--FlowStartMode=random", cmd)
            self.assertIn("--FlowStartMeanUs=0", cmd)

    def test_parse_args_defaults_use_scenario_local_trace_and_run_roots(self):
        module = load_script_module()
        with mock.patch.object(module.sys, "argv", ["run_pcap_trace_pipeline.py"]):
            args = module.parse_args()

        expected_trace_root = (
            module.REPO_ROOT / "examples" / "hybrid-buffer" / "star-sim-backbone-tests" / "traces"
        )
        expected_output_root = (
            module.REPO_ROOT
            / "results"
            / "star-sim-backbone"
            / "pcap-trace"
            / module.TEST_NAME
        )
        self.assertEqual(args.results_root, expected_trace_root)
        self.assertEqual(args.sim_output_root, expected_output_root)
        self.assertEqual(args.bm, list(module.COMPARISON_BMS))
        self.assertEqual(args.flow_start_mode, "random")
        self.assertEqual(args.flow_start_mean_us, 0.0)
        self.assertEqual(args.summary_parallel, 2)
        self.assertFalse(hasattr(args, "ablation"))
        self.assertFalse(args.auto_summary)
        self.assertFalse(args.ablation_groups)
        self.assertFalse(args.ablation_stacked_area)
        self.assertFalse(args.auto_flow_size_cdf)
        self.assertFalse(args.auto_heatmap)

    def test_parse_args_accepts_independent_plot_switches(self):
        module = load_script_module()
        argv = [
            "run_pcap_trace_pipeline.py",
            "--auto-summary",
            "--ablation-groups",
            "--ablation-stacked-area",
            "--auto-flow-size-cdf",
            "--auto-heatmap",
            "--summary-parallel",
            "3",
        ]
        with mock.patch.object(module.sys, "argv", argv):
            args = module.parse_args()

        self.assertTrue(args.auto_summary)
        self.assertTrue(args.ablation_groups)
        self.assertTrue(args.ablation_stacked_area)
        self.assertTrue(args.auto_flow_size_cdf)
        self.assertTrue(args.auto_heatmap)
        self.assertEqual(args.summary_parallel, 3)

    def test_flow_start_options_are_parsed_and_forwarded(self):
        module = load_script_module()
        argv = [
            "run_pcap_trace_pipeline.py",
            "--flow-start-mode",
            "zero",
            "--flow-start-mean-us",
            "50",
        ]
        with mock.patch.object(module.sys, "argv", argv):
            parsed = module.parse_args()
        self.assertEqual(parsed.flow_start_mode, "zero")
        self.assertEqual(parsed.flow_start_mean_us, 50.0)

        with tempfile.TemporaryDirectory() as tmpdir:
            args = make_args(
                module,
                Path(tmpdir),
                flow_start_mode="zero",
                flow_start_mean_us=50.0,
            )
            cmd = module.build_sim_command(
                args, module.LoadTarget(load_percent=20.0, target_gbps=20.0), "dt"
            )
        self.assertIn("--FlowStartMode=zero", cmd)
        self.assertIn("--FlowStartMeanUs=50", cmd)

    def test_load_aware_flow_start_uses_idle_time_as_total_budget(self):
        module = load_script_module()
        with tempfile.TemporaryDirectory() as tmpdir:
            args = make_args(
                module,
                Path(tmpdir),
                flow_start_mode="load-aware",
                segment_us=400,
                segments_per_trace=1,
            )
            target = module.LoadTarget(load_percent=80.0, target_gbps=80.0)

            self.assertEqual(module.load_aware_total_idle_us(args, target), 80.0)
            cmd = module.build_sim_command(args, target, "dt")

        self.assertIn("--FlowStartMode=load-aware", cmd)
        self.assertIn("--FlowStartMeanUs=80", cmd)

    def test_load_aware_flow_start_uses_total_trace_duration(self):
        module = load_script_module()
        args = make_args(
            module,
            Path("/tmp"),
            flow_start_mode="load-aware",
            segment_us=400,
            segments_per_trace=2,
        )
        target = module.LoadTarget(load_percent=80.0, target_gbps=80.0)

        self.assertEqual(module.load_aware_total_idle_us(args, target), 160.0)

    def test_load_aware_incast_passes_zero_mean_for_internal_safe_window(self):
        module = load_script_module()
        with tempfile.TemporaryDirectory() as tmpdir:
            args = make_args(
                module,
                Path(tmpdir),
                flow_start_mode="load-aware-incast",
                segment_us=400,
                segments_per_trace=1,
            )
            target = module.LoadTarget(load_percent=80.0, target_gbps=80.0)

            cmd = module.build_sim_command(args, target, "dt")

        self.assertIn("--FlowStartMode=load-aware-incast", cmd)
        self.assertIn("--FlowStartMeanUs=0", cmd)
        self.assertNotIn("--FlowStartTargetLoad=", cmd)

    def test_load_aware_flow_start_rejects_explicit_mean(self):
        module = load_script_module()
        for mode in module.LOAD_AWARE_FLOW_START_MODES:
            with self.subTest(mode=mode):
                explicit_mean_args = make_args(
                    module,
                    Path("/tmp"),
                    flow_start_mode=mode,
                    flow_start_mean_us=50.0,
                )
                with self.assertRaisesRegex(ValueError, "must be auto in load-aware modes"):
                    module.validate_args(explicit_mean_args)

    def test_load_aware_rejects_full_load_but_incast_accepts_it(self):
        module = load_script_module()
        load_aware_args = make_args(
            module,
            Path("/tmp"),
            flow_start_mode="load-aware",
            end_load_percent=100.0,
        )
        with self.assertRaisesRegex(ValueError, "load percentages below 100"):
            module.validate_args(load_aware_args)

        incast_args = make_args(
            module,
            Path("/tmp"),
            flow_start_mode="load-aware-incast",
            start_load_percent=100.0,
            end_load_percent=100.0,
            dry_run=True,
            skip_generate=True,
        )
        module.validate_args(incast_args)

        overfull_incast_args = make_args(
            module,
            Path("/tmp"),
            flow_start_mode="load-aware-incast",
            start_load_percent=110.0,
            end_load_percent=110.0,
            dry_run=True,
            skip_generate=True,
        )
        with self.assertRaisesRegex(ValueError, "load percentages at most 100"):
            module.validate_args(overfull_incast_args)

    def test_flow_start_mean_parser_rejects_non_positive_and_non_finite_values(self):
        module = load_script_module()
        for value in ("0", "-1", "nan", "inf", "bad"):
            with self.subTest(value=value):
                with self.assertRaises(module.argparse.ArgumentTypeError):
                    module.parse_flow_start_mean_us(value)

    def test_build_sim_command_uses_topology_and_bm_default_class(self):
        module = load_script_module()
        with tempfile.TemporaryDirectory() as tmpdir:
            tmp = Path(tmpdir)
            topology = tmp / "topology.yaml"
            topology.write_text("", encoding="ascii")
            args = make_args(
                module,
                tmp,
                topology_yaml=topology,
                enable_8qos=True,
                default_traffic_class=7,
                bm_default_traffic_class={"bbm": 3},
            )
            cmd = module.build_sim_command(args, module.LoadTarget(load_percent=30.0, target_gbps=30.0), "bbm")
            self.assertIn(f"--TopologyYaml={topology}", cmd)
            self.assertIn("--Enable8Qos=1", cmd)
            self.assertIn("--DefaultTrafficClass=3", cmd)

    def test_aggregate_uses_separate_scenario_directory_and_simulator_flag(self):
        module = load_script_module()
        with tempfile.TemporaryDirectory() as tmpdir:
            tmp = Path(tmpdir)
            args = make_args(module, tmp, aggregate=True, segment_us=100, input_bin_us=100)
            self.assertEqual(
                module.build_scenario_output_dir(args),
                Path(tmpdir) / "sim-results" / "100G-100us-100us-aggregate" / "ip",
            )
            cmd = module.build_sim_command(
                args, module.LoadTarget(load_percent=20.0, target_gbps=20.0), "dt"
            )
            self.assertIn("--Aggregate=1", cmd)

    def test_build_scenario_output_dir_is_time_qualified(self):
        module = load_script_module()
        with tempfile.TemporaryDirectory() as tmpdir:
            args = make_args(module, Path(tmpdir), segment_us=100, input_bin_us=100)
            self.assertEqual(
                module.build_scenario_output_dir(args),
                Path(tmpdir) / "sim-results" / "100G-100us-100us" / "ip",
            )

    def test_build_summary_commands_target_separate_data_and_plot_roots(self):
        module = load_script_module()
        with tempfile.TemporaryDirectory() as tmpdir:
            tmp = Path(tmpdir)
            args = make_args(
                module,
                tmp,
                bm=["bbm", "occamy"],
                summary_parallel=4,
                auto_summary=True,
                ablation_groups=True,
                ablation_stacked_area=True,
                auto_flow_size_cdf=True,
                auto_heatmap=True,
            )
            data_cmd = module.build_summary_data_command(
                args, "star-sim-backbone-trace"
            )
            self.assertEqual(data_cmd[0], module.sys.executable)
            self.assertEqual(data_cmd[1], str(module.SUMMARY_DATA_SCRIPT))
            results_root_index = data_cmd.index("--results-root")
            self.assertEqual(
                data_cmd[results_root_index + 1],
                str(tmp / "sim-results" / "100G-10us-1ms" / "ip"),
            )
            self.assertEqual(
                data_cmd[data_cmd.index("--output-dir") + 1],
                str(tmp / "sim-results/100G-10us-1ms/ip/per-load-summary-data"),
            )
            self.assertEqual(data_cmd[data_cmd.index("--parallel") + 1], "4")
            self.assertEqual(data_cmd[data_cmd.index("--bm") + 1], "bbm,occamy")

            plot_stages = module.requested_summary_plot_stages(args)
            self.assertEqual(
                plot_stages,
                [
                    ("flow-size-cdf", "--flow-size-cdf"),
                    ("heatmap", "--heatmap"),
                    ("drop-rate", "--drop-rate"),
                    ("congested-voq", "--congested-voq"),
                    ("across-load", "--across-load"),
                    ("ablation-groups", "--ablation-groups"),
                    ("ablation-stacked-area", "--ablation-stacked-area"),
                ],
            )
            plot_cmd = module.build_summary_plot_command(args, "--flow-size-cdf")
            self.assertEqual(plot_cmd[1], str(module.SUMMARY_OUTPUT_PLOT_SCRIPT))
            self.assertEqual(
                plot_cmd[plot_cmd.index("--data-dir") + 1],
                str(tmp / "sim-results/100G-10us-1ms/ip/per-load-summary-data"),
            )
            self.assertEqual(
                plot_cmd[plot_cmd.index("--per-load-output-dir") + 1],
                str(tmp / "sim-results/100G-10us-1ms/ip/per-load-summary-plot"),
            )
            self.assertEqual(
                plot_cmd[plot_cmd.index("--across-load-output-dir") + 1],
                str(tmp / "sim-results/100G-10us-1ms/ip/across-load-summary-plot"),
            )
            self.assertEqual(plot_cmd[plot_cmd.index("--parallel") + 1], "4")
            plot_flags = {flag for _, flag in plot_stages}
            for _, stage_flag in plot_stages:
                stage_cmd = module.build_summary_plot_command(args, stage_flag)
                self.assertIn(stage_flag, stage_cmd)
                self.assertEqual(
                    [flag for flag in plot_flags if flag in stage_cmd],
                    [stage_flag],
                )
                self.assertNotIn("--buffer-usage", stage_cmd)

            grouped_args = make_args(
                module,
                tmp,
                run_group="ablation",
                bm=["bbm", "bbm-reactive"],
            )
            grouped_cmd = module.build_summary_data_command(
                grouped_args, "star-sim-backbone-trace"
            )
            self.assertIn(
                str(
                    tmp
                    / "sim-results/100G-10us-1ms/ip/ablation/per-load-summary-data"
                ),
                grouped_cmd,
            )

    def test_build_summary_data_command_preserves_sub_millisecond_duration(self):
        module = load_script_module()
        with tempfile.TemporaryDirectory() as tmpdir:
            args = make_args(module, Path(tmpdir), segment_us=100)
            command = module.build_summary_data_command(
                args, "star-sim-backbone-trace"
            )
            duration_index = command.index("--segment-us")
            self.assertEqual(command[duration_index + 1], "100")
            self.assertIn("--input-bin-us", command)
            self.assertIn("--port-count", command)

    def test_parse_bm_list_validates_and_dedupes(self):
        module = load_script_module()
        self.assertEqual(module.parse_bm_list("dt-sram,dt,bbm"), ["dt-sram", "dt", "bbm"])
        self.assertEqual(
            module.parse_bm_list("bbm-no-bandwidth"),
            ["bbm-bandwidth-agnostic"],
        )
        self.assertEqual(module.parse_bm_list("dt-evict"), ["dt"])
        self.assertEqual(module.parse_bm_default_traffic_class("dt-evict=7"), {"dt": 7})
        self.assertEqual(
            module.parse_bm_list("themis,themis-portwise"),
            ["themis", "themis-portwise"],
        )
        self.assertEqual(
            module.COMPARISON_BMS,
            ("dt", "bbm", "occamy", "pushout", "themis", "themis-portwise"),
        )
        self.assertEqual(module.parse_bm_list("BBM, bbm , Occamy, PUSHOUT"), ["bbm", "occamy", "pushout"])
        with self.assertRaises(module.argparse.ArgumentTypeError):
            module.parse_bm_list("dt,bogus")
        with self.assertRaises(module.argparse.ArgumentTypeError):
            module.parse_bm_list("")

    def test_postprocess_all_runs_only_processes_individual_runs(self):
        module = load_script_module()
        with tempfile.TemporaryDirectory() as tmpdir:
            tmp = Path(tmpdir)
            args = make_args(
                module,
                tmp,
                bm=["bbm", "occamy"],
                enable_tracing=True,
                postprocess=True,
                parallel=2,
            )
            grid = [("bbm", module.LoadTarget(30.0, 30.0)), ("occamy", module.LoadTarget(40.0, 40.0))]
            barrier = threading.Barrier(len(grid))
            lock = threading.Lock()
            events: list[tuple[str, str]] = []

            def fake_append_log(log_path: Path, message: str) -> None:
                with lock:
                    events.append(("log", str(log_path)))

            def fake_postprocess_run(run_dir: Path, test_name: str) -> None:
                with lock:
                    events.append(("start", str(run_dir)))
                barrier.wait(timeout=2)
                with lock:
                    events.append(("end", str(run_dir)))


            module.append_log = fake_append_log
            module.postprocess_run = fake_postprocess_run

            module.postprocess_all_runs(args, grid, "star-sim-backbone-trace")

            start_indices = [i for i, event in enumerate(events) if event[0] == "start"]
            self.assertEqual(len(start_indices), len(grid))
            self.assertEqual(len(events), len(grid) * 3)

    def test_run_summary_pipeline_processes_data_before_plotting(self):
        module = load_script_module()
        with tempfile.TemporaryDirectory() as tmpdir:
            tmp = Path(tmpdir)
            args = make_args(
                module,
                tmp,
                bm=["bbm", "occamy"],
                summary_parallel=4,
                auto_summary=True,
                auto_flow_size_cdf=True,
                auto_heatmap=True,
            )
            calls: list[tuple[str, list[str], Path]] = []
            plot_barrier = threading.Barrier(5)

            def fake_run_command(cmd: list[str], log_path: Path | None = None) -> None:
                assert log_path is not None
                calls.append(("data", cmd, log_path))

            def fake_run_command_forwarding_stages(
                cmd: list[str], log_path: Path
            ) -> None:
                calls.append(("plot", cmd, log_path))
                plot_barrier.wait(timeout=2)

            module.run_command = fake_run_command
            module.run_command_forwarding_stages = (
                fake_run_command_forwarding_stages
            )
            stdout = io.StringIO()
            with contextlib.redirect_stdout(stdout):
                module.run_summary_pipeline(args, "star-sim-backbone-trace")

            self.assertEqual(calls[0][0], "data")
            self.assertEqual(
                calls[0][1],
                module.build_summary_data_command(
                    args, "star-sim-backbone-trace"
                ),
            )
            self.assertEqual(calls[0][2].name, "data-processing.log")
            plot_calls = calls[1:]
            self.assertEqual(len(plot_calls), 5)
            self.assertEqual(
                sorted(log_path.name for _, _, log_path in plot_calls),
                [
                    "plot-across-load.log",
                    "plot-congested-voq.log",
                    "plot-drop-rate.log",
                    "plot-flow-size-cdf.log",
                    "plot-heatmap.log",
                ],
            )

            stage_lines = stdout.getvalue().splitlines()
            for stage in ("summary-data-processing", "summary-plotting"):
                done_line = next(
                    line
                    for line in stage_lines
                    if line.startswith(f"[stage:{stage}] ") and "status=done" in line
                )
                self.assertRegex(done_line, r" elapsed_s=\d+\.\d{3}(?: |$)")

    def test_run_summary_pipeline_respects_individual_plot_switches(self):
        cases = (
            (
                "auto_summary",
                {"--drop-rate", "--congested-voq", "--across-load"},
            ),
            ("auto_flow_size_cdf", {"--flow-size-cdf"}),
            ("auto_heatmap", {"--heatmap"}),
        )

        for switch, expected_flags in cases:
            with self.subTest(switch=switch), tempfile.TemporaryDirectory() as tmpdir:
                module = load_script_module()
                args = make_args(
                    module,
                    Path(tmpdir),
                    **{switch: True},
                )
                plot_commands: list[list[str]] = []

                def fake_run_command(
                    cmd: list[str], log_path: Path | None = None
                ) -> None:
                    return None

                module.run_command = fake_run_command
                module.run_command_forwarding_stages = (
                    lambda cmd, log_path: plot_commands.append(cmd)
                )
                module.run_summary_pipeline(args, "star-sim-backbone-trace")

                self.assertEqual(len(plot_commands), len(expected_flags))
                actual_flags = {
                    flag
                    for command in plot_commands
                    for flag in expected_flags
                    if flag in command
                }
                self.assertEqual(actual_flags, expected_flags)

    def test_run_simulations_dry_run_postprocess_does_not_plan_summary_plots(self):
        module = load_script_module()
        with tempfile.TemporaryDirectory() as tmpdir:
            tmp = Path(tmpdir)
            args = make_args(
                module,
                tmp,
                run_group="comparison",
                bm=["bbm"],
                end_load_percent=40.0,
                enable_tracing=True,
                postprocess=True,
                dry_run=True,
            )
            grid = [("bbm", module.LoadTarget(30.0, 30.0)), ("bbm", module.LoadTarget(40.0, 40.0))]
            stdout = io.StringIO()

            with contextlib.redirect_stdout(stdout):
                module.run_simulations(args, grid, "star-sim-backbone-trace")

            lines = stdout.getvalue().splitlines()
            postprocess_indices = [i for i, line in enumerate(lines) if line.startswith("[postprocess]")]
            stage_lines = [line for line in lines if line.startswith("[stage:")]
            self.assertTrue(stage_lines)
            self.assertTrue(all("group=comparison" in line for line in stage_lines))
            self.assertEqual(len(postprocess_indices), len(grid))
            summary_stages = ("summary-data-processing", "summary-plotting")
            self.assertFalse(
                any(
                    line.startswith(tuple(f"[stage:{stage}]" for stage in summary_stages))
                    for line in lines
                )
            )

    def test_run_simulations_dry_run_plans_data_before_plotting(self):
        module = load_script_module()
        with tempfile.TemporaryDirectory() as tmpdir:
            tmp = Path(tmpdir)
            args = make_args(
                module,
                tmp,
                run_group="ablation",
                bm=["bbm"],
                end_load_percent=40.0,
                enable_tracing=True,
                auto_summary=True,
                dry_run=True,
            )
            grid = [("bbm", module.LoadTarget(30.0, 30.0)), ("bbm", module.LoadTarget(40.0, 40.0))]
            stdout = io.StringIO()

            with contextlib.redirect_stdout(stdout):
                module.run_simulations(args, grid, "star-sim-backbone-trace")

            lines = stdout.getvalue().splitlines()
            def has_stage(stage: str, status: str) -> bool:
                return any(line.startswith(f"[stage:{stage}] ") and f"status={status}" in line for line in lines)

            stage_lines = [line for line in lines if line.startswith("[stage:")]
            self.assertTrue(stage_lines)
            self.assertTrue(all("group=ablation" in line for line in stage_lines))
            for stage in ("summary-data-processing", "summary-plotting"):
                self.assertTrue(has_stage(stage, "planned"))
            for stage in ("summary-plot-congested-voq", "summary-plot-across-load"):
                self.assertTrue(has_stage(stage, "planned"))
            self.assertTrue(any("plot-congested-voq.log" in line for line in lines))
            self.assertTrue(any("plot-across-load.log" in line for line in lines))
            data_index = next(
                i
                for i, line in enumerate(lines)
                if line.startswith("[stage:summary-data-processing]")
            )
            plot_index = next(
                i
                for i, line in enumerate(lines)
                if line.startswith("[stage:summary-plotting]")
            )
            self.assertLess(data_index, plot_index)
            self.assertFalse(any(line.startswith("[postprocess]") for line in lines))
            self.assertTrue(has_stage("simulation", "start"))
            self.assertTrue(has_stage("simulation", "done"))

            simulation_done = next(
                line
                for line in lines
                if line.startswith("[stage:simulation]") and "status=done" in line
            )
            self.assertRegex(simulation_done, r" elapsed_s=\d+\.\d{3}(?: |$)")

    def test_run_simulations_dry_run_plans_cdf_and_heatmap_independently(self):
        module = load_script_module()
        with tempfile.TemporaryDirectory() as tmpdir:
            args = make_args(
                module,
                Path(tmpdir),
                run_group="comparison",
                bm=["bbm"],
                end_load_percent=20.0,
                auto_flow_size_cdf=True,
                auto_heatmap=True,
                dry_run=True,
            )
            grid = [("bbm", module.LoadTarget(20.0, 20.0))]
            stdout = io.StringIO()

            with contextlib.redirect_stdout(stdout):
                module.run_simulations(args, grid, "star-sim-backbone-trace")

            lines = stdout.getvalue().splitlines()

            def has_stage(stage: str, status: str) -> bool:
                return any(
                    line.startswith(f"[stage:{stage}] ") and f"status={status}" in line
                    for line in lines
                )

            self.assertTrue(has_stage("summary-data-processing", "planned"))
            self.assertTrue(has_stage("summary-plotting", "planned"))
            self.assertTrue(has_stage("summary-plot-flow-size-cdf", "planned"))
            self.assertTrue(has_stage("summary-plot-heatmap", "planned"))
            plot_commands = [
                line for line in lines if "--per-load-output-dir" in line
            ]
            self.assertEqual(len(plot_commands), 2)
            self.assertTrue(any("--flow-size-cdf" in command for command in plot_commands))
            self.assertTrue(any("--heatmap" in command for command in plot_commands))
            self.assertTrue(any("plot-flow-size-cdf.log" in line for line in lines))
            self.assertTrue(any("plot-heatmap.log" in line for line in lines))


if __name__ == "__main__":
    unittest.main()
