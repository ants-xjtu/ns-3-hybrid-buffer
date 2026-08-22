import csv
import importlib.util
import tempfile
import unittest
from pathlib import Path


REPO_ROOT = Path(__file__).resolve().parents[3]
SCRIPT = REPO_ROOT / "examples/hybrid-buffer/tools/plot_pcap_trace_flow_size_cdf.py"


def load_module():
    spec = importlib.util.spec_from_file_location("pcap_trace_flow_size_cdf", SCRIPT)
    module = importlib.util.module_from_spec(spec)
    assert spec.loader is not None
    spec.loader.exec_module(module)
    return module


class RelativeUdpFlowSizeCdfTest(unittest.TestCase):
    def test_collects_one_representative_per_rate_load(self):
        module = load_module()
        with tempfile.TemporaryDirectory() as tmpdir:
            root = Path(tmpdir)
            for bm in ("bbm", "themis"):
                path = root / bm / "100G-90%-10us-10ms" / "generated-traffic-flows.csv"
                path.parent.mkdir(parents=True)
                with path.open("w", newline="", encoding="ascii") as handle:
                    writer = csv.DictWriter(handle, fieldnames=["flow_size_bytes"])
                    writer.writeheader()
                    writer.writerows([{"flow_size_bytes": "100"}, {"flow_size_bytes": "300"}])

            self.assertEqual(
                module.collect_flow_sizes(root),
                {"100G-90%-10us-10ms": [100, 300]},
            )
            self.assertEqual(module.percentile_99([100, 200, 300]), 300)

    def test_filters_by_link_bin_and_duration(self):
        module = load_module()
        with tempfile.TemporaryDirectory() as tmpdir:
            root = Path(tmpdir)
            expected = root / "bbm" / "100G-90%-100us-1ms" / "generated-traffic-flows.csv"
            other_bin = root / "bbm" / "100G-90%-10us-1ms" / "generated-traffic-flows.csv"
            other_duration = root / "bbm" / "100G-90%-100us-100us" / "generated-traffic-flows.csv"
            for path, flow_size in ((expected, 100), (other_bin, 200), (other_duration, 300)):
                path.parent.mkdir(parents=True)
                path.write_text(f"flow_size_bytes\n{flow_size}\n", encoding="ascii")

            self.assertEqual(
                module.collect_flow_sizes(root, link_gbps=100, input_bin_us=100, total_us=1000),
                {"100G-90%-100us-1ms": [100]},
            )
            self.assertEqual(
                module.resolve_output_dir(root / "flow-size-cdf", 100, 100, 100),
                root / "flow-size-cdf-100G-100us-100us",
            )
            self.assertEqual(
                module.resolve_output_dir(
                    root / "100G-100us-100us-aggregate" / "flow-size-cdf", 100, 100, 100
                ),
                root / "100G-100us-100us-aggregate" / "flow-size-cdf",
            )
            for run_group in ("comparison", "ablation"):
                grouped_output = root / "100G-100us-100us" / run_group / "flow-size-cdf"
                self.assertEqual(
                    module.resolve_output_dir(grouped_output, 100, 100, 100),
                    grouped_output,
                )

    def test_resolve_output_dir_keeps_destination_nested_timeslice_cdf(self):
        module = load_module()
        scenario_root = Path("/tmp/results/40G-400us-400us-timeslice-400us")
        for destination in ("ip", "prefix-ecmp-8way"):
            standalone_output = scenario_root / destination / "flow-size-cdf"
            self.assertEqual(
                module.resolve_output_dir(standalone_output, 40, 400, 400),
                standalone_output,
            )
            for run_group in ("comparison", "ablation"):
                grouped_output = scenario_root / destination / run_group / "flow-size-cdf"
                self.assertEqual(
                    module.resolve_output_dir(grouped_output, 40, 400, 400),
                    grouped_output,
                )

    def test_collects_load_only_directory_with_scenario_context(self):
        module = load_module()
        with tempfile.TemporaryDirectory() as tmpdir:
            root = Path(tmpdir)
            for bm in ("bbm", "themis"):
                path = root / bm / "40%" / "generated-traffic-flows.csv"
                path.parent.mkdir(parents=True)
                path.write_text("flow_size_bytes\n100\n", encoding="ascii")

            self.assertEqual(
                module.collect_flow_sizes(root, link_gbps=100, input_bin_us=100, total_us=100),
                {"100G-40%": [100]},
            )

    def test_writes_summary_and_cdf_plots(self):
        module = load_module()
        with tempfile.TemporaryDirectory() as tmpdir:
            output_dir = Path(tmpdir) / "flow-size-cdf"
            module.write_outputs({"100G-90%-10us-10ms": [100, 300]}, output_dir)

            summary_path = output_dir / "pcap-trace-flow-size-summary.csv"
            with summary_path.open(newline="", encoding="ascii") as handle:
                rows = list(csv.DictReader(handle))
            self.assertEqual(rows[0]["flow_count"], "2")
            self.assertEqual(rows[0]["avg_flow_size_bytes"], "200.0")
            self.assertEqual(rows[0]["p99_flow_size_bytes"], "300")
            self.assertTrue(
                (output_dir / "pcap-trace-flow-size-cdf-100G-90%-10us-10ms.png").is_file()
            )
            self.assertTrue(
                (output_dir / "pcap-trace-flow-size-cdf-100G-90%-10us-10ms.pdf").is_file()
            )


if __name__ == "__main__":
    unittest.main()
