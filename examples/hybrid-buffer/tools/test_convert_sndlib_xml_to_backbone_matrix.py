#!/usr/bin/env python3

import subprocess
import tempfile
import textwrap
import unittest
from pathlib import Path


REPO_ROOT = Path(__file__).resolve().parents[3]
SCRIPT = REPO_ROOT / "examples/hybrid-buffer/tools/convert-sndlib-xml-to-backbone-matrix.py"
NS = "http://sndlib.zib.de/network"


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


class ConvertSndlibXmlToBackboneMatrixTest(unittest.TestCase):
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

            output_text = (output_dir / "part-000.txt").read_text(encoding="ascii")
            self.assertIn("num_epochs 10", output_text)
            self.assertIn("kept_epochs=1/2", result.stdout)
            self.assertIn("filtered_epochs=1", result.stdout)
            self.assertIn("epoch 0", output_text)
            self.assertEqual(output_text.count("20 20 20 20 20"), 5)
            self.assertEqual(output_text.count("10 10 10 10 10"), 1)
            self.assertNotIn("10 10 10 10 0", output_text)


if __name__ == "__main__":
    unittest.main()
