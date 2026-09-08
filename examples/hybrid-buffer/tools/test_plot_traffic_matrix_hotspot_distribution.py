import csv
import importlib.util
import tempfile
import unittest
from pathlib import Path
from unittest.mock import patch


REPO_ROOT = Path(__file__).resolve().parents[3]
SCRIPT = REPO_ROOT / "examples/hybrid-buffer/tools/plot_traffic_matrix_hotspot_distribution.py"


def load_module():
    spec = importlib.util.spec_from_file_location("traffic_matrix_hotspot_distribution", SCRIPT)
    module = importlib.util.module_from_spec(spec)
    assert spec.loader is not None
    spec.loader.exec_module(module)
    return module


def write_matrix(path: Path, port_rate_gbps: float, matrix: list[list[float]]) -> None:
    lines = [
        f"num_ports {len(matrix)}",
        f"port_rate_gbps {port_rate_gbps}",
        "num_epochs 1",
        "epoch_duration_us 1000",
        "mode test",
        "",
        "epoch 0",
    ]
    lines.extend(" ".join(str(value) for value in row) for row in matrix)
    path.write_text("\n".join(lines) + "\n", encoding="ascii")


class TrafficMatrixHotspotDistributionTest(unittest.TestCase):
    def test_writes_port_load_relative_to_matrix_egress_rate(self):
        module = load_module()
        with tempfile.TemporaryDirectory() as tmpdir:
            root = Path(tmpdir)
            first = root / "epoch-000-first.txt"
            second = root / "epoch-001-second.txt"
            write_matrix(first, 100.0, [[0.0, 80.0], [20.0, 0.0]])
            write_matrix(second, 100.0, [[0.0, 120.0], [40.0, 0.0]])
            selection = root / "selected-epochs.txt"
            selection.write_text(f"{first.name}\n{second.name}\n", encoding="ascii")
            output_dir = root / "output"

            with patch(
                "sys.argv",
                [
                    str(SCRIPT),
                    "--matrix-dir",
                    str(root),
                    "--selection-file",
                    str(selection),
                    "--output-dir",
                    str(output_dir),
                ],
            ):
                self.assertEqual(module.main(), 0)

            with (output_dir / "hotspot-share-distribution.csv").open(
                newline="", encoding="ascii"
            ) as handle:
                rows = list(csv.DictReader(handle))
            self.assertTrue((output_dir / "hotspot-share-distribution.png").is_file())
            self.assertEqual([row["port_index"] for row in rows], ["0", "1"])
            self.assertEqual([row["rank"] for row in rows], ["2", "1"])
            self.assertEqual(rows[0]["average_ingress_gbps"], "30")
            self.assertEqual(rows[0]["port_egress_rate_gbps"], "100")
            self.assertEqual(rows[0]["egress_load_percent"], "30")
            self.assertEqual(rows[1]["average_ingress_gbps"], "100")
            self.assertEqual(rows[1]["egress_load_percent"], "100")

    def test_can_separate_csv_data_from_plot_images(self):
        module = load_module()
        with tempfile.TemporaryDirectory() as tmpdir:
            root = Path(tmpdir)
            matrix = root / "epoch-000-first.txt"
            write_matrix(matrix, 100.0, [[0.0, 80.0], [20.0, 0.0]])
            selection = root / "selected-epochs.txt"
            selection.write_text(f"{matrix.name}\n", encoding="ascii")
            output_dir = root / "plots"
            data_dir = root / "data"

            with patch(
                "sys.argv",
                [
                    str(SCRIPT),
                    "--matrix-dir",
                    str(root),
                    "--selection-file",
                    str(selection),
                    "--output-dir",
                    str(output_dir),
                    "--data-dir",
                    str(data_dir),
                ],
            ):
                self.assertEqual(module.main(), 0)

            self.assertTrue((data_dir / "hotspot-share-distribution.csv").is_file())
            self.assertTrue((output_dir / "hotspot-share-distribution.png").is_file())
            self.assertFalse((output_dir / "hotspot-share-distribution.csv").exists())


if __name__ == "__main__":
    unittest.main()
