#!/usr/bin/env python3

import contextlib
import importlib.util
import io
import tempfile
import threading
import unittest
from pathlib import Path


REPO_ROOT = Path(__file__).resolve().parents[3]
SCRIPT = REPO_ROOT / "examples/hybrid-buffer/tools/run_relative_udp_pipeline.py"


def load_script_module():
    spec = importlib.util.spec_from_file_location("run_relative_udp_pipeline", SCRIPT)
    module = importlib.util.module_from_spec(spec)
    assert spec.loader is not None
    spec.loader.exec_module(module)
    return module


def make_args(module, tmp: Path, **overrides):
    values = {
        "input": tmp / "input.csv",
        "results_root": tmp / "results",
        "sim_output_root": tmp / "sim-results",
        "binary": tmp / "binary",
        "start_gbps": 30,
        "end_gbps": 90,
        "step_gbps": 10,
        "num_segments": 32,
        "segment_us": 1000,
        "input_bin_us": 10,
        "scale_window_us": 1000,
        "min_total_bytes": 1,
        "seed": 11,
        "jobs": 2,
        "port_count": 32,
        "link_delay_us": 1,
        "mtu": 1500,
        "pkt_size": 1000,
        "host_queue_mb": 64,
        "drain_guard_us": 10,
        "bm": ["dt-evict"],
        "enable_tracing": False,
        "skip_generate": False,
        "dry_run": False,
        "progress": False,
    }
    values.update(overrides)
    return module.argparse.Namespace(**values)


class RunRelativeUdpPipelineTest(unittest.TestCase):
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

    def test_build_sim_command_points_to_matching_trace_and_output_dirs(self):
        module = load_script_module()
        with tempfile.TemporaryDirectory() as tmpdir:
            tmp = Path(tmpdir)
            args = make_args(module, tmp, bm=["bbm", "occamy"], enable_tracing=True)
            cmd = module.build_sim_command(args, 70, "bbm")
            self.assertEqual(cmd[0], str(args.binary))
            self.assertIn("--CsvDir=" + str(tmp / "results/random-segment-traces-70g-1ms"), cmd)
            self.assertIn("--OutputDir=" + str(tmp / "sim-results/bbm/70g-1ms"), cmd)
            self.assertIn("--bm=bbm", cmd)
            self.assertIn("--EnableTracing=1", cmd)

    def test_build_summary_command_targets_summary_dir_under_sim_output_root(self):
        module = load_script_module()
        with tempfile.TemporaryDirectory() as tmpdir:
            tmp = Path(tmpdir)
            args = make_args(module, tmp, bm=["bbm", "occamy"], enable_tracing=True)
            cmd = module.build_summary_command(args, "star-sim-test-04-relative-udp")
            self.assertEqual(cmd[0], module.sys.executable)
            self.assertEqual(cmd[1], str(module.SUMMARY_PLOT_SCRIPT))
            self.assertIn("--results-root", cmd)
            self.assertIn(str(tmp / "sim-results"), cmd)
            self.assertIn("--output-dir", cmd)
            self.assertIn(str(tmp / "sim-results" / "summary"), cmd)
            self.assertIn("--segment-ms", cmd)
            self.assertIn("1", cmd)

    def test_parse_bm_list_validates_and_dedupes(self):
        module = load_script_module()
        self.assertEqual(module.parse_bm_list("dt-evict,bbm"), ["dt-evict", "bbm"])
        self.assertEqual(module.parse_bm_list("BBM, bbm , Occamy, PUSHOUT"), ["bbm", "occamy", "pushout"])
        with self.assertRaises(module.argparse.ArgumentTypeError):
            module.parse_bm_list("dt-evict,bogus")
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
                jobs=2,
            )
            grid = [("bbm", 30), ("occamy", 40)]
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
                    events.append(("summary", str(log_path)))

            module.append_log = fake_append_log
            module.postprocess_run = fake_postprocess_run
            module.run_command = fake_run_command

            module.postprocess_all_runs(args, grid, "star-sim-test-04-relative-udp")

            summary_index = next(i for i, event in enumerate(events) if event[0] == "summary")
            start_indices = [i for i, event in enumerate(events) if event[0] == "start"]
            self.assertEqual(len(start_indices), len(grid))
            self.assertLess(summary_index, min(start_indices))

    def test_run_simulations_dry_run_prints_summary_before_postprocess_stage(self):
        module = load_script_module()
        with tempfile.TemporaryDirectory() as tmpdir:
            tmp = Path(tmpdir)
            args = make_args(
                module,
                tmp,
                bm=["bbm"],
                end_gbps=40,
                enable_tracing=True,
                dry_run=True,
            )
            grid = [("bbm", 30), ("bbm", 40)]
            stdout = io.StringIO()

            with contextlib.redirect_stdout(stdout):
                module.run_simulations(args, grid, "star-sim-test-04-relative-udp")

            lines = stdout.getvalue().splitlines()
            postprocess_indices = [i for i, line in enumerate(lines) if line.startswith("[postprocess]")]
            summary_index = next(i for i, line in enumerate(lines) if line == "[summary]")
            self.assertEqual(len(postprocess_indices), len(grid))
            self.assertLess(summary_index, min(postprocess_indices))


if __name__ == "__main__":
    unittest.main()
