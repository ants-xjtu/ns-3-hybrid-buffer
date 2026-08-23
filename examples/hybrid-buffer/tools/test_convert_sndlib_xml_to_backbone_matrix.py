#!/usr/bin/env python3

import subprocess
import importlib.util
import re
import tempfile
import textwrap
import unittest
from pathlib import Path


REPO_ROOT = Path(__file__).resolve().parents[3]
SCRIPT = REPO_ROOT / "examples/hybrid-buffer/tools/convert-sndlib-xml-to-backbone-matrix.py"
HEATMAP_SCRIPT = REPO_ROOT / "examples/hybrid-buffer/tools/plot_traffic_matrix_heatmaps.py"
NS = "http://sndlib.zib.de/network"


def read_first_epoch_matrix(path: Path) -> list[list[float]]:
    lines = [line.strip() for line in path.read_text(encoding="ascii").splitlines() if line.strip()]
    epoch_index = lines.index("epoch 0")
    num_ports = int(next(line.split()[1] for line in lines if line.startswith("num_ports ")))
    return [
        [float(value) for value in lines[epoch_index + 1 + row].split()]
        for row in range(num_ports)
    ]


def only_output_matrix(output_dir: Path) -> Path:
    paths = sorted(output_dir.glob("epoch-*.txt"))
    if len(paths) != 1:
        raise AssertionError(f"expected one converted matrix in {output_dir}, found {paths}")
    return paths[0]


def build_xml(node_ids: list[str], matrix: list[list[float]]) -> str:
    demands = []
    demand_id = 0
    for src_index, src_id in enumerate(node_ids):
        for dst_index, dst_id in enumerate(node_ids):
            if src_index == dst_index:
                continue
            value_gbps = matrix[src_index][dst_index]
            if value_gbps <= 0.0:
                continue
            demand_id += 1
            demands.append(
                f"""
      <demand id="d{demand_id}">
        <source>{src_id}</source>
        <target>{dst_id}</target>
        <demandValue>{value_gbps * 1000:.0f}</demandValue>
      </demand>"""
            )

    return textwrap.dedent(
        f"""\
        <?xml version="1.0" encoding="UTF-8"?>
        <network xmlns="{NS}">
          <meta>
            <granularity>5 min</granularity>
          </meta>
          <networkStructure>
            <nodes>
        """
    ) + "".join(f'      <node id="{node_id}"/>\n' for node_id in node_ids) + textwrap.dedent(
        """\
            </nodes>
          </networkStructure>
          <demands>
        """
    ) + "".join(demands) + textwrap.dedent(
        """\
          </demands>
        </network>
        """
    )


def load_converter_module():
    spec = importlib.util.spec_from_file_location(
        "convert_sndlib_xml_to_backbone_matrix", SCRIPT
    )
    module = importlib.util.module_from_spec(spec)
    assert spec.loader is not None
    spec.loader.exec_module(module)
    return module


