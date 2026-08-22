import csv
import importlib.util
import tempfile
import unittest
from pathlib import Path


REPO_ROOT = Path(__file__).resolve().parents[3]
SCRIPT = REPO_ROOT / "examples/hybrid-buffer/tools/plot_pcap_trace_traffic_heatmaps.py"


def load_module():
    spec = importlib.util.spec_from_file_location("pcap_trace_traffic_heatmaps", SCRIPT)
    module = importlib.util.module_from_spec(spec)
    assert spec.loader is not None
    spec.loader.exec_module(module)
    return module


def write_flows(path: Path, rows: list[dict[str, str]]) -> None:
    path.parent.mkdir(parents=True)
    with path.open("w", newline="", encoding="ascii") as handle:
        writer = csv.DictWriter(handle, fieldnames=("src_port", "dst_port", "flow_size_bytes"))
        writer.writeheader()
        writer.writerows(rows)


class PcapTraceTrafficHeatmapTest(unittest.TestCase):
    def test_uses_one_bm_representative_per_load_and_aggregates_od_bytes(self):
        module = load_module()
        with tempfile.TemporaryDirectory() as tmpdir:
            root = Path(tmpdir)
            rows = [
                {"src_port": "0", "dst_port": "1", "flow_size_bytes": "100"},
                {"src_port": "1", "dst_port": "2", "flow_size_bytes": "50"},
                {"src_port": "1", "dst_port": "2", "flow_size_bytes": "150"},
            ]
            write_flows(root / "bbm" / "40%" / "generated-traffic-flows.csv", rows)
            write_flows(root / "themis" / "40%" / "generated-traffic-flows.csv", rows)

            representatives = module.representative_flow_files(root)
            self.assertEqual(set(representatives), {"40%"})
            self.assertIn("bbm", str(representatives["40%"]))

            matrix = module.build_demand_matrix(representatives["40%"], port_count=4)
            self.assertEqual(matrix.shape, (4, 4))
            self.assertEqual(matrix[0, 1], 100)
            self.assertEqual(matrix[1, 2], 200)
            self.assertEqual(matrix.sum(), 300)

    def test_writes_heatmap_and_port_occupancy_distribution(self):
        module = load_module()
        with tempfile.TemporaryDirectory() as tmpdir:
            root = Path(tmpdir)
            flow_csv = root / "bbm" / "20%" / "generated-traffic-flows.csv"
            write_flows(
                flow_csv,
                [{"src_port": "0", "dst_port": "1", "flow_size_bytes": "100"}],
            )
            output_path = root / "traffic-matrix-heat-map" / "20%" / "traffic-demand-heatmap.png"
            output_path.parent.mkdir(parents=True)
            matrix = module.build_demand_matrix(flow_csv, port_count=2)
            module.plot_heatmap(matrix, output_path, "test")
            distribution_csv = output_path.with_name("hotspot-share-distribution.csv")
            distribution_png = output_path.with_name("hotspot-share-distribution.png")
            module.write_hotspot_distribution_csv(
                distribution_csv, matrix, duration_us=100, port_rate_gbps=0.01
            )
            module.plot_hotspot_distribution(
                matrix, distribution_png, "test", duration_us=100, port_rate_gbps=0.01
            )

            with distribution_csv.open(newline="", encoding="ascii") as handle:
                rows = list(csv.DictReader(handle))
            self.assertTrue(output_path.is_file())
            self.assertTrue(distribution_png.is_file())
            self.assertEqual(rows[0]["port_index"], "1")
            self.assertEqual(rows[0]["average_ingress_gbps"], "0.008")
            self.assertEqual(rows[0]["port_egress_rate_gbps"], "0.01")
            self.assertEqual(rows[0]["egress_load_percent"], "80")


if __name__ == "__main__":
    unittest.main()
