#!/usr/bin/env python3

import importlib.util
import tempfile
import unittest
from pathlib import Path


REPO_ROOT = Path(__file__).resolve().parents[3]
SCRIPT = REPO_ROOT / "examples/hybrid-buffer/tools/batch_sample_single_node_backbone_segments.py"


def load_script_module():
    spec = importlib.util.spec_from_file_location("batch_sample_single_node_backbone_segments", SCRIPT)
    module = importlib.util.module_from_spec(spec)
    assert spec.loader is not None
    spec.loader.exec_module(module)
    return module


class BatchSampleSingleNodeBackboneSegmentsTest(unittest.TestCase):
    def test_build_output_dir_uses_results_root_bandwidth_and_total_duration(self):
        module = load_script_module()
        output_dir = module.build_output_dir(Path("/tmp/results"), 100.0, 50.0, 1000)
        self.assertEqual(output_dir, Path("/tmp/results/100G-50%-10us-1ms"))
        output_dir = module.build_output_dir(Path("/tmp/results"), 100.0, 50.0, 1000, 10, 100)
        self.assertEqual(output_dir, Path("/tmp/results/100G-50%-100us-10ms"))
        output_dir = module.build_output_dir(Path("/tmp/results"), 100.0, 50.0, 1000, 1, 1000)
        self.assertEqual(output_dir, Path("/tmp/results/100G-50%-1000us-1ms"))

    def test_build_command_matches_scale_script_interface(self):
        module = load_script_module()
        with tempfile.TemporaryDirectory() as tmpdir:
            tmp_path = Path(tmpdir)
            input_csv = tmp_path / "input.csv"
            input_csv.write_text("time_us," + ",".join(f"port{i}_bytes" for i in range(31)) + "\n",
                                 encoding="ascii")

            args = module.argparse.Namespace(
                input=input_csv,
                results_root=tmp_path / "results",
                link_gbps=100.0,
                start_load_percent=20.0,
                end_load_percent=90.0,
                step_load_percent=10.0,
                start_gbps=None,
                end_gbps=None,
                step_gbps=None,
                num_segments=32,
                segments_per_trace=10,
                segment_us=1000,
                input_bin_us=10,
                scale_window_us=1000,
                min_total_bytes=1,
                seed=11,
                port_count=32,
                progress=True,
                dry_run=False,
            )

            cmd = module.build_command(args, module.LoadTarget(load_percent=60.0, target_gbps=60.0))

            self.assertEqual(cmd[0], module.sys.executable)
            self.assertEqual(cmd[1], str(module.SCALE_SCRIPT))
            self.assertIn("--sample-segments", cmd)
            self.assertIn("--progress", cmd)
            self.assertIn(str(tmp_path / "results/100G-60%-10us-10ms"), cmd)
            self.assertIn("--segments-per-trace", cmd)
            self.assertIn("10", cmd)
            self.assertIn("--target-gbps", cmd)
            self.assertIn("60", cmd)


if __name__ == "__main__":
    unittest.main()