class ConvertSndlibXmlToBackboneMatrixTest(unittest.TestCase):
    def test_parses_hour_granularity(self):
        spec = importlib.util.spec_from_file_location("convert_sndlib_xml_to_backbone_matrix", SCRIPT)
        module = importlib.util.module_from_spec(spec)
        assert spec.loader is not None
        spec.loader.exec_module(module)

        self.assertEqual(module.parse_granularity_us("1h"), 3_600_000_000)
        self.assertEqual(module.parse_granularity_us("2 hours"), 7_200_000_000)

    def test_filters_hosts_by_node_id_regex(self):
        spec = importlib.util.spec_from_file_location("convert_sndlib_xml_to_backbone_matrix", SCRIPT)
        module = importlib.util.module_from_spec(spec)
        assert spec.loader is not None
        spec.loader.exec_module(module)
        node_ids = ["router", "host1", "host2"]
        matrix = [
            [0.0, 3.0, 4.0],
            [5.0, 0.0, 6.0],
            [7.0, 8.0, 0.0],
        ]

        with tempfile.TemporaryDirectory() as tmpdir:
            xml_path = Path(tmpdir) / "epoch.xml"
            xml_path.write_text(build_xml(node_ids, matrix), encoding="utf-8")
            filtered_ids, _, filtered_matrix = module.load_xml_matrix(
                xml_path, re.compile(r".*[0-9]+")
            )

        self.assertEqual(filtered_ids, ["host1", "host2"])
        self.assertEqual(filtered_matrix, [[0.0, 6.0], [8.0, 0.0]])

    def test_accepts_epochs_with_different_node_declaration_orders(self):
        first_ids = ["host1", "host2", "host3"]
        first_matrix = [[0.0, 1.0, 2.0], [3.0, 0.0, 4.0], [5.0, 6.0, 0.0]]
        second_ids = ["host3", "host1", "host2"]
        second_matrix = [[0.0, 5.0, 6.0], [2.0, 0.0, 1.0], [4.0, 3.0, 0.0]]

        with tempfile.TemporaryDirectory() as tmpdir:
            root = Path(tmpdir)
            input_dir = root / "input"
            output_dir = root / "output"
            input_dir.mkdir()
            (input_dir / "epoch-000.xml").write_text(
                build_xml(first_ids, first_matrix), encoding="utf-8"
            )
            (input_dir / "epoch-001.xml").write_text(
                build_xml(second_ids, second_matrix), encoding="utf-8"
            )

            subprocess.run(
                [
                    "python3",
                    str(SCRIPT),
                    "--input-dir",
                    str(input_dir),
                    "--output-dir",
                    str(output_dir),
                    "--epochs-per-output",
                    "2",
                    "--mode",
                    "feasible",
                    "--port-rate-gbps",
                    "100",
                ],
                capture_output=True,
                text=True,
                check=True,
            )

            output_text = (only_output_matrix(output_dir)).read_text(encoding="ascii")

        self.assertIn("num_epochs 2", output_text)
        self.assertIn("epoch 1\n0 1 2\n3 0 4\n5 6 0", output_text)


    def test_sums_consecutive_epochs_without_extending_duration(self):
        node_ids = ["n0", "n1"]
        matrices = [
            [[0.0, 2.0], [4.0, 0.0]],
            [[0.0, 6.0], [8.0, 0.0]],
            [[0.0, 10.0], [12.0, 0.0]],
        ]

        with tempfile.TemporaryDirectory() as tmpdir:
            root = Path(tmpdir)
            input_dir = root / "input"
            output_dir = root / "output"
            input_dir.mkdir()
            for index, matrix in enumerate(matrices):
                (input_dir / f"epoch-{index:03d}.xml").write_text(
                    build_xml(node_ids, matrix), encoding="utf-8"
                )

            subprocess.run(
                [
                    "python3",
                    str(SCRIPT),
                    "--input-dir",
                    str(input_dir),
                    "--output-dir",
                    str(output_dir),
                    "--epochs-per-output",
                    "1",
                    "--aggregate-epochs",
                    "--aggregate-epoch-count",
                    "2",
                    "--epoch-duration-us",
                    "10",
                    "--mode",
                    "feasible",
                    "--port-rate-gbps",
                    "100",
                ],
                capture_output=True,
                text=True,
                check=True,
            )

            outputs = sorted(output_dir.glob("epoch-*.txt"))
            self.assertEqual(len(outputs), 2)
            first = outputs[0].read_text(encoding="ascii")
            second = outputs[1].read_text(encoding="ascii")

        self.assertIn("num_epochs 1", first)
        self.assertIn("epoch_duration_us 10", first)
        self.assertIn("epoch 0\n0 8\n12 0", first)
        self.assertIn("epoch_duration_us 10", second)
        self.assertIn("epoch 0\n0 10\n12 0", second)

    def test_uses_only_preselected_xml_files_in_manifest_order(self):
        node_ids = ["n0", "n1"]
        first_matrix = [[0.0, 1.0], [2.0, 0.0]]
        second_matrix = [[0.0, 3.0], [4.0, 0.0]]

        with tempfile.TemporaryDirectory() as tmpdir:
            root = Path(tmpdir)
            input_dir = root / "input"
            output_dir = root / "output"
            manifest = root / "selected-xml.txt"
            input_dir.mkdir()
            (input_dir / "epoch-000.xml").write_text(build_xml(node_ids, first_matrix), encoding="utf-8")
            (input_dir / "epoch-001.xml").write_text(build_xml(node_ids, second_matrix), encoding="utf-8")
            (input_dir / "epoch-002.xml").write_text(build_xml(node_ids, first_matrix), encoding="utf-8")
            manifest.write_text(
                f"{(input_dir / 'epoch-001.xml').resolve()}\n"
                f"{(input_dir / 'epoch-000.xml').resolve()}\n",
                encoding="utf-8",
            )

            result = subprocess.run(
                [
                    "python3",
                    str(SCRIPT),
                    "--input-dir",
                    str(input_dir),
                    "--input-file-list",
                    str(manifest),
                    "--output-dir",
                    str(output_dir),
                    "--epochs-per-output",
                    "2",
                    "--mode",
                    "feasible",
                    "--port-rate-gbps",
                    "100",
                ],
                capture_output=True,
                text=True,
                check=True,
            )

            output_text = (only_output_matrix(output_dir)).read_text(encoding="ascii")

        self.assertIn("num_xml_epochs=2", result.stdout)
        self.assertIn("epoch 0\n0 3\n4 0", output_text)
        self.assertIn("epoch 1\n0 1\n2 0", output_text)

    def test_input_file_list_resolves_relative_xml_path_from_current_working_directory(self):
        node_ids = ["n0", "n1"]
        matrix = [[0.0, 1.0], [2.0, 0.0]]

        with tempfile.TemporaryDirectory() as tmpdir:
            root = Path(tmpdir)
            input_dir = root / "input"
            output_dir = root / "output"
            manifest = root / "selected-xml.txt"
            input_dir.mkdir()
            (input_dir / "epoch-000.xml").write_text(
                build_xml(node_ids, matrix), encoding="utf-8"
            )
            manifest.write_text("epoch-000.xml\n", encoding="utf-8")

            result = subprocess.run(
                [
                    "python3",
                    str(SCRIPT),
                    "--input-dir",
                    str(input_dir),
                    "--input-file-list",
                    str(manifest),
                    "--output-dir",
                    str(output_dir),
                    "--mode",
                    "feasible",
                    "--port-rate-gbps",
                    "100",
                ],
                cwd=input_dir,
                capture_output=True,
                text=True,
                check=True,
            )

            output_text = only_output_matrix(output_dir).read_text(encoding="ascii")

        self.assertIn("num_xml_epochs=1", result.stdout)
        self.assertIn("epoch 0\n0 1\n2 0", output_text)

    def test_filters_epochs_by_oversubscribed_receiver_count_and_topk(self):
        node_ids = [f"n{i}" for i in range(11)]

        keep_matrix = [[0.0 for _ in node_ids] for _ in node_ids]
        for src in range(5):
            for dst in range(6, 11):
                keep_matrix[src][dst] = 20.0
        for dst in range(6, 11):
            keep_matrix[5][dst] = 10.0

        drop_matrix = [[0.0 for _ in node_ids] for _ in node_ids]
        for src in range(5):
            for dst in range(6, 11):
                drop_matrix[src][dst] = 20.0
        for dst in range(6, 10):
            drop_matrix[5][dst] = 10.0

        with tempfile.TemporaryDirectory() as tmpdir:
            tmp_path = Path(tmpdir)
            input_dir = tmp_path / "input"
            output_dir = tmp_path / "output"
            input_dir.mkdir()

            (input_dir / "epoch-000.xml").write_text(build_xml(node_ids, keep_matrix), encoding="utf-8")
            (input_dir / "epoch-001.xml").write_text(build_xml(node_ids, drop_matrix), encoding="utf-8")

            result = subprocess.run(
                [
                    "python3",
                    str(SCRIPT),
                    "--input-dir",
                    str(input_dir),
                    "--output-dir",
                    str(output_dir),
                    "--epochs-per-output",
                    "10",
                    "--mode",
                    "oversubscribed_dst",
                    "--port-rate-gbps",
                    "100",
                    "--min-oversubscribed-receivers",
                    "5",
                    "--min-topk-oversubscribed",
                    "5:5",
                ],
                capture_output=True,
                text=True,
                check=True,
            )

            output_text = (only_output_matrix(output_dir)).read_text(encoding="ascii")
            self.assertIn("num_epochs 10", output_text)
            self.assertIn("kept_epochs=1/2", result.stdout)
            self.assertIn("filtered_epochs=1", result.stdout)
            self.assertIn("epoch 0", output_text)
            self.assertEqual(output_text.count("20 20 20 20 20"), 5)
            self.assertEqual(output_text.count("10 10 10 10 10"), 1)
            self.assertNotIn("10 10 10 10 0", output_text)

    def test_balanced_incast_uses_destination_weights_with_uniform_source_load(self):
        node_ids = ["n0", "n1", "n2", "n3"]
        matrix = [
            [0.0, 10.0, 10.0, 20.0],
            [0.0, 0.0, 10.0, 0.0],
            [0.0, 20.0, 0.0, 0.0],
            [0.0, 30.0, 0.0, 0.0],
        ]

        with tempfile.TemporaryDirectory() as tmpdir:
            tmp_path = Path(tmpdir)
            input_dir = tmp_path / "input"
            output_dir = tmp_path / "output"
            input_dir.mkdir()
            (input_dir / "epoch-000.xml").write_text(
                build_xml(node_ids, matrix),
                encoding="utf-8",
            )

            subprocess.run(
                [
                    "python3",
                    str(SCRIPT),
                    "--input-dir",
                    str(input_dir),
                    "--output-dir",
                    str(output_dir),
                    "--epochs-per-output",
                    "1",
                    "--mode",
                    "balanced_incast",
                    "--port-rate-gbps",
                    "100",
                    "--target-switch-load",
                    "0.5",
                ],
                capture_output=True,
                text=True,
                check=True,
            )

            output_text = (only_output_matrix(output_dir)).read_text(encoding="ascii")
            self.assertIn("mode balanced_incast", output_text)
            balanced = read_first_epoch_matrix(only_output_matrix(output_dir))

            for row_index, row in enumerate(balanced):
                self.assertAlmostEqual(row[row_index], 0.0)
                self.assertAlmostEqual(sum(row), 50.0)

            column_sums = [sum(row[col] for row in balanced) for col in range(4)]
            self.assertAlmostEqual(column_sums[0], 0.0)
            self.assertAlmostEqual(column_sums[1], 105.0)
            self.assertAlmostEqual(column_sums[2], 47.5)
            self.assertAlmostEqual(column_sums[3], 47.5)

    def test_balanced_incast_falls_back_when_only_self_destination_has_weight(self):
        node_ids = ["n0", "n1", "n2"]
        matrix = [[0.0, 0.0, 0.0], [20.0, 0.0, 0.0], [0.0, 0.0, 0.0]]

        with tempfile.TemporaryDirectory() as tmpdir:
            tmp_path = Path(tmpdir)
            input_dir = tmp_path / "input"
            output_dir = tmp_path / "output"
            input_dir.mkdir()
            (input_dir / "epoch-000.xml").write_text(
                build_xml(node_ids, matrix),
                encoding="utf-8",
            )

            subprocess.run(
                [
                    "python3",
                    str(SCRIPT),
                    "--input-dir",
                    str(input_dir),
                    "--output-dir",
                    str(output_dir),
                    "--epochs-per-output",
                    "1",
                    "--mode",
                    "balanced_incast",
                    "--port-rate-gbps",
                    "100",
                    "--target-switch-load",
                    "0.5",
                ],
                capture_output=True,
                text=True,
                check=True,
            )

            balanced = read_first_epoch_matrix(only_output_matrix(output_dir))
            for row_index, row in enumerate(balanced):
                self.assertAlmostEqual(row[row_index], 0.0)
                self.assertAlmostEqual(sum(row), 50.0)
            self.assertAlmostEqual(balanced[0][1], 25.0)
            self.assertAlmostEqual(balanced[0][2], 25.0)

    def test_zipf_incast_ranks_each_source_demands_and_preserves_source_load(self):
        node_ids = ["n0", "n1", "n2", "n3"]
        matrix = [
            [0.0, 1.0, 5.0, 20.0],
            [20.0, 0.0, 5.0, 1.0],
            [2.0, 0.0, 0.0, 20.0],
            [1.0, 20.0, 5.0, 0.0],
        ]

        with tempfile.TemporaryDirectory() as tmpdir:
            tmp_path = Path(tmpdir)
            input_dir = tmp_path / "input"
            output_dir = tmp_path / "output"
            input_dir.mkdir()
            (input_dir / "epoch-000.xml").write_text(
                build_xml(node_ids, matrix),
                encoding="utf-8",
            )

            result = subprocess.run(
                [
                    "python3",
                    str(SCRIPT),
                    "--input-dir",
                    str(input_dir),
                    "--output-dir",
                    str(output_dir),
                    "--epochs-per-output",
                    "1",
                    "--mode",
                    "zipf_incast",
                    "--port-rate-gbps",
                    "100",
                    "--target-switch-load",
                    "0.5",
                ],
                capture_output=True,
                text=True,
                check=True,
            )

            output_text = (only_output_matrix(output_dir)).read_text(encoding="ascii")
            self.assertIn("mode zipf_incast", output_text)
            self.assertIn("zipf_alpha=0.8", result.stdout)
            balanced = read_first_epoch_matrix(only_output_matrix(output_dir))

            for row_index, row in enumerate(balanced):
                self.assertAlmostEqual(row[row_index], 0.0)
                self.assertAlmostEqual(sum(row), 50.0, places=6)

            weights = [1.0 / (rank**0.8) for rank in range(1, 4)]
            expected = [50.0 * weight / sum(weights) for weight in weights]

            # Each source uses its own SNDlib-demand rank. For example, n1's
            # hottest destination is n0 while n0's hottest is n3.
            self.assertAlmostEqual(balanced[0][3], expected[0], places=6)
            self.assertAlmostEqual(balanced[0][2], expected[1], places=6)
            self.assertAlmostEqual(balanced[0][1], expected[2], places=6)
            self.assertAlmostEqual(balanced[1][0], expected[0], places=6)
            self.assertAlmostEqual(balanced[1][2], expected[1], places=6)
            self.assertAlmostEqual(balanced[1][3], expected[2], places=6)

            # n2's zero-demand destination follows its two explicit demands, but
            # still receives the coldest Zipf share so n2 reaches the target load.
            self.assertAlmostEqual(balanced[2][3], expected[0], places=6)
            self.assertAlmostEqual(balanced[2][0], expected[1], places=6)
            self.assertAlmostEqual(balanced[2][1], expected[2], places=6)

    def test_demand_weighted_preserves_each_source_demand_proportions_and_load(self):
        node_ids = ["n0", "n1", "n2", "n3"]
        matrix = [
            [0.0, 1.0, 5.0, 20.0],
            [20.0, 0.0, 5.0, 1.0],
            [0.0, 0.0, 0.0, 0.0],
            [1.0, 20.0, 5.0, 0.0],
        ]
        with tempfile.TemporaryDirectory() as tmpdir:
            tmp_path = Path(tmpdir)
            input_dir = tmp_path / "input"
            output_dir = tmp_path / "output"
            input_dir.mkdir()
            (input_dir / "epoch-000.xml").write_text(build_xml(node_ids, matrix), encoding="utf-8")
            subprocess.run(
                ["python3", str(SCRIPT), "--input-dir", str(input_dir), "--output-dir", str(output_dir),
                 "--epochs-per-output", "1", "--mode", "demand_weighted", "--port-rate-gbps", "100",
                 "--target-switch-load", "0.5"],
                capture_output=True, text=True, check=True,
            )
            balanced = read_first_epoch_matrix(only_output_matrix(output_dir))
            for row_index, row in enumerate(balanced):
                self.assertAlmostEqual(row[row_index], 0.0)
                self.assertAlmostEqual(sum(row), 50.0, places=6)
            self.assertAlmostEqual(balanced[0][1], 50.0 / 26.0, places=6)
            self.assertAlmostEqual(balanced[0][2], 250.0 / 26.0, places=6)
            self.assertAlmostEqual(balanced[0][3], 1000.0 / 26.0, places=6)
            self.assertAlmostEqual(balanced[2][0], 50.0 / 3.0, places=6)
            self.assertAlmostEqual(balanced[2][1], 50.0 / 3.0, places=6)
            self.assertAlmostEqual(balanced[2][3], 50.0 / 3.0, places=6)

    def test_demand_weighted_blends_raw_and_uniform_weights(self):
        node_ids = ["n0", "n1", "n2", "n3"]
        matrix = [[0.0, 1.0, 5.0, 20.0], [20.0, 0.0, 5.0, 1.0], [0.0, 0.0, 0.0, 0.0], [1.0, 20.0, 5.0, 0.0]]
        with tempfile.TemporaryDirectory() as tmpdir:
            root = Path(tmpdir); input_dir = root / "input"; output_dir = root / "output"; input_dir.mkdir()
            (input_dir / "epoch-000.xml").write_text(build_xml(node_ids, matrix), encoding="utf-8")
            subprocess.run(["python3", str(SCRIPT), "--input-dir", str(input_dir), "--output-dir", str(output_dir), "--epochs-per-output", "1", "--mode", "demand_weighted", "--port-rate-gbps", "100", "--target-switch-load", "0.5", "--uniform-mix", "0.5"], capture_output=True, text=True, check=True)
            balanced = read_first_epoch_matrix(only_output_matrix(output_dir))
            self.assertAlmostEqual(sum(balanced[0]), 50.0, places=6)
            self.assertAlmostEqual(balanced[0][1], 50.0 * (0.5 / 26.0 + 1.0 / 6.0), places=6)
            self.assertAlmostEqual(balanced[0][2], 50.0 * (2.5 / 26.0 + 1.0 / 6.0), places=6)
            self.assertAlmostEqual(balanced[0][3], 50.0 * (10.0 / 26.0 + 1.0 / 6.0), places=6)

    def test_demand_fitted_matches_source_budgets_and_destination_demand_shares(self):
        node_ids = ["n0", "n1", "n2", "n3"]
        matrix = [
            [0.0, 1.0, 5.0, 20.0],
            [20.0, 0.0, 5.0, 1.0],
            [0.0, 0.0, 0.0, 0.0],
            [1.0, 20.0, 5.0, 0.0],
        ]
        with tempfile.TemporaryDirectory() as tmpdir:
            root = Path(tmpdir)
            input_dir = root / "input"
            output_dir = root / "output"
            input_dir.mkdir()
            (input_dir / "epoch-000.xml").write_text(build_xml(node_ids, matrix), encoding="utf-8")
            subprocess.run(
                [
                    "python3",
                    str(SCRIPT),
                    "--input-dir",
                    str(input_dir),
                    "--output-dir",
                    str(output_dir),
                    "--epochs-per-output",
                    "1",
                    "--mode",
                    "demand_fitted",
                    "--port-rate-gbps",
                    "100",
                    "--target-switch-load",
                    "0.5",
                ],
                capture_output=True,
                text=True,
                check=True,
            )
            fitted = read_first_epoch_matrix(only_output_matrix(output_dir))
            for index, row in enumerate(fitted):
                self.assertAlmostEqual(row[index], 0.0)
                self.assertAlmostEqual(sum(row), 50.0, places=6)

            raw_column_totals = [21.0, 21.0, 15.0, 21.0]
            for dst, raw_total in enumerate(raw_column_totals):
                self.assertAlmostEqual(
                    sum(fitted[src][dst] for src in range(4)),
                    200.0 * raw_total / 78.0,
                    places=6,
                )

    def test_demand_fitted_destination_uniform_mix_smooths_destination_targets(self):
        node_ids = ["n0", "n1", "n2", "n3"]
        matrix = [
            [0.0, 1.0, 5.0, 20.0],
            [20.0, 0.0, 5.0, 1.0],
            [0.0, 0.0, 0.0, 0.0],
            [1.0, 20.0, 5.0, 0.0],
        ]
        with tempfile.TemporaryDirectory() as tmpdir:
            root = Path(tmpdir)
            input_dir = root / "input"
            output_dir = root / "output"
            input_dir.mkdir()
            (input_dir / "epoch-000.xml").write_text(build_xml(node_ids, matrix), encoding="utf-8")
            subprocess.run(
                [
                    "python3",
                    str(SCRIPT),
                    "--input-dir",
                    str(input_dir),
                    "--output-dir",
                    str(output_dir),
                    "--epochs-per-output",
                    "1",
                    "--mode",
                    "demand_fitted",
                    "--port-rate-gbps",
                    "100",
                    "--target-switch-load",
                    "0.5",
                    "--destination-uniform-mix",
                    "0.5",
                ],
                capture_output=True,
                text=True,
                check=True,
            )
            fitted = read_first_epoch_matrix(only_output_matrix(output_dir))
            raw_column_totals = [21.0, 21.0, 15.0, 21.0]
            for dst, raw_total in enumerate(raw_column_totals):
                raw_target = 200.0 * raw_total / 78.0
                self.assertAlmostEqual(
                    sum(fitted[src][dst] for src in range(4)),
                    0.5 * raw_target + 0.5 * 50.0,
                    places=6,
                )

    def test_balanced_incast_requires_target_switch_load(self):
        node_ids = ["n0", "n1"]
        matrix = [[0.0, 10.0], [5.0, 0.0]]

        with tempfile.TemporaryDirectory() as tmpdir:
            tmp_path = Path(tmpdir)
            input_dir = tmp_path / "input"
            output_dir = tmp_path / "output"
            input_dir.mkdir()
            (input_dir / "epoch-000.xml").write_text(
                build_xml(node_ids, matrix),
                encoding="utf-8",
            )

            result = subprocess.run(
                [
                    "python3",
                    str(SCRIPT),
                    "--input-dir",
                    str(input_dir),
                    "--output-dir",
                    str(output_dir),
                    "--mode",
                    "balanced_incast",
                ],
                capture_output=True,
                text=True,
                check=False,
            )

            self.assertNotEqual(result.returncode, 0)
            self.assertIn("requires --target-switch-load", result.stderr)

    def test_rejects_invalid_split_alpha(self):
        for value in ("0", "0.49", "1.01", "-0.1", "nan", "inf"):
            with self.subTest(value=value):
                result = subprocess.run(
                    [
                        "python3",
                        str(SCRIPT),
                        "--input-dir",
                        str(REPO_ROOT),
                        "--epochs-per-output",
                        "1",
                        "--split-alpha",
                        value,
                    ],
                    capture_output=True,
                    text=True,
                    check=False,
                )
                self.assertNotEqual(result.returncode, 0)
                self.assertIn(
                    "--split-alpha must be a finite value in [0.5, 1]",
                    result.stderr,
                )

    def test_rejects_invalid_split_selection(self):
        result = subprocess.run(
            [
                "python3",
                str(SCRIPT),
                "--input-dir",
                str(REPO_ROOT),
                "--epochs-per-output",
                "1",
                "--split-selection",
                "outgoing",
            ],
            capture_output=True,
            text=True,
            check=False,
        )

        self.assertNotEqual(result.returncode, 0)
        self.assertIn("invalid choice: 'outgoing'", result.stderr)

    def test_splits_hottest_node_row_and_column(self):
        spec = importlib.util.spec_from_file_location(
            "convert_sndlib_xml_to_backbone_matrix", SCRIPT
        )
        module = importlib.util.module_from_spec(spec)
        assert spec.loader is not None
        spec.loader.exec_module(module)

        node_ids = ["a", "b", "c"]
        matrix = [
            [0.0, 100.0, 100.0],
            [10.0, 0.0, 0.0],
            [10.0, 0.0, 0.0],
        ]
        port_map, expanded_matrices = module.expand_nodes_by_recursive_splitting(node_ids, [matrix], 4)
        expanded = expanded_matrices[0]

        self.assertEqual([entry["host_id"] for entry in port_map], ["a", "b", "c", "a"])
        self.assertEqual(
            [entry["parent_logical_port"] for entry in port_map], [-1, -1, -1, 0]
        )
        self.assertEqual([entry["split_step"] for entry in port_map], [-1, -1, -1, 0])
        self.assertEqual([entry["split_depth"] for entry in port_map], [1, 0, 0, 1])
        for actual, expected in zip(
            [entry["weight"] for entry in port_map], [0.8, 1.0, 1.0, 0.2]
        ):
            self.assertAlmostEqual(actual, expected)
        self.assertAlmostEqual(sum(sum(row) for row in expanded), 220.0)
        self.assertTrue(all(expanded[index][index] == 0.0 for index in range(4)))
        self.assertAlmostEqual(expanded[0][1], 80.0)
        self.assertAlmostEqual(expanded[3][1], 20.0)
        self.assertAlmostEqual(expanded[1][0], 8.0)
        self.assertAlmostEqual(expanded[1][3], 2.0)

    def test_receive_selection_splits_largest_receiver_instead_of_hottest_node(self):
        spec = importlib.util.spec_from_file_location(
            "convert_sndlib_xml_to_backbone_matrix", SCRIPT
        )
        module = importlib.util.module_from_spec(spec)
        assert spec.loader is not None
        spec.loader.exec_module(module)

        node_ids = ["a", "b", "c"]
        matrix = [
            [0.0, 100.0, 100.0],
            [10.0, 0.0, 0.0],
            [10.0, 0.0, 0.0],
        ]
        heat_map, _ = module.expand_nodes_by_recursive_splitting(
            node_ids,
            [matrix],
            4,
            split_selection="heat",
        )
        receive_map, receive_matrices = module.expand_nodes_by_recursive_splitting(
            node_ids,
            [matrix],
            4,
            split_selection="receive",
        )
        expanded = receive_matrices[0]

        self.assertEqual(heat_map[3]["parent_logical_port"], 0)
        self.assertEqual(receive_map[3]["parent_logical_port"], 1)
        self.assertEqual([entry["host_id"] for entry in receive_map], ["a", "b", "c", "b"])
        self.assertAlmostEqual(expanded[0][1], 80.0)
        self.assertAlmostEqual(expanded[0][3], 20.0)
        self.assertAlmostEqual(expanded[1][0], 8.0)
        self.assertAlmostEqual(expanded[3][0], 2.0)
        self.assertAlmostEqual(sum(sum(row) for row in expanded), 220.0)

    def test_finishes_shallowest_split_level_before_splitting_child(self):
        spec = importlib.util.spec_from_file_location(
            "convert_sndlib_xml_to_backbone_matrix", SCRIPT
        )
        module = importlib.util.module_from_spec(spec)
        assert spec.loader is not None
        spec.loader.exec_module(module)

        node_ids = ["a", "b", "c"]
        matrix = [
            [0.0, 100.0, 100.0],
            [10.0, 0.0, 0.0],
            [10.0, 0.0, 0.0],
        ]
        port_map, expanded_matrices = module.expand_nodes_by_recursive_splitting(node_ids, [matrix], 5)
        expanded = expanded_matrices[0]

        self.assertEqual(
            [entry["host_id"] for entry in port_map],
            ["a", "b", "c", "a", "b"],
        )
        self.assertEqual(
            [entry["parent_logical_port"] for entry in port_map],
            [-1, -1, -1, 0, 1],
        )
        self.assertEqual(
            [entry["split_depth"] for entry in port_map],
            [1, 1, 0, 1, 1],
        )
        for actual, expected in zip(
            [entry["weight"] for entry in port_map],
            [0.8, 0.8, 1.0, 0.2, 0.2],
        ):
            self.assertAlmostEqual(actual, expected)

        self.assertAlmostEqual(expanded[0][1], 64.0)
        self.assertAlmostEqual(expanded[0][4], 16.0)
        self.assertAlmostEqual(expanded[3][1], 16.0)
        self.assertAlmostEqual(expanded[3][4], 4.0)
        self.assertAlmostEqual(expanded[1][0], 6.4)
        self.assertAlmostEqual(expanded[1][3], 1.6)
        self.assertAlmostEqual(expanded[4][0], 1.6)
        self.assertAlmostEqual(expanded[4][3], 0.4)
        self.assertAlmostEqual(sum(sum(row) for row in expanded), 220.0)

    def test_starts_next_recursive_level_after_all_roots_split(self):
        spec = importlib.util.spec_from_file_location(
            "convert_sndlib_xml_to_backbone_matrix", SCRIPT
        )
        module = importlib.util.module_from_spec(spec)
        assert spec.loader is not None
        spec.loader.exec_module(module)

        node_ids = ["a", "b", "c"]
        matrix = [
            [0.0, 100.0, 100.0],
            [10.0, 0.0, 0.0],
            [10.0, 0.0, 0.0],
        ]
        port_map, expanded_matrices = module.expand_nodes_by_recursive_splitting(node_ids, [matrix], 7)

        self.assertEqual(
            [entry["host_id"] for entry in port_map],
            ["a", "b", "c", "a", "b", "c", "a"],
        )
        self.assertEqual(
            [entry["parent_logical_port"] for entry in port_map],
            [-1, -1, -1, 0, 1, 2, 0],
        )
        self.assertEqual(
            [entry["split_depth"] for entry in port_map],
            [2, 1, 1, 1, 1, 1, 2],
        )
        for actual, expected in zip(
            [entry["weight"] for entry in port_map],
            [0.64, 0.8, 0.8, 0.2, 0.2, 0.2, 0.16],
        ):
            self.assertAlmostEqual(actual, expected)
        self.assertAlmostEqual(
            sum(sum(row) for row in expanded_matrices[0]),
            sum(sum(row) for row in matrix),
        )

    def test_row_column_split_preserves_sparse_zeros_and_expands_self_demand(self):
        spec = importlib.util.spec_from_file_location(
            "convert_sndlib_xml_to_backbone_matrix", SCRIPT
        )
        module = importlib.util.module_from_spec(spec)
        assert spec.loader is not None
        spec.loader.exec_module(module)

        node_ids = ["a", "b", "c"]
        matrix = [
            [10.0, 20.0, 0.0],
            [4.0, 0.0, 0.0],
            [0.0, 0.0, 0.0],
        ]
        _, expanded_matrices = module.expand_nodes_by_recursive_splitting(node_ids, [matrix], 4)
        expanded = expanded_matrices[0]

        self.assertAlmostEqual(expanded[0][0], 6.4)
        self.assertAlmostEqual(expanded[0][3], 1.6)
        self.assertAlmostEqual(expanded[3][0], 1.6)
        self.assertAlmostEqual(expanded[3][3], 0.4)
        self.assertAlmostEqual(expanded[0][1], 16.0)
        self.assertAlmostEqual(expanded[3][1], 4.0)
        self.assertAlmostEqual(expanded[1][0], 3.2)
        self.assertAlmostEqual(expanded[1][3], 0.8)
        self.assertEqual(expanded[0][2], 0.0)
        self.assertEqual(expanded[3][2], 0.0)
        self.assertEqual(expanded[2][0], 0.0)
        self.assertEqual(expanded[2][3], 0.0)
        self.assertAlmostEqual(sum(sum(row) for row in expanded), 34.0)

    def test_split_alpha_one_creates_zero_load_bottom_node(self):
        spec = importlib.util.spec_from_file_location(
            "convert_sndlib_xml_to_backbone_matrix", SCRIPT
        )
        module = importlib.util.module_from_spec(spec)
        assert spec.loader is not None
        spec.loader.exec_module(module)

        port_map, expanded_matrices = module.expand_nodes_by_recursive_splitting(
            ["a", "b"],
            [[[0.0, 10.0], [5.0, 0.0]]],
            3,
            split_alpha=1.0,
        )

        self.assertEqual([entry["weight"] for entry in port_map], [1.0, 1.0, 0.0])
        self.assertEqual(expanded_matrices[0][2], [0.0, 0.0, 0.0])
        self.assertTrue(all(row[2] == 0.0 for row in expanded_matrices[0]))
        self.assertAlmostEqual(sum(sum(row) for row in expanded_matrices[0]), 15.0)

    def test_combines_epoch_heat_when_selecting_split_node(self):
        spec = importlib.util.spec_from_file_location(
            "convert_sndlib_xml_to_backbone_matrix", SCRIPT
        )
        module = importlib.util.module_from_spec(spec)
        assert spec.loader is not None
        spec.loader.exec_module(module)

        epoch_zero = [
            [0.0, 100.0, 0.0],
            [0.0, 0.0, 0.0],
            [0.0, 0.0, 0.0],
        ]
        epoch_one = [
            [0.0, 0.0, 0.0],
            [0.0, 0.0, 0.0],
            [0.0, 90.0, 0.0],
        ]
        port_map, expanded = module.expand_nodes_by_recursive_splitting(
            ["a", "b", "c"],
            [epoch_zero, epoch_one],
            4,
        )

        self.assertEqual([entry["host_id"] for entry in port_map], ["a", "b", "c", "b"])
        self.assertEqual(port_map[3]["parent_logical_port"], 1)
        self.assertAlmostEqual(expanded[0][0][1], 80.0)
        self.assertAlmostEqual(expanded[0][0][3], 20.0)
        self.assertAlmostEqual(expanded[1][2][1], 72.0)
        self.assertAlmostEqual(expanded[1][2][3], 18.0)
        self.assertAlmostEqual(sum(sum(row) for row in expanded[0]), 100.0)
        self.assertAlmostEqual(sum(sum(row) for row in expanded[1]), 90.0)

    def test_split_selection_combines_scores_across_epochs(self):
        spec = importlib.util.spec_from_file_location(
            "convert_sndlib_xml_to_backbone_matrix", SCRIPT
        )
        module = importlib.util.module_from_spec(spec)
        assert spec.loader is not None
        spec.loader.exec_module(module)

        epoch_zero = [
            [0.0, 0.0, 100.0],
            [0.0, 0.0, 0.0],
            [0.0, 10.0, 0.0],
        ]
        epoch_one = [
            [0.0, 100.0, 0.0],
            [0.0, 0.0, 0.0],
            [0.0, 0.0, 0.0],
        ]
        heat_map, heat_matrices = module.expand_nodes_by_recursive_splitting(
            ["a", "b", "c"],
            [epoch_zero, epoch_one],
            4,
            split_selection="heat",
        )
        receive_map, receive_matrices = module.expand_nodes_by_recursive_splitting(
            ["a", "b", "c"],
            [epoch_zero, epoch_one],
            4,
            split_selection="receive",
        )

        self.assertEqual(heat_map[3]["parent_logical_port"], 0)
        self.assertEqual(receive_map[3]["parent_logical_port"], 1)
        for original, expanded in zip(
            [epoch_zero, epoch_one],
            receive_matrices,
        ):
            self.assertAlmostEqual(
                sum(sum(row) for row in expanded),
                sum(sum(row) for row in original),
            )
        for original, expanded in zip([epoch_zero, epoch_one], heat_matrices):
            self.assertAlmostEqual(
                sum(sum(row) for row in expanded),
                sum(sum(row) for row in original),
            )

    def test_receive_selection_keeps_minimum_depth_priority(self):
        spec = importlib.util.spec_from_file_location(
            "convert_sndlib_xml_to_backbone_matrix", SCRIPT
        )
        module = importlib.util.module_from_spec(spec)
        assert spec.loader is not None
        spec.loader.exec_module(module)

        port_map, _ = module.expand_nodes_by_recursive_splitting(
            ["a", "b", "c"],
            [[[0.0, 100.0, 0.0], [0.0, 0.0, 0.0], [0.0, 0.0, 0.0]]],
            5,
            split_selection="receive",
        )

        self.assertEqual(
            [entry["host_id"] for entry in port_map],
            ["a", "b", "c", "b", "a"],
        )
        self.assertEqual(
            [entry["parent_logical_port"] for entry in port_map],
            [-1, -1, -1, 1, 0],
        )

    def test_expands_152_nodes_to_160_with_partial_recursive_level(self):
        spec = importlib.util.spec_from_file_location(
            "convert_sndlib_xml_to_backbone_matrix", SCRIPT
        )
        module = importlib.util.module_from_spec(spec)
        assert spec.loader is not None
        spec.loader.exec_module(module)

        node_ids = [f"h{index}" for index in range(152)]
        matrix = [[0.0 for _ in node_ids] for _ in node_ids]
        for dst in range(1, 9):
            matrix[0][dst] = float(dst)

        port_map, expanded_matrices = module.expand_nodes_by_recursive_splitting(
            node_ids,
            [matrix],
            160,
        )
        expanded = expanded_matrices[0]

        self.assertEqual(len(port_map), 160)
        self.assertEqual(len(expanded), 160)
        self.assertTrue(all(len(row) == 160 for row in expanded))
        self.assertEqual(
            [entry["host_id"] for entry in port_map[152:]],
            ["h0", "h8", "h7", "h6", "h5", "h4", "h3", "h2"],
        )
        self.assertEqual(
            [entry["parent_logical_port"] for entry in port_map[152:]],
            [0, 8, 7, 6, 5, 4, 3, 2],
        )
        self.assertEqual(
            [entry["split_depth"] for entry in port_map[152:]],
            [1] * 8,
        )
        for entry in port_map[152:]:
            self.assertAlmostEqual(entry["weight"], 0.2)

        self.assertAlmostEqual(sum(sum(row) for row in expanded), 36.0)
        self.assertAlmostEqual(expanded[0][1], 0.8)
        self.assertAlmostEqual(expanded[152][1], 0.2)
        self.assertAlmostEqual(expanded[0][8], 5.12)
        self.assertAlmostEqual(expanded[0][153], 1.28)
        self.assertAlmostEqual(expanded[152][8], 1.28)
        self.assertAlmostEqual(expanded[152][153], 0.32)
        self.assertTrue(all(expanded[index][index] == 0.0 for index in range(160)))

    def test_target_port_count_writes_receive_split_map(self):
        node_ids = ["a", "b", "c"]
        matrix = [
            [0.0, 100.0, 100.0],
            [10.0, 0.0, 0.0],
            [10.0, 0.0, 0.0],
        ]
        with tempfile.TemporaryDirectory() as tmpdir:
            root = Path(tmpdir)
            input_dir = root / "input"
            output_dir = root / "output"
            input_dir.mkdir()
            (input_dir / "epoch-000.xml").write_text(
                build_xml(node_ids, matrix), encoding="utf-8"
            )
            result = subprocess.run(
                [
                    "python3", str(SCRIPT), "--input-dir", str(input_dir),
                    "--output-dir", str(output_dir), "--epochs-per-output", "1",
                    "--mode", "feasible", "--port-rate-gbps", "1000",
                    "--target-port-count", "4",
                    "--split-selection", "receive",
                ],
                capture_output=True, text=True, check=True,
            )
            expanded = read_first_epoch_matrix(only_output_matrix(output_dir))
            map_lines = (output_dir / "expanded-port-map.csv").read_text(
                encoding="ascii"
            ).splitlines()

        self.assertEqual(len(expanded), 4)
        self.assertEqual(
            map_lines[0],
            "logical_port,host_index,host_id,parent_logical_port,split_step,split_depth,weight",
        )
        self.assertEqual([line.split(",")[2] for line in map_lines[1:]], ["a", "b", "c", "b"])
        self.assertEqual(
            [int(line.split(",")[3]) for line in map_lines[1:]], [-1, -1, -1, 1]
        )
        self.assertEqual(
            [int(line.split(",")[5]) for line in map_lines[1:]],
            [0, 1, 0, 1],
        )
        self.assertEqual(
            [float(line.split(",")[6]) for line in map_lines[1:]],
            [1.0, 0.8, 1.0, 0.2],
        )
        self.assertAlmostEqual(sum(sum(row) for row in expanded), 220.0)
        self.assertIn("split_selection=receive", result.stdout)

    def test_heatmap_expands_raw_matrix_to_target_port_count(self):
        spec = importlib.util.spec_from_file_location("plot_traffic_matrix_heatmaps", HEATMAP_SCRIPT)
        module = importlib.util.module_from_spec(spec)
        assert spec.loader is not None
        spec.loader.exec_module(module)

        raw = module.np.array(
            [[0.0, 100.0, 100.0], [10.0, 0.0, 0.0], [10.0, 0.0, 0.0]]
        )
        port_map = {
            "a": [(0, 0.8), (3, 0.2)],
            "b": [(1, 1.0)],
            "c": [(2, 1.0)],
        }
        expanded = module.expand_raw_matrix(["a", "b", "c"], raw, port_map)

        self.assertEqual(expanded.shape, (4, 4))
        self.assertAlmostEqual(float(expanded.sum()), 220.0)
        self.assertTrue(all(expanded[index, index] == 0.0 for index in range(4)))
        self.assertAlmostEqual(expanded[0, 1], 80.0)
        self.assertAlmostEqual(expanded[3, 1], 20.0)
        self.assertAlmostEqual(expanded[1, 0], 8.0)
        self.assertAlmostEqual(expanded[1, 3], 2.0)


    def test_heatmap_accepts_zero_weight_recursive_child(self):
        spec = importlib.util.spec_from_file_location(
            "plot_traffic_matrix_heatmaps", HEATMAP_SCRIPT
        )
        module = importlib.util.module_from_spec(spec)
        assert spec.loader is not None
        spec.loader.exec_module(module)

        with tempfile.TemporaryDirectory() as tmpdir:
            map_path = Path(tmpdir) / "expanded-port-map.csv"
            map_path.write_text(
                "logical_port,host_id,weight\n"
                "0,a,1\n"
                "1,b,1\n"
                "2,a,0\n",
                encoding="ascii",
            )
            port_map = module.read_expanded_port_map(map_path)

        raw = module.np.array([[0.0, 10.0], [5.0, 0.0]])
        expanded = module.expand_raw_matrix(["a", "b"], raw, port_map)

        self.assertEqual(port_map["a"], [(0, 1.0), (2, 0.0)])
        self.assertAlmostEqual(float(expanded.sum()), 15.0)
        self.assertTrue(all(expanded[2, column] == 0.0 for column in range(3)))
        self.assertTrue(all(expanded[row, 2] == 0.0 for row in range(3)))


    def test_aggregates_nodes_with_balanced_communication_aware_mapping(self):
        spec = importlib.util.spec_from_file_location("convert_sndlib_xml_to_backbone_matrix", SCRIPT)
        module = importlib.util.module_from_spec(spec)
        assert spec.loader is not None
        spec.loader.exec_module(module)

        node_ids = ["a", "b", "c", "d"]
        matrix = [
            [0.0, 80.0, 1.0, 5.0],
            [0.0, 0.0, 0.0, 1.0],
            [0.0, 0.0, 0.0, 20.0],
            [0.0, 0.0, 0.0, 0.0],
        ]
        mapping, aggregated_matrices, internal_by_epoch, _ = (
            module.aggregate_traffic_nodes(node_ids, [matrix], 2)
        )
        aggregated = aggregated_matrices[0]

        self.assertEqual(mapping, [0, 1, 0, 1])
        self.assertAlmostEqual(sum(sum(row) for row in aggregated), 105.0)
        self.assertAlmostEqual(sum(internal_by_epoch[0]), 2.0)
        self.assertEqual(aggregated[0][0], 0.0)
        self.assertEqual(aggregated[1][1], 0.0)
        self.assertNotEqual(mapping[0], mapping[1])
        self.assertNotEqual(mapping[2], mapping[3])


    def test_target_port_count_writes_aggregation_outputs(self):
        node_ids = ["a", "b", "c", "d"]
        matrix = [
            [0.0, 80.0, 1.0, 5.0],
            [0.0, 0.0, 0.0, 1.0],
            [0.0, 0.0, 0.0, 20.0],
            [0.0, 0.0, 0.0, 0.0],
        ]
        with tempfile.TemporaryDirectory() as tmpdir:
            root = Path(tmpdir)
            input_dir = root / "input"
            output_dir = root / "output"
            input_dir.mkdir()
            (input_dir / "epoch-000.xml").write_text(
                build_xml(node_ids, matrix), encoding="utf-8"
            )
            subprocess.run(
                [
                    "python3", str(SCRIPT), "--input-dir", str(input_dir),
                    "--output-dir", str(output_dir), "--epochs-per-output", "1",
                    "--mode", "oversubscribed_dst", "--port-rate-gbps", "200",
                    "--target-port-count", "2",
                    "--reduction-method", "aggregate",
                ],
                capture_output=True, text=True, check=True,
            )
            aggregated = read_first_epoch_matrix(only_output_matrix(output_dir))
            port_map = (output_dir / "aggregated-port-map.csv").read_text(encoding="ascii")
            summary = (output_dir / "aggregation-summary.csv").read_text(encoding="ascii")
            internal = (output_dir / "aggregation-internal-traffic.csv").read_text(encoding="ascii")

        self.assertEqual(len(aggregated), 2)
        self.assertAlmostEqual(sum(sum(row) for row in aggregated), 105.0)
        self.assertIn("0,0,a", port_map)
        self.assertIn("1,1,b", port_map)
        self.assertIn("0,107,105,2", summary)
        self.assertIn("internal_traffic_gbps", internal)

    def test_drops_coldest_nodes_using_heat_across_all_epochs_and_preserves_source_order(self):
        spec = importlib.util.spec_from_file_location(
            "convert_sndlib_xml_to_backbone_matrix", SCRIPT
        )
        module = importlib.util.module_from_spec(spec)
        assert spec.loader is not None
        spec.loader.exec_module(module)

        node_ids = ["a", "b", "c", "d"]
        first = [
            [0.0, 0.0, 20.0, 0.0],
            [0.0, 0.0, 0.0, 0.0],
            [0.0, 0.0, 0.0, 0.0],
            [0.0, 0.0, 0.0, 0.0],
        ]
        second = [
            [0.0, 0.0, 0.0, 0.0],
            [0.0, 0.0, 0.0, 0.0],
            [0.0, 0.0, 0.0, 5.0],
            [0.0, 0.0, 0.0, 0.0],
        ]
        mapping, reduced, dropped, heat = module.drop_coldest_traffic_nodes(
            node_ids, [first, second], 2
        )

        self.assertEqual(mapping, [0, -1, 1, -1])
        self.assertEqual(heat, [20.0, 0.0, 25.0, 5.0])
        self.assertEqual(reduced[0], [[0.0, 20.0], [0.0, 0.0]])
        self.assertEqual(reduced[1], [[0.0, 0.0], [0.0, 0.0]])
        self.assertEqual(dropped, [0.0, 5.0])

    def test_target_port_count_defaults_to_dropping_coldest_nodes(self):
        node_ids = ["a", "b", "c", "d"]
        matrix = [
            [0.0, 80.0, 1.0, 5.0],
            [0.0, 0.0, 0.0, 1.0],
            [0.0, 0.0, 0.0, 20.0],
            [0.0, 0.0, 0.0, 0.0],
        ]
        with tempfile.TemporaryDirectory() as tmpdir:
            root = Path(tmpdir)
            input_dir = root / "input"
            output_dir = root / "output"
            input_dir.mkdir()
            (input_dir / "epoch-000.xml").write_text(
                build_xml(node_ids, matrix), encoding="utf-8"
            )
            completed = subprocess.run(
                [
                    "python3", str(SCRIPT), "--input-dir", str(input_dir),
                    "--output-dir", str(output_dir), "--epochs-per-output", "1",
                    "--mode", "oversubscribed_dst", "--port-rate-gbps", "200",
                    "--target-port-count", "2",
                ],
                capture_output=True, text=True, check=True,
            )
            reduced = read_first_epoch_matrix(only_output_matrix(output_dir))
            port_map = (output_dir / "reduced-port-map.csv").read_text(encoding="ascii")
            summary = (output_dir / "reduction-summary.csv").read_text(encoding="ascii")
            aggregate_map_exists = (output_dir / "aggregated-port-map.csv").exists()

        self.assertIn("reduction_method=drop-coldest", completed.stdout)
        self.assertEqual(len(reduced), 2)
        self.assertAlmostEqual(sum(sum(row) for row in reduced), 80.0)
        self.assertIn("0,0,a,1,86", port_map)
        self.assertIn("1,1,b,1,81", port_map)
        self.assertIn("-1,2,c,0,21", port_map)
        self.assertIn("-1,3,d,0,26", port_map)
        self.assertIn("0,107,80,27,", summary)
        self.assertFalse(aggregate_map_exists)

    def test_heatmap_reduces_raw_matrix_by_dropping_mapped_nodes(self):
        spec = importlib.util.spec_from_file_location(
            "plot_traffic_matrix_heatmaps", HEATMAP_SCRIPT
        )
        module = importlib.util.module_from_spec(spec)
        assert spec.loader is not None
        spec.loader.exec_module(module)

        with tempfile.TemporaryDirectory() as tmpdir:
            map_path = Path(tmpdir) / "reduced-port-map.csv"
            map_path.write_text(
                "logical_port,host_index,host_id,retained,node_heat_gbps\n"
                "0,2,c,1,22\n"
                "1,3,d,1,22\n"
                "-1,0,a,0,10\n"
                "-1,1,b,0,10\n",
                encoding="ascii",
            )
            port_map = module.read_reduced_port_map(map_path)

        raw = module.np.array(
            [
                [0.0, 10.0, 0.0, 0.0],
                [0.0, 0.0, 0.0, 0.0],
                [0.0, 0.0, 0.0, 2.0],
                [0.0, 0.0, 0.0, 0.0],
            ]
        )
        reduced = module.reduce_raw_matrix(["a", "b", "c", "d"], raw, port_map)

        self.assertEqual(reduced.shape, (2, 2))
        self.assertAlmostEqual(float(reduced.sum()), 2.0)
        self.assertAlmostEqual(reduced[0, 1], 2.0)

    def test_heatmap_aggregates_raw_matrix_to_target_port_count(self):
        spec = importlib.util.spec_from_file_location("plot_traffic_matrix_heatmaps", HEATMAP_SCRIPT)
        module = importlib.util.module_from_spec(spec)
        assert spec.loader is not None
        spec.loader.exec_module(module)

        raw = module.np.array(
            [
                [0.0, 80.0, 1.0, 5.0],
                [0.0, 0.0, 0.0, 1.0],
                [0.0, 0.0, 0.0, 20.0],
                [0.0, 0.0, 0.0, 0.0],
            ]
        )
        mapping = {"a": 0, "b": 1, "c": 0, "d": 1}
        aggregated = module.aggregate_raw_matrix(["a", "b", "c", "d"], raw, mapping)

        self.assertEqual(aggregated.shape, (2, 2))
        self.assertAlmostEqual(float(aggregated.sum()), 105.0)
        self.assertEqual(aggregated[0, 0], 0.0)
        self.assertEqual(aggregated[1, 1], 0.0)

    def test_group_weighted_is_deterministic_and_preserves_group_blocks(self):
        module = load_converter_module()
        node_ids = ["aa1", "aa2", "bb1", "bb2", "cc1"]
        raw = [
            [0.0, 20.0, 30.0, 0.0, 0.0],
            [0.0, 0.0, 0.0, 0.0, 0.0],
            [0.0, 0.0, 0.0, 10.0, 0.0],
            [10.0, 0.0, 0.0, 0.0, 0.0],
            [5.0, 0.0, 0.0, 0.0, 0.0],
        ]

        first_map, first = module.convert_group_weighted_matrices(
            node_ids, [raw], 5, 100.0, 0.5, 7, 17
        )
        second_map, second = module.convert_group_weighted_matrices(
            node_ids, [raw], 5, 100.0, 0.5, 7, 17
        )
        output = first[0]
        self.assertEqual(first_map, second_map)
        self.assertEqual(first, second)
        self.assertEqual(
            [(entry["prefix"], entry["group_port_index"]) for entry in first_map],
            [("aa", 0), ("aa", 1), ("bb", 0), ("bb", 1), ("cc", 0)],
        )
        self.assertAlmostEqual(sum(map(sum, output)), 250.0, places=8)
        for source, row in enumerate(output):
            self.assertAlmostEqual(row[source], 0.0, places=12)
            self.assertLessEqual(sum(row), 100.0 + 1e-8)

        prefixes = [str(entry["prefix"]) for entry in first_map]
        raw_prefixes, raw_group = module.aggregate_prefix_matrix(node_ids, raw)
        scale = 250.0 / sum(map(sum, raw_group))
        for source_prefix in raw_prefixes:
            for destination_prefix in raw_prefixes:
                block = sum(
                    output[source][destination]
                    for source, source_group in enumerate(prefixes)
                    if source_group == source_prefix
                    for destination, destination_group in enumerate(prefixes)
                    if destination_group == destination_prefix
                )
                expected = raw_group[raw_prefixes.index(source_prefix)][
                    raw_prefixes.index(destination_prefix)
                ] * scale
                self.assertAlmostEqual(block, expected, places=8)

        # Both groups have positive intra-group traffic, so each source port's
        # intra-group flow must hash to the other port rather than its diagonal.
        aa_ports = [index for index, prefix in enumerate(prefixes) if prefix == "aa"]
        bb_ports = [index for index, prefix in enumerate(prefixes) if prefix == "bb"]
        self.assertGreater(output[aa_ports[0]][aa_ports[1]], 0.0)
        self.assertGreater(output[aa_ports[1]][aa_ports[0]], 0.0)
        self.assertGreater(output[bb_ports[0]][bb_ports[1]], 0.0)
        self.assertGreater(output[bb_ports[1]][bb_ports[0]], 0.0)

    def test_group_weighted_keeps_zero_sending_group_rows_zero(self):
        module = load_converter_module()
        node_ids = ["aa1", "aa2", "bb1", "zz1"]
        raw = [
            [0.0, 10.0, 10.0, 5.0],
            [0.0, 0.0, 0.0, 0.0],
            [0.0, 0.0, 0.0, 0.0],
            [0.0, 0.0, 0.0, 0.0],
        ]
        port_map, matrices = module.convert_group_weighted_matrices(
            node_ids, [raw], 4, 100.0, 0.5, 8, 3
        )
        output = matrices[0]
        zz_ports = [
            int(entry["logical_port"])
            for entry in port_map
            if entry["prefix"] == "zz"
        ]
        self.assertEqual(len(zz_ports), 1)
        self.assertEqual(sum(output[zz_ports[0]]), 0.0)
        self.assertAlmostEqual(sum(map(sum, output)), 200.0, places=8)

    def test_group_weighted_cross_group_only_uses_one_port_per_group(self):
        module = load_converter_module()
        node_ids = ["aa1", "bb1", "cc1"]
        raw = [
            [0.0, 10.0, 0.0],
            [5.0, 0.0, 0.0],
            [0.0, 0.0, 0.0],
        ]
        port_map, matrices = module.convert_group_weighted_matrices(
            node_ids, [raw], 3, 100.0, 0.5, 2, 1
        )
        self.assertEqual([entry["group_port_index"] for entry in port_map], [0, 0, 0])
        self.assertAlmostEqual(sum(map(sum, matrices[0])), 150.0, places=8)

    def test_group_weighted_uses_exact_bucket_count_to_retain_hotspots(self):
        module = load_converter_module()
        node_ids = ["aa1", "bb1"]
        raw = [[0.0, 10.0], [0.0, 0.0]]
        port_map = [
            {"logical_port": 0, "prefix": "aa", "group_port_index": 0},
            *[
                {"logical_port": port, "prefix": "bb", "group_port_index": port - 1}
                for port in range(1, 6)
            ],
        ]

        output = module.generate_group_weighted_matrix(
            node_ids,
            raw,
            port_map,
            100.0,
            0.1,
            group_hash_buckets=2,
            group_hash_seed=1,
            group_hash_mode="buckets",
        )
        active_destinations = [value for value in output[0][1:] if value > 0.0]

        self.assertGreaterEqual(len(active_destinations), 1)
        self.assertLessEqual(len(active_destinations), 2)
        self.assertAlmostEqual(sum(active_destinations), 60.0, places=8)
        self.assertGreaterEqual(max(active_destinations), 30.0)

    def test_group_weighted_direct_is_default_and_reuses_one_destination_for_raw_od(self):
        module = load_converter_module()
        node_ids = ["aa1", "bb1"]
        raw = [[0.0, 10.0], [0.0, 0.0]]
        port_map = [
            {"logical_port": 0, "prefix": "aa", "group_port_index": 0},
            {"logical_port": 1, "prefix": "aa", "group_port_index": 1},
            {"logical_port": 2, "prefix": "aa", "group_port_index": 2},
            {"logical_port": 3, "prefix": "bb", "group_port_index": 0},
            {"logical_port": 4, "prefix": "bb", "group_port_index": 1},
        ]

        default_output = module.generate_group_weighted_matrix(
            node_ids, raw, port_map, 100.0, 0.1, group_hash_buckets=2, group_hash_seed=1
        )
        direct_output = module.generate_group_weighted_matrix(
            node_ids,
            raw,
            port_map,
            100.0,
            0.1,
            group_hash_buckets=2,
            group_hash_seed=1,
            group_hash_mode="direct",
        )
        self.assertEqual(default_output, direct_output)
        source_destinations = [
            {
                destination
                for destination, demand in enumerate(default_output[source])
                if demand > 0.0
            }
            for source in range(3)
        ]
        self.assertTrue(all(destinations == source_destinations[0] for destinations in source_destinations))
        self.assertEqual(len(source_destinations[0]), 1)
        hot_destination = next(iter(source_destinations[0]))
        self.assertAlmostEqual(
            sum(default_output[source][hot_destination] for source in range(3)),
            50.0,
            places=8,
        )
        self.assertGreaterEqual(max(default_output[source][hot_destination] for source in range(3)), 16.0)

    def test_group_weighted_rejects_infeasible_hard_port_quota(self):
        module = load_converter_module()
        node_ids = ["aa1", "aa2", "bb1", "bb2", "cc1", "cc2"]
        raw = [[0.0 for _ in node_ids] for _ in node_ids]
        raw[0][1] = 1.0
        raw[2][3] = 1.0
        raw[4][5] = 1.0
        with self.assertRaisesRegex(SystemExit, "hard group-port lower bounds"):
            module.build_group_port_map(node_ids, [raw], 5, 100.0, 0.5)

    def test_group_weighted_cli_aggregates_before_mapping_and_writes_only_group_map(self):
        node_ids = ["aa1", "aa2", "bb1", "bb2", "cc1"]
        first = [
            [0.0, 20.0, 30.0, 0.0, 0.0],
            [0.0, 0.0, 0.0, 0.0, 0.0],
            [0.0, 0.0, 0.0, 10.0, 0.0],
            [10.0, 0.0, 0.0, 0.0, 0.0],
            [5.0, 0.0, 0.0, 0.0, 0.0],
        ]
        second = [[2.0 * value for value in row] for row in first]
        with tempfile.TemporaryDirectory() as tmpdir:
            root = Path(tmpdir)
            input_dir = root / "input"
            output_dir = root / "output"
            input_dir.mkdir()
            (input_dir / "epoch-000.xml").write_text(
                build_xml(node_ids, first), encoding="utf-8"
            )
            (input_dir / "epoch-001.xml").write_text(
                build_xml(node_ids, second), encoding="utf-8"
            )
            result = subprocess.run(
                [
                    "python3", str(SCRIPT),
                    "--input-dir", str(input_dir),
                    "--output-dir", str(output_dir),
                    "--epochs-per-output", "1",
                    "--aggregate-epochs", "--aggregate-epoch-count", "2",
                    "--mode", "group_weighted",
                    "--port-rate-gbps", "100",
                    "--target-switch-load", "0.5",
                    "--target-port-count", "5",
                    "--group-hash-buckets", "3",
                    "--group-hash-seed", "19",
                ],
                capture_output=True, text=True, check=True,
            )
            output_path = only_output_matrix(output_dir)
            output = read_first_epoch_matrix(output_path)
            map_path = output_dir / "group-port-map.csv"
            map_lines = map_path.read_text(encoding="ascii").splitlines()
            reduced_map_exists = (output_dir / "reduced-port-map.csv").exists()
            expanded_map_exists = (output_dir / "expanded-port-map.csv").exists()

        self.assertIn("mode=group_weighted", result.stdout)
        self.assertIn("group_hash_buckets=3", result.stdout)
        self.assertIn("group_hash_seed=19", result.stdout)
        self.assertIn("group_hash_mode=direct", result.stdout)
        self.assertEqual(len(output), 5)
        self.assertAlmostEqual(sum(map(sum, output)), 250.0, places=8)
        self.assertEqual(map_lines[0], "logical_port,prefix,group_port_index")
        self.assertEqual(len(map_lines), 6)
        self.assertFalse(reduced_map_exists)
        self.assertFalse(expanded_map_exists)

    def test_group_weighted_rejects_prefix_isolated_port_count(self):
        result = subprocess.run(
            [
                "python3", str(SCRIPT),
                "--input-dir", str(REPO_ROOT),
                "--mode", "group_weighted",
                "--target-switch-load", "0.5",
                "--prefix-isolated-port-count", "2",
            ],
            capture_output=True, text=True, check=False,
        )
        self.assertNotEqual(result.returncode, 0)
        self.assertIn("cannot be used with --mode group_weighted", result.stderr)


if __name__ == "__main__":
    unittest.main()
