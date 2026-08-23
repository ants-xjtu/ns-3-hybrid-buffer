#!/usr/bin/env python3

import importlib.util
import subprocess
import tempfile
import textwrap
import unittest
from pathlib import Path
from unittest.mock import patch

import numpy as np


REPO_ROOT = Path(__file__).resolve().parents[3]
SCRIPT = REPO_ROOT / "examples/hybrid-buffer/tools/plot_traffic_matrix_heatmaps.py"
NS = "http://sndlib.zib.de/network"


def load_module():
    spec = importlib.util.spec_from_file_location("plot_traffic_matrix_heatmaps", SCRIPT)
    module = importlib.util.module_from_spec(spec)
    assert spec.loader is not None
    spec.loader.exec_module(module)
    return module


def build_xml(node_ids: list[str], matrix: list[list[float]]) -> str:
    demands = []
    demand_id = 0
    for source, source_id in enumerate(node_ids):
        for destination, destination_id in enumerate(node_ids):
            if source == destination or matrix[source][destination] <= 0.0:
                continue
            demand_id += 1
            demands.append(
                f"""
      <demand id="d{demand_id}">
        <source>{source_id}</source>
        <target>{destination_id}</target>
        <demandValue>{matrix[source][destination] * 1000:.0f}</demandValue>
      </demand>"""
            )
    return textwrap.dedent(
        f"""\
        <?xml version="1.0" encoding="UTF-8"?>
        <network xmlns="{NS}">
          <meta><granularity>5 min</granularity></meta>
          <networkStructure><nodes>
        """
    ) + "".join(f'      <node id="{node_id}"/>\n' for node_id in node_ids) + textwrap.dedent(
        """\
          </nodes></networkStructure>
          <demands>
        """
    ) + "".join(demands) + textwrap.dedent(
        """\
          </demands>
        </network>
        """
    )


def write_converted_matrix(path: Path, matrix: list[list[float]]) -> None:
    lines = [
        f"num_ports {len(matrix)}",
        "port_rate_gbps 100",
        "num_epochs 1",
        "epoch_duration_us 1000",
        "mode group_weighted",
        "",
        "epoch 0",
    ]
    lines.extend(" ".join(str(value) for value in row) for row in matrix)
    path.write_text("\n".join(lines) + "\n", encoding="ascii")


