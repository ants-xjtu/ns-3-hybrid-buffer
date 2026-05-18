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
    def test_build_output_dir_uses_results_root_and_bandwidth(self):
        module = load_script_module()
        output_dir = module.build_output_dir(Path("/tmp/results"), 50, 1000)
        self.assertEqual(output_dir, Path("/tmp/results/random-segment-traces-50g-1ms"))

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
                start_gbps=30,
                end_gbps=90,
                step_gbps=10,
                num_segments=32,
                segment_us=1000,
                input_bin_us=10,
                scale_window_us=1000,
                min_total_bytes=1,
                seed=11,
                progress=True,
                dry_run=False,
            )

            cmd = module.build_command(args, 60)

            self.assertEqual(cmd[0], module.sys.executable)
            self.assertEqual(cmd[1], str(module.SCALE_SCRIPT))
            self.assertIn("--sample-segments", cmd)
            self.assertIn("--progress", cmd)
            self.assertIn(str(tmp_path / "results/random-segment-traces-60g-1ms"), cmd)


if __name__ == "__main__":
    unittest.main()
