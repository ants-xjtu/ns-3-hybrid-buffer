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
                "packet_size,time,sip,dip,sport,dport,protocol,next_header\n"
                "80,1.000002,10.0.0.1,10.0.0.2,1000,2000,17,\n"
                "50,1.000001,10.0.0.3,10.0.0.4,3000,4000,,6\n",
                encoding="ascii",
            )

            module.sort_packet_csv(unsorted_csv, sorted_csv, dry_run=False)

            self.assertEqual(
                sorted_csv.read_text(encoding="ascii").splitlines(),
                [
                    "packet_size,time,sip,dip,sport,dport,protocol,next_header",
                    "50,1.000001,10.0.0.3,10.0.0.4,3000,4000,,6",
                    "80,1.000002,10.0.0.1,10.0.0.2,1000,2000,17,",
                ],
            )

    def test_backbone_conversion_uses_pre_sorted_packet_csv(self):
        module = load_script_module()
        command = module.build_packet_to_backbone_command(
            Path("packets.csv"), Path("backbone.csv"), 64, 100, True, "ip"
        )
        self.assertNotIn("--assume-time-sorted", command)
        self.assertIn("--zero-base-time", command)
        self.assertEqual(command[command.index("--destination-key") + 1], "ip")

    def test_backbone_conversion_forwards_ip_port_destination_key(self):
        module = load_script_module()
        command = module.build_packet_to_backbone_command(
            Path("packets.csv"), Path("backbone.csv"), 160, 10, True, "ip-port"
        )

        self.assertEqual(command[command.index("--destination-key") + 1], "ip-port")

    def test_backbone_conversion_forwards_pure_ecmp_destination_key(self):
        module = load_script_module()
        command = module.build_packet_to_backbone_command(
            Path("packets.csv"), Path("backbone.csv"), 160, 10, True, "pure-ecmp"
        )

        self.assertEqual(command[command.index("--destination-key") + 1], "pure-ecmp")

    def test_backbone_conversion_forwards_prefix_ecmp_width(self):
        module = load_script_module()
        command = module.build_packet_to_backbone_command(
            Path("packets.csv"),
            Path("backbone.csv"),
            160,
            400,
            True,
            "prefix-ecmp",
            16,
        )

        self.assertEqual(command[command.index("--destination-key") + 1], "prefix-ecmp")
        self.assertEqual(command[command.index("--ecmp-width") + 1], "16")

    def test_default_backbone_csv_path_includes_destination_key_suffix(self):
        module = load_script_module()

        self.assertEqual(
            module.default_backbone_csv_path(
                Path("trace.pcap"), Path("out"), 500, 64, "prefix"
            ),
            Path("out/trace.single-node-backbone-500us-64port-prefix.csv"),
        )
        self.assertEqual(
            module.default_backbone_csv_path(
                Path("trace.pcap"), Path("out"), 500, 64, "ip"
            ),
            Path("out/trace.single-node-backbone-500us-64port-ip.csv"),
        )
        self.assertEqual(
            module.default_backbone_csv_path(
                Path("trace.pcap"), Path("out"), 500, 160, "ip-port"
            ),
            Path("out/trace.single-node-backbone-500us-160port-ip-port.csv"),
        )
        self.assertEqual(
            module.default_backbone_csv_path(
                Path("trace.pcap"), Path("out"), 500, 160, "pure-ecmp"
            ),
            Path("out/trace.single-node-backbone-500us-160port-pure-ecmp.csv"),
        )
        self.assertEqual(
            module.default_backbone_csv_path(
                Path("trace.pcap"), Path("out"), 400, 160, "prefix-ecmp", 8
            ),
            Path("out/trace.single-node-backbone-400us-160port-prefix-ecmp-8way.csv"),
        )

    def test_backbone_conversion_forwards_hash_time_slice(self):
        module = load_script_module()
        command = module.build_packet_to_backbone_command(
            Path("packets.csv"),
            Path("backbone.csv"),
            160,
            400,
            True,
            "prefix-ecmp",
            8,
            100,
        )

        self.assertEqual(
            command[command.index("--hash-time-slice-us") + 1],
            "100",
        )

    def test_default_backbone_csv_path_includes_time_slice_suffix(self):
        module = load_script_module()

        self.assertEqual(
            module.default_backbone_csv_path(
                Path("trace.pcap"),
                Path("out"),
                400,
                160,
                "prefix-ecmp",
                8,
                100,
            ),
            Path(
                "out/trace.single-node-backbone-400us-160port-"
                "prefix-ecmp-8way-timeslice-100us.csv"
            ),
        )


    def test_backbone_conversion_forwards_workers(self):
        module = load_script_module()
        command = module.build_packet_to_backbone_command(
            Path("packets.csv"),
            Path("backbone.csv"),
            160,
            400,
            True,
            "pure-ecmp",
            8,
            100,
            6,
        )

        self.assertEqual(command[command.index("--workers") + 1], "6")
        self.assertNotIn("--assume-time-sorted", command)


    def test_temporary_packet_csv_path_keeps_final_path_distinct(self):
        module = load_script_module()
        packet_csv = Path("trace.packet.csv")
        self.assertEqual(module.temporary_packet_csv_path(packet_csv), Path("trace.packet.unsorted.csv"))


if __name__ == "__main__":
    unittest.main()
