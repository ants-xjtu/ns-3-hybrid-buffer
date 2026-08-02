#!/usr/bin/env python3

import importlib.util
import tempfile
import unittest
from pathlib import Path


REPO_ROOT = Path(__file__).resolve().parents[3]
SCRIPT = REPO_ROOT / "examples/hybrid-buffer/tools/pcap_to_single_node_backbone.py"


def load_script_module():
    spec = importlib.util.spec_from_file_location("pcap_to_single_node_backbone", SCRIPT)
    module = importlib.util.module_from_spec(spec)
    assert spec.loader is not None
    spec.loader.exec_module(module)
    return module


class PcapToSingleNodeBackboneTest(unittest.TestCase):
    def test_sort_packet_csv_orders_packets_and_preserves_header(self):
        module = load_script_module()
        with tempfile.TemporaryDirectory() as tmpdir:
            tmp = Path(tmpdir)
            unsorted_csv = tmp / "packets.unsorted.csv"
            sorted_csv = tmp / "packets.csv"
            unsorted_csv.write_text(
                "packet_size,time,sip,dip,sport,dport\n"
                "80,1.000002,10.0.0.1,10.0.0.2,1000,2000\n"
                "50,1.000001,10.0.0.3,10.0.0.4,3000,4000\n",
                encoding="ascii",
            )

            module.sort_packet_csv(unsorted_csv, sorted_csv, dry_run=False)

            self.assertEqual(
                sorted_csv.read_text(encoding="ascii").splitlines(),
                [
                    "packet_size,time,sip,dip,sport,dport",
                    "50,1.000001,10.0.0.3,10.0.0.4,3000,4000",
                    "80,1.000002,10.0.0.1,10.0.0.2,1000,2000",
                ],
            )

    def test_backbone_conversion_uses_pre_sorted_packet_csv(self):
        module = load_script_module()
        command = module.build_packet_to_backbone_command(
            Path("packets.csv"), Path("backbone.csv"), 64, 100, True
        )
        self.assertIn("--assume-time-sorted", command)
        self.assertIn("--zero-base-time", command)

    def test_temporary_packet_csv_path_keeps_final_path_distinct(self):
        module = load_script_module()
        packet_csv = Path("trace.packet.csv")
        self.assertEqual(module.temporary_packet_csv_path(packet_csv), Path("trace.packet.unsorted.csv"))


if __name__ == "__main__":
    unittest.main()
