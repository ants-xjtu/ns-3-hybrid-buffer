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
        "port_count": 32,
        "link_delay_us": 1,
        "mtu": 1500,
        "pkt_size": 1000,
        "host_queue_mb": 64,
        "drain_guard_us": 10,
        "enable_8qos": False,
        "default_traffic_class": 7,
        "bm_default_traffic_class": {},
        "bm": ["dt"],
        "enable_tracing": False,
        "aggregate": False,
        "auto_summary": False,
        "postprocess": False,
        "skip_generate": False,
        "dry_run": False,
        "progress": False,
    }
    values.update(overrides)
    return module.argparse.Namespace(**values)


class RunPcapTracePipelineTest(unittest.TestCase):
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

    def test_build_sim_command_points_to_matching_trace_and_output_dirs(self):
        module = load_script_module()
        with tempfile.TemporaryDirectory() as tmpdir:
            tmp = Path(tmpdir)
            args = make_args(module, tmp, bm=["bbm", "occamy"], enable_tracing=True, segments_per_trace=10)
            cmd = module.build_sim_command(args, module.LoadTarget(load_percent=70.0, target_gbps=70.0), "bbm")
            self.assertEqual(cmd[0], str(args.binary))
            self.assertIn("--CsvDir=" + str(tmp / "results/100G-70%-10us-10ms"), cmd)
            self.assertIn("--OutputDir=" + str(tmp / "sim-results/100G-10us-10ms/bbm/70%"), cmd)
            self.assertIn("--PortRateGbps=100", cmd)
            self.assertIn("--bm=bbm", cmd)
            self.assertIn("--Enable8Qos=0", cmd)
            self.assertIn("--DefaultTrafficClass=7", cmd)
            self.assertIn("--EnableTracing=1", cmd)
            self.assertIn("--Aggregate=0", cmd)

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
        self.assertFalse(hasattr(args, "ablation"))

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
                Path(tmpdir) / "sim-results" / "100G-100us-100us-aggregate",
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
                Path(tmpdir) / "sim-results" / "100G-100us-100us",
            )

    def test_build_summary_command_targets_summary_dir_under_sim_output_root(self):
        module = load_script_module()
        with tempfile.TemporaryDirectory() as tmpdir:
            tmp = Path(tmpdir)
            args = make_args(module, tmp, bm=["bbm", "occamy"], enable_tracing=True)
            cmd = module.build_summary_command(args, "star-sim-backbone-trace")
            self.assertEqual(cmd[0], module.sys.executable)
            self.assertEqual(cmd[1], str(module.SUMMARY_PLOT_SCRIPT))
            results_root_index = cmd.index("--results-root")
            self.assertEqual(
                cmd[results_root_index + 1],
                str(tmp / "sim-results" / "100G-10us-1ms"),
            )
            self.assertIn("--output-dir", cmd)
            self.assertIn(str(tmp / "sim-results" / "100G-10us-1ms" / "summary"), cmd)
            self.assertIn("--segment-us", cmd)
            self.assertIn("1000", cmd)
            self.assertIn("--link-gbps", cmd)
            self.assertIn("100", cmd)
            self.assertIn("--bm", cmd)
            self.assertIn("bbm,occamy", cmd)
            grouped_args = make_args(
                module,
                tmp,
                run_group="ablation",
                bm=["bbm", "bbm-reactive"],
            )
            grouped_cmd = module.build_summary_command(grouped_args, "star-sim-backbone-trace")
            self.assertIn(
                str(tmp / "sim-results" / "100G-10us-1ms" / "ablation" / "summary"),
                grouped_cmd,
            )
            self.assertIn("bbm,bbm-reactive", grouped_cmd)

    def test_build_scenario_summary_command_targets_summary_dir_under_sim_output_root(self):
        module = load_script_module()
        with tempfile.TemporaryDirectory() as tmpdir:
            tmp = Path(tmpdir)
            args = make_args(module, tmp, bm=["bbm", "occamy"], enable_tracing=True)
            cmd = module.build_scenario_summary_command(args, "star-sim-backbone-trace")
            self.assertEqual(cmd[0], module.sys.executable)
            self.assertEqual(cmd[1], str(module.SCENARIO_SUMMARY_PLOT_SCRIPT))
            results_root_index = cmd.index("--results-root")
            self.assertEqual(
                cmd[results_root_index + 1],
                str(tmp / "sim-results" / "100G-10us-1ms"),
            )
            self.assertIn("--output-dir", cmd)
            self.assertIn(str(tmp / "sim-results" / "100G-10us-1ms" / "summary"), cmd)
            self.assertIn("--segment-us", cmd)
            self.assertIn("1000", cmd)
            self.assertIn("--link-gbps", cmd)
            self.assertIn("100", cmd)
            self.assertIn("--bm", cmd)
            self.assertIn("bbm,occamy", cmd)

    def test_build_summary_commands_preserve_sub_millisecond_duration(self):
        module = load_script_module()
        with tempfile.TemporaryDirectory() as tmpdir:
            tmp = Path(tmpdir)
            args = make_args(module, tmp, segment_us=100)
            commands = (
                module.build_summary_command(args, "star-sim-backbone-trace"),
                module.build_scenario_summary_command(args, "star-sim-backbone-trace"),
                module.build_flow_size_cdf_command(args),
                module.build_traffic_heatmap_command(args),
            )
            for command in commands:
                duration_index = command.index("--segment-us")
                self.assertEqual(command[duration_index + 1], "100")

            cdf_command = commands[2]
            output_index = cdf_command.index("--output-dir")
            self.assertEqual(
                cdf_command[output_index + 1],
                str(tmp / "sim-results" / "100G-10us-100us" / "flow-size-cdf"),
            )
            self.assertIn("--input-bin-us", cdf_command)
            self.assertIn("10", cdf_command)

            heatmap_command = commands[3]
            output_index = heatmap_command.index("--output-dir")
            self.assertEqual(
                heatmap_command[output_index + 1],
                str(tmp / "sim-results" / "100G-10us-100us" / "traffic-matrix-heat-map"),
            )
            self.assertIn("--port-count", heatmap_command)

    def test_parse_bm_list_validates_and_dedupes(self):
        module = load_script_module()
        self.assertEqual(module.parse_bm_list("dt-sram,dt,bbm"), ["dt-sram", "dt", "bbm"])
        self.assertEqual(
            module.parse_bm_list("bbm-no-bandwidth"),
            ["bbm-bandwidth-agnostic"],
        )
        self.assertEqual(module.parse_bm_list("dt-evict"), ["dt"])
        self.assertEqual(module.parse_bm_default_traffic_class("dt-evict=7"), {"dt": 7})
        self.assertEqual(module.COMPARISON_BMS, ("dt", "bbm", "occamy", "pushout", "themis"))
        self.assertEqual(module.parse_bm_list("BBM, bbm , Occamy, PUSHOUT"), ["bbm", "occamy", "pushout"])
        with self.assertRaises(module.argparse.ArgumentTypeError):
            module.parse_bm_list("dt,bogus")
        with self.assertRaises(module.argparse.ArgumentTypeError):
            module.parse_bm_list("")

    def test_postprocess_all_runs_runs_summary_before_parallel_postprocess(self):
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

            def fake_run_command(cmd: list[str], log_path: Path | None = None) -> None:
                with lock:
                    name = "scenario-summary" if log_path and log_path.name == "scenario-summary.log" else "summary"
                    events.append((name, str(log_path)))

            module.append_log = fake_append_log
            module.postprocess_run = fake_postprocess_run
            module.run_command = fake_run_command

            module.postprocess_all_runs(args, grid, "star-sim-backbone-trace")

            summary_index = next(i for i, event in enumerate(events) if event[0] == "summary")
            scenario_summary_index = next(
                i for i, event in enumerate(events) if event[0] == "scenario-summary"
            )
            start_indices = [i for i, event in enumerate(events) if event[0] == "start"]
            self.assertEqual(len(start_indices), len(grid))
            self.assertLess(summary_index, scenario_summary_index)
            self.assertLess(scenario_summary_index, min(start_indices))

    def test_run_simulations_dry_run_prints_summary_before_postprocess_stage(self):
        module = load_script_module()
        with tempfile.TemporaryDirectory() as tmpdir:
            tmp = Path(tmpdir)
            args = make_args(
                module,
                tmp,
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
            summary_index = next(i for i, line in enumerate(lines) if line == "[summary]")
            scenario_summary_index = next(
                i for i, line in enumerate(lines) if line == "[summary-scenario]"
            )
            self.assertEqual(len(postprocess_indices), len(grid))
            self.assertLess(summary_index, scenario_summary_index)
            self.assertLess(scenario_summary_index, min(postprocess_indices))

    def test_run_simulations_dry_run_auto_summary_omits_postprocess_stage(self):
        module = load_script_module()
        with tempfile.TemporaryDirectory() as tmpdir:
            tmp = Path(tmpdir)
            args = make_args(
                module,
                tmp,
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
            self.assertTrue(any(line == "[summary]" for line in lines))
            self.assertTrue(any(line == "[flow-size-cdf]" for line in lines))
            self.assertTrue(any(line == "[traffic-matrix-heat-map]" for line in lines))
            self.assertFalse(any(line == "[summary-scenario]" for line in lines))
            self.assertFalse(any(line.startswith("[postprocess]") for line in lines))


if __name__ == "__main__":
    unittest.main()
