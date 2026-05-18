#!/usr/bin/env python3

import importlib.util
import tempfile
import unittest
from pathlib import Path


REPO_ROOT = Path(__file__).resolve().parents[3]
SCRIPT = REPO_ROOT / "examples/hybrid-buffer/tools/batch_run_relative_udp_from_trace_dirs.py"


def load_script_module():
    spec = importlib.util.spec_from_file_location("batch_run_relative_udp_from_trace_dirs", SCRIPT)
    module = importlib.util.module_from_spec(spec)
    assert spec.loader is not None
    spec.loader.exec_module(module)
    return module


class BatchRunRelativeUdpFromTraceDirsTest(unittest.TestCase):
    def test_build_trace_and_output_dirs_match_expected_layout(self):
        module = load_script_module()
        self.assertEqual(
            module.build_trace_dir(Path("/tmp/results"), 40, 1000),
            Path("/tmp/results/random-segment-traces-40g-1ms"),
        )
        self.assertEqual(
            module.build_output_dir(Path("/tmp/results/out"), 40, 1000),
            Path("/tmp/results/out/40g-1ms"),
        )

    def test_build_command_uses_trace_dir_and_output_dir(self):
        module = load_script_module()
        with tempfile.TemporaryDirectory() as tmpdir:
            tmp_path = Path(tmpdir)
            binary = tmp_path / "ns3.37-star-sim-backbone-trace-optimized"
            binary.write_text("", encoding="ascii")

            trace_root = tmp_path / "results"
            trace_dir = trace_root / "random-segment-traces-60g-1ms"
            trace_dir.mkdir(parents=True)
            for index in range(32):
                (trace_dir / f"trace-{index:02d}.csv").write_text("time_us\n", encoding="ascii")

            args = module.argparse.Namespace(
                trace_root=trace_root,
                output_root=tmp_path / "sim-results",
                binary=binary,
                topology_yaml=None,
                start_gbps=30,
                end_gbps=90,
                step_gbps=10,
                segment_us=1000,
                port_count=32,
                link_delay_us=1,
                mtu=1500,
                pkt_size=1000,
                host_queue_mb=64,
                drain_guard_us=10,
                bm="DT",
                enable_8qos=False,
                default_traffic_class=7,
                enable_tracing=False,
                dry_run=False,
            )

            cmd = module.build_command(args, 60)

            self.assertEqual(cmd[0], str(binary))
            self.assertIn(f"--CsvDir={trace_dir}", cmd)
            self.assertIn(f"--OutputDir={tmp_path / 'sim-results' / '60g-1ms'}", cmd)
            self.assertIn("--Enable8Qos=0", cmd)
            self.assertIn("--DefaultTrafficClass=7", cmd)
            self.assertIn("--EnableTracing=0", cmd)


if __name__ == "__main__":
    unittest.main()