class PlotTrafficMatrixHeatmapsTest(unittest.TestCase):
    def test_group_port_map_validation(self):
        module = load_module()
        with tempfile.TemporaryDirectory() as tmpdir:
            root = Path(tmpdir)
            valid = root / "valid.csv"
            valid.write_text(
                "logical_port,prefix,group_port_index\n"
                "2,bb,0\n"
                "0,aa,0\n"
                "1,aa,1\n",
                encoding="ascii",
            )
            self.assertEqual(
                module.read_group_port_map(valid),
                [(0, "aa", 0), (1, "aa", 1), (2, "bb", 0)],
            )
            invalid_maps = {
                "bad-header.csv": "logical_port,prefix\n0,aa\n",
                "duplicate-logical.csv": (
                    "logical_port,prefix,group_port_index\n"
                    "0,aa,0\n0,bb,0\n"
                ),
                "duplicate-pair.csv": (
                    "logical_port,prefix,group_port_index\n"
                    "0,aa,0\n1,aa,0\n"
                ),
                "non-contiguous-logical.csv": (
                    "logical_port,prefix,group_port_index\n"
                    "0,aa,0\n2,bb,0\n"
                ),
                "non-contiguous-group.csv": (
                    "logical_port,prefix,group_port_index\n"
                    "0,aa,0\n1,aa,2\n2,bb,0\n"
                ),
            }
            for name, content in invalid_maps.items():
                path = root / name
                path.write_text(content, encoding="ascii")
                with self.subTest(name=name), self.assertRaises(ValueError):
                    module.read_group_port_map(path)

    def test_aggregates_raw_and_converted_matrices_to_same_groups(self):
        module = load_module()
        node_ids = ["aa1", "aa2", "bb1"]
        raw = np.array(
            [
                [0.0, 1.0, 2.0],
                [0.0, 0.0, 3.0],
                [4.0, 0.0, 0.0],
            ]
        )
        port_map = [(0, "aa", 0), (1, "aa", 1), (2, "bb", 0)]
        raw_group = module.aggregate_raw_matrix_by_group(node_ids, raw, ["aa", "bb"])
        converted = np.array(
            [
                [0.0, 10.0, 2.0],
                [7.0, 0.0, 1.0],
                [3.0, 4.0, 0.0],
            ]
        )
        converted_group = module.aggregate_converted_matrix_by_group(
            converted, port_map, ["aa", "bb"]
        )
        self.assertEqual(raw_group.shape, (2, 2))
        self.assertEqual(converted_group.shape, (2, 2))
        np.testing.assert_allclose(raw_group, [[1.0, 5.0], [4.0, 0.0]])
        np.testing.assert_allclose(converted_group, [[17.0, 3.0], [7.0, 0.0]])
        self.assertEqual(raw_group[0, 0], 1.0)
        self.assertEqual(converted_group[0, 0], 17.0)

    def test_different_node_and_converted_port_sizes_share_group_shape(self):
        module = load_module()
        raw = np.ones((4, 4), dtype=float)
        np.fill_diagonal(raw, 0.0)
        node_ids = ["aa1", "aa2", "bb1", "bb2"]
        port_map = [(0, "aa", 0), (1, "aa", 1), (2, "bb", 0)]
        converted = np.ones((3, 3), dtype=float)
        np.fill_diagonal(converted, 0.0)
        raw_group = module.aggregate_raw_matrix_by_group(node_ids, raw, ["aa", "bb"])
        converted_group = module.aggregate_converted_matrix_by_group(
            converted, port_map, ["aa", "bb"]
        )
        self.assertEqual(raw_group.shape, converted_group.shape)
        self.assertEqual(raw_group.shape, (2, 2))

    def test_projects_raw_group_blocks_to_logical_ports_without_self_traffic(self):
        module = load_module()
        node_ids = ["aa1", "aa2", "bb1"]
        raw = np.array(
            [
                [0.0, 1.0, 2.0],
                [0.0, 0.0, 3.0],
                [4.0, 0.0, 0.0],
            ]
        )
        port_map = [(0, "aa", 0), (1, "aa", 1), (2, "bb", 0)]
        converted = np.array(
            [
                [0.0, 10.0, 2.0],
                [7.0, 0.0, 1.0],
                [3.0, 4.0, 0.0],
            ]
        )

        projected = module.project_raw_matrix_to_group_ports(node_ids, raw, port_map)

        self.assertEqual(projected.shape, converted.shape)
        np.testing.assert_allclose(
            projected,
            [
                [0.0, 0.5, 2.5],
                [0.5, 0.0, 2.5],
                [2.0, 2.0, 0.0],
            ],
        )
        np.testing.assert_allclose(np.diag(projected), np.zeros(3))
        self.assertAlmostEqual(float(projected.sum()), float(raw.sum()))
        np.testing.assert_allclose(
            module.aggregate_converted_matrix_by_group(projected, port_map),
            module.aggregate_raw_matrix_by_group(node_ids, raw, ["aa", "bb"]),
        )

    def test_group_map_main_projects_raw_and_keeps_converted_logical_ports(self):
        module = load_module()
        node_ids = ["aa1", "aa2", "bb1"]
        raw = [[0.0, 1.0, 2.0], [0.0, 0.0, 3.0], [4.0, 0.0, 0.0]]
        converted = [[0.0, 1.0, 2.0], [3.0, 0.0, 4.0], [5.0, 6.0, 0.0]]
        port_map = [(0, "aa", 0), (1, "aa", 1), (2, "bb", 0)]
        with tempfile.TemporaryDirectory() as tmpdir:
            root = Path(tmpdir)
            input_dir = root / "input"
            matrix_dir = root / "matrix"
            output_dir = root / "output"
            input_dir.mkdir()
            matrix_dir.mkdir()
            (input_dir / "raw0.xml").write_text(build_xml(node_ids, raw), encoding="utf-8")
            (matrix_dir / "group-port-map.csv").write_text(
                "logical_port,prefix,group_port_index\n0,aa,0\n1,aa,1\n2,bb,0\n",
                encoding="ascii",
            )
            write_converted_matrix(matrix_dir / "epoch-000-raw0.txt", converted)
            selection = root / "selection.txt"
            selection.write_text("epoch-000-raw0.txt\n", encoding="ascii")
            captured = []

            def capture(
                raw_matrix,
                converted_matrix,
                output_path,
                title,
                converted_label,
                raw_label,
                entity,
                prefixes,
            ):
                captured.append(
                    (raw_matrix.copy(), converted_matrix.copy(), entity, prefixes)
                )

            with patch(
                "sys.argv",
                [
                    str(SCRIPT),
                    "--input-dir",
                    str(input_dir),
                    "--matrix-dir",
                    str(matrix_dir),
                    "--selection-file",
                    str(selection),
                    "--output-dir",
                    str(output_dir),
                    "--mode",
                    "group_weighted",
                ],
            ), patch.object(module, "plot_pair", side_effect=capture):
                self.assertEqual(module.main(), 0)

            self.assertEqual(len(captured), 1)
            projected, seen_converted, entity, prefixes = captured[0]
            expected_projected = module.project_raw_matrix_to_group_ports(
                node_ids, np.array(raw) * 1000.0, port_map
            )
            self.assertEqual(projected.shape, (3, 3))
            np.testing.assert_allclose(projected, expected_projected)
            np.testing.assert_allclose(seen_converted, converted)
            self.assertEqual(entity, "port")
            self.assertIsNone(prefixes)

    def test_plot_pair_group_entity_writes_png_with_prefix_ticks(self):
        module = load_module()
        with tempfile.TemporaryDirectory() as tmpdir:
            output = Path(tmpdir) / "groups.png"
            module.plot_pair(
                np.array([[1.0, 2.0], [3.0, 0.0]]),
                np.array([[0.0, 4.0], [1.0, 0.0]]),
                output,
                "group test",
                "Converted",
                entity="group",
                prefixes=["aa", "bb"],
            )
            self.assertTrue(output.is_file())
            self.assertGreater(output.stat().st_size, 0)

    def test_cli_group_map_png_smoke_and_rejects_coexisting_legacy_map(self):
        node_ids = ["aa1", "aa2", "bb1"]
        raw = [[0.0, 1.0, 2.0], [0.0, 0.0, 3.0], [4.0, 0.0, 0.0]]
        with tempfile.TemporaryDirectory() as tmpdir:
            root = Path(tmpdir)
            input_dir = root / "input"
            matrix_dir = root / "matrix"
            output_dir = root / "output"
            input_dir.mkdir()
            matrix_dir.mkdir()
            (input_dir / "raw0.xml").write_text(build_xml(node_ids, raw), encoding="utf-8")
            (matrix_dir / "group-port-map.csv").write_text(
                "logical_port,prefix,group_port_index\n0,aa,0\n1,aa,1\n2,bb,0\n",
                encoding="ascii",
            )
            write_converted_matrix(
                matrix_dir / "epoch-000-raw0.txt",
                [[0.0, 1.0, 2.0], [3.0, 0.0, 4.0], [5.0, 6.0, 0.0]],
            )
            selection = root / "selection.txt"
            selection.write_text("epoch-000-raw0.txt\n", encoding="ascii")
            subprocess.run(
                [
                    "python3", str(SCRIPT),
                    "--input-dir", str(input_dir),
                    "--matrix-dir", str(matrix_dir),
                    "--selection-file", str(selection),
                    "--output-dir", str(output_dir),
                    "--mode", "group_weighted",
                ],
                check=True,
                capture_output=True,
                text=True,
            )
            png = output_dir / "epoch-000-raw0-raw-vs-fitted.png"
            self.assertTrue(png.is_file())
            self.assertGreater(png.stat().st_size, 0)

            (matrix_dir / "expanded-port-map.csv").write_text(
                "logical_port,host_id,weight\n0,aa1,1\n", encoding="ascii"
            )
            failed = subprocess.run(
                [
                    "python3", str(SCRIPT),
                    "--input-dir", str(input_dir),
                    "--matrix-dir", str(matrix_dir),
                    "--selection-file", str(selection),
                    "--output-dir", str(output_dir),
                ],
                check=False,
                capture_output=True,
                text=True,
            )
            self.assertNotEqual(failed.returncode, 0)
            self.assertIn("cannot coexist", failed.stderr)

    def test_cli_aggregate_epoch_count_uses_source_stem_and_sums_consecutive_xml(self):
        module = load_module()
        node_ids = ["aa1", "bb1"]
        first = [[0.0, 1.0], [0.0, 0.0]]
        second = [[0.0, 0.0], [2.0, 0.0]]
        with tempfile.TemporaryDirectory() as tmpdir:
            root = Path(tmpdir)
            input_dir = root / "input"
            matrix_dir = root / "matrix"
            output_dir = root / "output"
            input_dir.mkdir()
            matrix_dir.mkdir()
            (input_dir / "sourceA.xml").write_text(build_xml(node_ids, first), encoding="utf-8")
            (input_dir / "sourceB.xml").write_text(build_xml(node_ids, second), encoding="utf-8")
            write_converted_matrix(
                matrix_dir / "epoch-007-sourceA.txt", [[0.0, 1.0], [1.0, 0.0]]
            )
            selection = root / "selection.txt"
            selection.write_text("epoch-007-sourceA.txt\n", encoding="ascii")
            captured = []

            def capture(raw, converted, output_path, title, converted_label, raw_label, *args):
                captured.append((raw.copy(), converted.copy(), output_path, title))

            with patch("sys.argv", [
                str(SCRIPT),
                "--input-dir", str(input_dir),
                "--matrix-dir", str(matrix_dir),
                "--selection-file", str(selection),
                "--output-dir", str(output_dir),
                "--aggregate-epoch-count", "2",
            ]), patch.object(module, "plot_pair", side_effect=capture):
                self.assertEqual(module.main(), 0)

            self.assertEqual(len(captured), 1)
            np.testing.assert_allclose(captured[0][0], [[0.0, 1000.0], [2000.0, 0.0]])
            self.assertEqual(captured[0][2].name, "epoch-007-sourceA-raw-vs-fitted.png")


if __name__ == "__main__":
    unittest.main()
