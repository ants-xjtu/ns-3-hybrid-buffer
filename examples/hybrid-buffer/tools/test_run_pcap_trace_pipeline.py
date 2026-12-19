#!/usr/bin/env python3

import contextlib
import importlib.util
import io
import json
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
        "plot_parallel": 2,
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
        "baseline_bm": None,
        "ablation_bm": None,
        "themis_varients_bm": None,
        "enable_baseline": False,
        "enable_ablation": False,
        "enable_themis_varients": False,
        "enable_tracing": False,
        "aggregate": False,
        "enable_baseline_plot": False,
        "enable_ablation_plot": False,
        "enable_themis_varients_plot": False,
        "enable_traffic_analysis_plot": False,
        "plot_view": [],
        "no_summary_data": False,
        "plot_only": False,
        "force_rerun": False,
        "skip_generate": False,
        "dry_run": False,
        "progress": False,
    }
    values.update(overrides)
    return module.argparse.Namespace(**values)


class RunPcapTracePipelineTest(unittest.TestCase):
    def test_themis_variants_pass_parameterized_bm_names(self):
        module = load_script_module()

        self.assertEqual(len(module.THEMIS_SWEEP_CASES), 16)
        self.assertEqual(
            tuple(module.THEMIS_SWEEP_CASES)[:4],
            (
                "themis-sbm-o16-i1",
                "themis-sbm-o16-i0p5",
                "themis-sbm-o16-i0p25",
                "themis-sbm-o16-i0p125",
            ),
        )
        self.assertEqual(
            module.THEMIS_VARIANTS_BMS,
            ("themis", *module.THEMIS_SWEEP_CASES),
        )
        self.assertEqual(len(module.THEMIS_VARIANTS_BMS), 17)
        self.assertEqual(
            module.BASELINE_BMS,
            (
                "bbm",
                "dt",
                "occamy",
                "pushout",
                "themis",
                "themis-sbm-o4-i0p125",
            ),
        )
        self.assertEqual(len(module.ABLATION_BMS), 8)

        with tempfile.TemporaryDirectory() as tmpdir:
            tmp = Path(tmpdir)
            args = make_args(
                module,
                tmp,
                bm=list(module.THEMIS_VARIANTS_BMS),
            )
            target = module.LoadTarget(load_percent=80.0, target_gbps=80.0)
            command = module.build_sim_command(args, target, "themis-sbm-o4-i0p5")

            self.assertIn("--bm=themis-sbm-o4-i0p5", command)
            self.assertFalse(any(arg.startswith("--ThemisPortwiseSwap") for arg in command))
            self.assertIn(
                "--OutputDir="
                + str(
                    tmp
                    / "sim-results/100G-10us-1ms/ip/data/runs/themis-sbm-o4-i0p5/80%"
                ),
                command,
            )

            summary_cmd = module.build_summary_data_command(
                args, "star-sim-backbone-trace"
            )
            self.assertNotIn("--bm", summary_cmd)
            self.assertEqual(
                module.run_metadata_for_bm("themis-sbm-o4-i0p5"),
                {
                    "case_id": "themis-sbm-o4-i0p5",
                    "family": "themis-sbm",
                    "base_bm": "themis-sbm-o4-i0p5",
                    "simulator_bm": "themis-sbm-o4-i0p5",
                    "swap_out_alpha": "4",
                    "swap_in_alpha": "0.5",
                    "view_hint": "themis-varients",
                },
            )

    def test_themis_variants_grid_contains_only_selected_bms(self):
        module = load_script_module()
        args = make_args(
            module,
            Path("/tmp"),
            bm=[*module.THEMIS_VARIANTS_BMS, "themis"],
            start_load_percent=20.0,
            end_load_percent=20.0,
        )
        grid = module.build_run_grid(args)
        self.assertEqual(
            {bm for bm, _ in grid}, set([*module.THEMIS_VARIANTS_BMS, "themis"])
        )

    def test_canonical_themis_sbm_cases_are_valid(self):
        module = load_script_module()
        args = make_args(
            module,
            Path("/tmp"),
            bm=[module.THEMIS_DEFAULT_CASE],
            dry_run=True,
            skip_generate=True,
        )
        module.validate_args(args)

    def test_destination_key_cli_has_exact_four_choices(self):
        module = load_script_module()
        self.assertEqual(
            module.DESTINATION_KEY_CHOICES,
            ("ip", "prefix", "pure-ecmp", "prefix-ecmp"),
        )

    def test_themis_variants_plot_is_one_view(self):
        module = load_script_module()
        with tempfile.TemporaryDirectory() as tmpdir:
            args = make_args(
                module,
                Path(tmpdir),
                bm=list(module.THEMIS_VARIANTS_BMS),
                enable_themis_varients_plot=True,
            )
            jobs = module.build_summary_plot_jobs(args)
            names = [name for name, _, _ in jobs]
            self.assertEqual(
                names,
                [
                    "themis-varients-drop-rate-by-bm",
                    "themis-varients-congested-voq",
                    "themis-varients-across-load",
                ],
            )
            for _, command, _ in jobs:
                self.assertNotIn("--themis-group", command)
                self.assertEqual(
                    command[command.index("--bm") + 1],
                    ",".join(module.THEMIS_VARIANTS_BMS),
                )

    def test_old_bm_aliases_are_rejected(self):
        module = load_script_module()
        old_names = [
            "bbm-no-bandwidth",
            "dt-evict",
            "themis-portwise",
            *[
                "pw-" + case.removeprefix("themis-sbm-")
                for case in module.THEMIS_SWEEP_CASES
            ],
        ]
        for old_name in old_names:
            with self.subTest(old_name=old_name):
                with self.assertRaises(module.argparse.ArgumentTypeError):
                    module.parse_bm_list(old_name)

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
            self.assertIn(
                "--OutputDir="
                + str(tmp / "sim-results/100G-10us-10ms/ip/data/runs/bbm/70%"),
                cmd,
            )
            self.assertIn("--PortRateGbps=100", cmd)
            self.assertIn("--bm=bbm", cmd)
            self.assertIn("--Enable8Qos=0", cmd)
            self.assertIn("--DefaultTrafficClass=7", cmd)
            self.assertIn("--EnableTracing=1", cmd)
            self.assertIn("--Aggregate=0", cmd)
            self.assertIn("--FlowStartMode=random", cmd)
            self.assertIn("--FlowStartMeanUs=0", cmd)

    def test_parse_args_keeps_generated_traces_separate_from_bundled_inputs(self):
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
        self.assertEqual(args.results_root, expected_output_root.parent / "generated-traces")
        with mock.patch.object(module.sys, "argv", ["run_pcap_trace_pipeline.py", "--skip-generate"]):
            self.assertEqual(module.parse_args().results_root, expected_trace_root)
        self.assertEqual(args.sim_output_root, expected_output_root)
        self.assertEqual(args.bm, list(module.BASELINE_BMS))
        self.assertEqual(args.flow_start_mode, "random")
        self.assertEqual(args.flow_start_mean_us, 0.0)
        self.assertEqual(args.parallel, 24)
        self.assertEqual(args.summary_parallel, 2)
        self.assertEqual(args.plot_parallel, 2)
        self.assertFalse(hasattr(args, "ablation"))
        self.assertFalse(args.enable_baseline)
        self.assertFalse(args.enable_ablation)
        self.assertFalse(args.enable_themis_varients)
        self.assertFalse(args.enable_baseline_plot)
        self.assertFalse(args.enable_ablation_plot)
        self.assertFalse(args.enable_themis_varients_plot)
        self.assertFalse(args.enable_traffic_analysis_plot)

    def test_parse_args_accepts_enable_switches_and_plot_views(self):
        module = load_script_module()
        argv = [
            "run_pcap_trace_pipeline.py",
            "--enable-baseline",
            "--enable-ablation",
            "--enable-themis-varients",
            "--enable-baseline-plot",
            "--enable-ablation-plot",
            "--enable-themis-varients-plot",
            "--enable-traffic-analysis-plot",
            "--summary-parallel",
            "3",
            "--plot-parallel",
            "5",
            "--plot-view",
            "baseline=bbm,dt",
            "--plot-view",
            "ablation=dt,bbm-reactive",
            "--plot-view",
            "themis-varients=themis-sbm-o4-i1",
        ]
        with mock.patch.object(module.sys, "argv", argv):
            args = module.parse_args()

        self.assertTrue(args.enable_baseline)
        self.assertTrue(args.enable_ablation)
        self.assertTrue(args.enable_themis_varients)
        self.assertTrue(args.enable_baseline_plot)
        self.assertTrue(args.enable_ablation_plot)
        self.assertTrue(args.enable_themis_varients_plot)
        self.assertTrue(args.enable_traffic_analysis_plot)
        self.assertEqual(args.summary_parallel, 3)
        self.assertEqual(args.plot_parallel, 5)
        self.assertEqual(
            args.bm,
            module.ordered_bm_union(
                module.BASELINE_BMS, module.ABLATION_BMS, module.THEMIS_VARIANTS_BMS
            ),
        )
        self.assertEqual(args.bm.count("themis"), 1)
        self.assertEqual(
            args.plot_view,
            [
                ("baseline", ["bbm", "dt"]),
                ("ablation", ["dt", "bbm-reactive"]),
                ("themis-varients", ["themis-sbm-o4-i1"]),
            ],
        )

    def test_removed_legacy_options_are_rejected(self):
        module = load_script_module()
        for option in (
            "--run-group",
            "--auto-summary",
            "--postprocess",
            "--auto-flow-size-cdf",
            "--auto-heatmap",
            "--enable-flow-size-cdf-plot",
            "--enable-heatmap-plot",
            "--ablation-groups",
            "--ablation-stacked-area",
        ):
            with self.subTest(option=option):
                with (
                    mock.patch.object(module.sys, "argv", ["run_pcap_trace_pipeline.py", option]),
                    contextlib.redirect_stderr(io.StringIO()) as errors,
                    self.assertRaises(SystemExit),
                ):
                    module.parse_args()
                self.assertIn(f"unrecognized arguments: {option}", errors.getvalue())

    def test_summary_scans_all_runs_and_only_plotting_filters_bms(self):
        module = load_script_module()
        with tempfile.TemporaryDirectory() as tmpdir:
            args = make_args(
                module,
                Path(tmpdir),
                bm=["bbm"],
                enable_baseline_plot=True,
                plot_view=[
                    (
                        "baseline",
                        [
                            "bbm",
                            "dt",
                            "occamy",
                            "pushout",
                            "themis",
                            module.THEMIS_DEFAULT_CASE,
                        ],
                    )
                ],
            )
            data_cmd = module.build_summary_data_command(args, module.TEST_NAME)
            self.assertNotIn("--bm", data_cmd)
            for plot_only in (False, True):
                args.plot_only = plot_only
                jobs = module.build_summary_plot_jobs(args)
                self.assertEqual(len(jobs), 3)
                for _, command, _ in jobs:
                    self.assertEqual(
                        command[command.index("--bm") + 1], ",".join(module.BASELINE_BMS)
                    )

    def test_validate_rejects_nonpositive_plot_parallel(self):
        module = load_script_module()
        for value in (0, -1):
            with self.subTest(value=value):
                args = make_args(module, Path("/tmp"), plot_parallel=value)
                with self.assertRaisesRegex(ValueError, "plot-parallel must be positive"):
                    module.validate_args(args)

    def test_plot_only_skips_simulation_bms_and_uses_enabled_views(self):
        module = load_script_module()
        args = make_args(
            module,
            Path("/tmp"),
            bm=["bbm"],
            enable_themis_varients_plot=True,
            plot_only=True,
        )
        self.assertEqual(
            module.plot_views_for(args),
            [("themis-varients", list(module.THEMIS_VARIANTS_BMS))],
        )
        for _, command, _ in module.build_summary_plot_jobs(args):
            self.assertEqual(command[command.index("--bm") + 1], ",".join(module.THEMIS_VARIANTS_BMS))

    def test_plot_only_main_does_not_build_a_simulation_grid(self):
        module = load_script_module()
        args = make_args(
            module,
            Path("/tmp"),
            dry_run=True,
            enable_baseline_plot=True,
            plot_only=True,
            skip_generate=True,
        )
        with (
            mock.patch.object(module, "parse_args", return_value=args),
            mock.patch.object(
                module,
                "build_run_grid",
                side_effect=AssertionError("plot-only must not build a simulation grid"),
            ),
            mock.patch.object(module, "build_summary_plot_jobs", return_value=[]),
            mock.patch.object(module, "print_stage"),
        ):
            self.assertEqual(module.main(), 0)

    def test_default_bm_union_preserves_baseline_ablation_variant_order(self):
        module = load_script_module()
        with mock.patch.object(
            module.sys,
            "argv",
            [
                "run_pcap_trace_pipeline.py",
                "--enable-baseline",
                "--enable-ablation",
                "--enable-themis-varients",
            ],
        ):
            args = module.parse_args()
        self.assertEqual(
            args.bm,
            module.ordered_bm_union(
                module.BASELINE_BMS, module.ABLATION_BMS, module.THEMIS_VARIANTS_BMS
            ),
        )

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
                plot_parallel=7,
                enable_baseline_plot=True,
                enable_traffic_analysis_plot=True,
                plot_view=[("baseline", ["bbm", "occamy"])],
            )
            data_cmd = module.build_summary_data_command(
                args, "star-sim-backbone-trace"
            )
            self.assertEqual(data_cmd[0], module.sys.executable)
            self.assertEqual(data_cmd[1], str(module.SUMMARY_DATA_SCRIPT))
            results_root_index = data_cmd.index("--results-root")
            self.assertEqual(
                data_cmd[results_root_index + 1],
                str(tmp / "sim-results" / "100G-10us-1ms" / "ip" / "data" / "runs"),
            )
            self.assertEqual(
                data_cmd[data_cmd.index("--output-dir") + 1],
                str(tmp / "sim-results/100G-10us-1ms/ip/data/summary"),
            )
            self.assertEqual(data_cmd[data_cmd.index("--parallel") + 1], "4")
            self.assertNotIn("--bm", data_cmd)
            self.assertEqual(Path(data_cmd[1]).name, "process_backbone_summary_data.py")

            jobs = module.build_summary_plot_jobs(args)
            self.assertEqual(len(jobs), 5)
            stages = set()
            for _, command, view in jobs:
                self.assertEqual(Path(command[1]).name, "plot_backbone_summary_outputs.py")
                self.assertEqual(
                    command[command.index("--data-dir") + 1],
                    str(tmp / "sim-results/100G-10us-1ms/ip/data/summary/by-load"),
                )
                self.assertEqual(
                    command[command.index("--image-root") + 1],
                    str(tmp / "sim-results/100G-10us-1ms/ip/plots" / view),
                )
                self.assertEqual(command[command.index("--parallel") + 1], "7")
                self.assertEqual(command[command.index("--group") + 1], view)
                stage = command[command.index("--stage") + 1]
                stages.add(stage)
                if stage in {"flow-size-cdf", "heatmap"}:
                    self.assertEqual(view, "traffic-analysis")
                    self.assertNotIn("--bm", command)
                else:
                    self.assertEqual(view, "baseline")
                    self.assertEqual(command[command.index("--bm") + 1], "bbm,occamy")
            self.assertEqual(
                stages,
                {"flow-size-cdf", "heatmap", "drop-rate-by-bm", "congested-voq", "across-load"},
            )

            grouped_args = make_args(
                module,
                tmp,
                bm=["bbm", "bbm-reactive"],
                enable_ablation_plot=True,
                plot_view=[("ablation", ["bbm", "bbm-reactive"])],
            )
            grouped_cmd = module.build_summary_data_command(
                grouped_args, "star-sim-backbone-trace"
            )
            self.assertIn(
                str(
                    tmp
                    / "sim-results/100G-10us-1ms/ip/data/summary"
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
            module.BASELINE_BMS,
            (
                "bbm",
                "dt",
                "occamy",
                "pushout",
                "themis",
                "themis-sbm-o4-i0p125",
            ),
        )
        self.assertEqual(module.parse_bm_list("BBM, bbm , Occamy, PUSHOUT"), ["bbm", "occamy", "pushout"])
        with self.assertRaises(module.argparse.ArgumentTypeError):
            module.parse_bm_list("dt,bogus")
        with self.assertRaises(module.argparse.ArgumentTypeError):
            module.parse_bm_default_traffic_class("dt-evict=7")
        with self.assertRaises(module.argparse.ArgumentTypeError):
            module.parse_bm_list("")

    def test_named_plot_views_filter_shared_run_bms(self):
        module = load_script_module()
        args = make_args(
            module,
            Path("/tmp"),
            bm=["dt", "bbm", "dt-spill"],
            plot_view=[
                ("baseline", ["dt", "bbm"]),
                ("ablation", ["dt", "dt-spill"]),
            ],
            enable_baseline_plot=True,
            enable_ablation_plot=True,
        )

        self.assertEqual(
            module.plot_views_for(args),
            [
                ("baseline", ["dt", "bbm"]),
                ("ablation", ["dt", "dt-spill"]),
            ],
        )
        jobs = module.build_summary_plot_jobs(args)
        self.assertEqual(len(jobs), 7)
        self.assertTrue(any("/plots/baseline" in " ".join(job[1]) for job in jobs))
        self.assertTrue(any("/plots/ablation" in " ".join(job[1]) for job in jobs))
        self.assertEqual(
            sum("ablation-comparisons" in job[1] for job in jobs),
            1,
        )

    def test_completion_marker_reuses_matching_and_replaces_changed_simulation(self):
        module = load_script_module()
        with tempfile.TemporaryDirectory() as tmpdir:
            tmp = Path(tmpdir)
            args = make_args(module, tmp, skip_generate=True)
            args.binary.write_bytes(b"binary")
            target = module.LoadTarget(20.0, 20.0)
            trace_dir = module.trace_output_dir_for_args(args, target)
            trace_dir.mkdir(parents=True)
            (trace_dir / "trace.csv").write_text("time_us,bytes\n0,1\n", encoding="ascii")
            cmd = module.build_sim_command(args, target, "dt")

            manifest, reused = module.prepare_run_target(args, target, "dt", cmd)
            self.assertFalse(reused)
            run_dir = module.build_run_dir(args, target, "dt")
            run_dir.mkdir(parents=True)
            module.completion_marker_path(run_dir).write_text(
                json.dumps(manifest), encoding="utf-8"
            )

            _, reused = module.prepare_run_target(args, target, "dt", cmd)
            self.assertTrue(reused)

            args.mtu += 1
            changed_cmd = module.build_sim_command(args, target, "dt")
            changed_manifest, reused = module.prepare_run_target(
                args, target, "dt", changed_cmd
            )
            self.assertFalse(reused)
            self.assertNotEqual(changed_manifest["signature"], manifest["signature"])
            self.assertFalse(run_dir.exists())

    def test_batch_continues_after_failure_and_marks_only_successes_for_reuse(self):
        module = load_script_module()
        with tempfile.TemporaryDirectory() as tmpdir:
            args = make_args(module, Path(tmpdir), skip_generate=True, parallel=1)
            args.binary.write_text(
                "#!/bin/sh\n"
                "echo simulation-output\n"
                'for arg do if [ "$arg" = --bm=dt ]; then exit 17; fi; done\n'
            )
            args.binary.chmod(0o755)
            target = module.LoadTarget(20.0, 20.0)
            module.trace_output_dir_for_args(args, target).mkdir(parents=True)
            grid = [("dt", target), ("bbm", target)]
            stdout, stderr = io.StringIO(), io.StringIO()
            with contextlib.redirect_stdout(stdout), contextlib.redirect_stderr(stderr):
                with self.assertRaisesRegex(RuntimeError, "dt@20%/20Gbps"):
                    module.run_simulations(args, grid, module.TEST_NAME)
                module.run_simulations(args, grid[1:], module.TEST_NAME)

            failed_log = module.build_run_log_path(args, target, "dt")
            self.assertIn(str(failed_log), stderr.getvalue())
            self.assertIn("returncode=17", failed_log.read_text())
            failed_dir = module.build_run_dir(args, target, "dt")
            self.assertFalse(module.completion_marker_path(failed_dir).exists())
            marker = module.completion_marker_path(module.build_run_dir(args, target, "bbm"))
            self.assertIn("completed_at", json.loads(marker.read_text()))
            self.assertIn("[reused]", stdout.getvalue())
            log = module.build_run_log_path(args, target, "bbm").read_text()
            self.assertIn("[metadata]\n", log)
            self.assertIn("[output]\nsimulation-output", log)

    def test_marker_write_failure_fails_batch_and_does_not_prevent_later_cases(self):
        module = load_script_module()
        with tempfile.TemporaryDirectory() as tmpdir:
            args = make_args(module, Path(tmpdir), skip_generate=True, parallel=1)
            args.binary.write_text("#!/bin/sh\nexit 0\n")
            args.binary.chmod(0o755)
            target = module.LoadTarget(20.0, 20.0)
            grid = [("dt", target), ("bbm", target)]
            with (
                mock.patch.object(
                    module, "write_completion_marker", side_effect=[OSError("write failed"), None]
                ) as write_marker,
                contextlib.redirect_stdout(io.StringIO()),
                contextlib.redirect_stderr(io.StringIO()),
                self.assertRaisesRegex(RuntimeError, "dt@20%/20Gbps"),
            ):
                module.run_simulations(args, grid, module.TEST_NAME)
            self.assertEqual(write_marker.call_count, 2)
            log = module.build_run_log_path(args, target, "dt").read_text()
            self.assertIn("completion failed: write failed", log)

    def test_run_summary_pipeline_processes_data_before_plotting(self):
        module = load_script_module()
        with tempfile.TemporaryDirectory() as tmpdir:
            tmp = Path(tmpdir)
            args = make_args(
                module,
                tmp,
                bm=["bbm", "occamy"],
                summary_parallel=4,
                plot_parallel=3,
                enable_baseline_plot=True,
                enable_traffic_analysis_plot=True,
                plot_view=[("baseline", ["bbm", "occamy"])],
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
            stage_lines = stdout.getvalue().splitlines()
            data_start = next(
                line
                for line in stage_lines
                if line.startswith("[stage:summary-data-processing] ")
                and "status=start" in line
            )
            plot_start = next(
                line
                for line in stage_lines
                if line.startswith("[stage:summary-plotting] ")
                and "status=start" in line
            )
            self.assertIn("workers=4", data_start)
            self.assertIn("workers=3", plot_start)
            plot_calls = calls[1:]
            self.assertEqual(len(plot_calls), 5)
            self.assertEqual(
                sorted(log_path.name for _, _, log_path in plot_calls),
                [
                    "plot-baseline-across-load.log",
                    "plot-baseline-congested-voq.log",
                    "plot-baseline-drop-rate-by-bm.log",
                    "plot-traffic-analysis-flow-size-cdf.log",
                    "plot-traffic-analysis-heatmap.log",
                ],
            )
            traffic_commands = [
                command
                for _, command, _ in plot_calls
                if "traffic-analysis" in command
            ]
            self.assertEqual(len(traffic_commands), 2)
            self.assertTrue(
                all(
                    "/plots/traffic-analysis" in " ".join(command)
                    for command in traffic_commands
                )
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
                "enable_baseline_plot",
                {"drop-rate-by-bm", "congested-voq", "across-load"},
            ),
            (
                "enable_ablation_plot",
                {
                    "drop-rate-by-bm",
                    "congested-voq",
                    "across-load",
                    "ablation-comparisons",
                },
            ),
            (
                "enable_traffic_analysis_plot",
                {"flow-size-cdf", "heatmap"},
            ),
        )

        for switch, expected_stages in cases:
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

                self.assertEqual(len(plot_commands), len(expected_stages))
                self.assertEqual(
                    {command[command.index("--stage") + 1] for command in plot_commands},
                    expected_stages,
                )

    def test_tracing_plans_summary_data_without_individual_plots(self):
        module = load_script_module()
        with tempfile.TemporaryDirectory() as tmpdir:
            tmp = Path(tmpdir)
            args = make_args(
                module,
                tmp,
                bm=["bbm"],
                end_load_percent=40.0,
                enable_tracing=True,
                dry_run=True,
            )
            grid = [("bbm", module.LoadTarget(30.0, 30.0)), ("bbm", module.LoadTarget(40.0, 40.0))]
            stdout = io.StringIO()

            with contextlib.redirect_stdout(stdout):
                module.run_simulations(args, grid, "star-sim-backbone-trace")

            lines = stdout.getvalue().splitlines()
            stage_lines = [line for line in lines if line.startswith("[stage:")]
            self.assertTrue(stage_lines)
            self.assertTrue(all("views=unified" in line for line in stage_lines))
            self.assertEqual(sum("--EnableTracing=1" in line for line in lines), len(grid))
            self.assertFalse(any("postprocess" in line for line in lines))
            self.assertTrue(
                any(line.startswith("[stage:summary-data-processing]") for line in lines)
            )
            self.assertFalse(
                any(line.startswith("[stage:summary-plotting]") for line in lines)
            )

    def test_run_simulations_dry_run_plans_data_before_plotting(self):
        module = load_script_module()
        with tempfile.TemporaryDirectory() as tmpdir:
            tmp = Path(tmpdir)
            args = make_args(
                module,
                tmp,
                bm=["bbm"],
                end_load_percent=40.0,
                enable_tracing=True,
                enable_ablation_plot=True,
                summary_parallel=4,
                plot_parallel=6,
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
            self.assertTrue(all("views=ablation" in line for line in stage_lines))
            for stage in ("summary-data-processing", "summary-plotting"):
                self.assertTrue(has_stage(stage, "planned"))
            data_planned = next(
                line
                for line in lines
                if line.startswith("[stage:summary-data-processing] ")
                and "status=planned" in line
            )
            plot_planned = next(
                line
                for line in lines
                if line.startswith("[stage:summary-plotting] ")
                and "status=planned" in line
            )
            self.assertIn("workers=4", data_planned)
            self.assertIn("workers=6", plot_planned)
            for stage in (
                "summary-plot-ablation-congested-voq",
                "summary-plot-ablation-across-load",
                "summary-plot-ablation-comparisons",
            ):
                self.assertTrue(has_stage(stage, "planned"))
            self.assertTrue(any("plot-ablation-congested-voq.log" in line for line in lines))
            self.assertTrue(any("plot-ablation-across-load.log" in line for line in lines))
            self.assertTrue(
                any("plot-ablation-comparisons.log" in line for line in lines)
            )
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
                bm=["bbm"],
                end_load_percent=20.0,
                enable_traffic_analysis_plot=True,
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
            self.assertTrue(
                has_stage("summary-plot-traffic-analysis-flow-size-cdf", "planned")
            )
            self.assertTrue(
                has_stage("summary-plot-traffic-analysis-heatmap", "planned")
            )
            plot_commands = [
                line for line in lines if "--image-root" in line
            ]
            self.assertEqual(len(plot_commands), 2)
            self.assertTrue(any("--stage flow-size-cdf" in command for command in plot_commands))
            self.assertTrue(any("--stage heatmap" in command for command in plot_commands))
            self.assertTrue(
                all("/plots/traffic-analysis" in command for command in plot_commands)
            )
            self.assertTrue(
                any("plot-traffic-analysis-flow-size-cdf.log" in line for line in lines)
            )
            self.assertTrue(
                any("plot-traffic-analysis-heatmap.log" in line for line in lines)
            )


if __name__ == "__main__":
    unittest.main()
