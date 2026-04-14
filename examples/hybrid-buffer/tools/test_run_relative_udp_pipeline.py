#!/usr/bin/env python3

import importlib.util
import tempfile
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


class RunRelativeUdpPipelineTest(unittest.TestCase):
    def test_build_trace_generate_command_contains_expected_flags(self):
        module = load_script_module()
        with tempfile.TemporaryDirectory() as tmpdir:
            tmp = Path(tmpdir)
            input_csv = tmp / "input.csv"
            input_csv.write_text("time_us\n", encoding="ascii")
            args = module.argparse.Namespace(
                input=input_csv,
                results_root=tmp / "results",
                sim_output_root=tmp / "sim-results",
                binary=tmp / "binary",
                start_gbps=30,
                end_gbps=90,
                step_gbps=10,
                num_segments=32,
                segment_us=1000,
                input_bin_us=10,
                scale_window_us=1000,
                min_total_bytes=1,
                seed=11,
                jobs=2,
                port_count=32,
                link_delay_us=1,
                mtu=1500,
                pkt_size=1000,
                host_queue_mb=64,
                drain_guard_us=10,
                bm=["dt-evict"],
                enable_tracing=False,
                skip_generate=False,
                dry_run=False,
                progress=True,
            )
            cmd = module.build_trace_generate_command(args)
            self.assertEqual(cmd[0], module.sys.executable)
            self.assertEqual(cmd[1], str(module.TRACE_BATCH_SCRIPT))
            self.assertIn("--progress", cmd)

    def test_build_sim_command_points_to_matching_trace_and_output_dirs(self):
        module = load_script_module()
        with tempfile.TemporaryDirectory() as tmpdir:
            tmp = Path(tmpdir)
            args = module.argparse.Namespace(
                input=tmp / "input.csv",
                results_root=tmp / "results",
                sim_output_root=tmp / "sim-results",
                binary=tmp / "binary",
                start_gbps=30,
                end_gbps=90,
                step_gbps=10,
                num_segments=32,
                segment_us=1000,
                input_bin_us=10,
                scale_window_us=1000,
                min_total_bytes=1,
                seed=11,
                jobs=2,
                port_count=32,
                link_delay_us=1,
                mtu=1500,
                pkt_size=1000,
                host_queue_mb=64,
                drain_guard_us=10,
                bm=["bbm", "occamy"],
                enable_tracing=True,
                skip_generate=False,
                dry_run=False,
                progress=False,
            )
            cmd = module.build_sim_command(args, 70, "bbm")
            self.assertEqual(cmd[0], str(args.binary))
            self.assertIn("--CsvDir=" + str(tmp / "results/random-segment-traces-70g-1ms"), cmd)
            self.assertIn("--OutputDir=" + str(tmp / "sim-results/bbm/70g-1ms"), cmd)
            self.assertIn("--bm=bbm", cmd)
            self.assertIn("--EnableTracing=1", cmd)

    def test_parse_bm_list_validates_and_dedupes(self):
        module = load_script_module()
        self.assertEqual(module.parse_bm_list("dt-evict,bbm"), ["dt-evict", "bbm"])
        self.assertEqual(module.parse_bm_list("BBM, bbm , Occamy"), ["bbm", "occamy"])
        with self.assertRaises(module.argparse.ArgumentTypeError):
            module.parse_bm_list("dt-evict,bogus")
        with self.assertRaises(module.argparse.ArgumentTypeError):
            module.parse_bm_list("")


if __name__ == "__main__":
    unittest.main()
