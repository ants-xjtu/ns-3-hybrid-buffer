#!/usr/bin/env python3

import csv
import importlib.util
import subprocess
import tempfile
import unittest
from pathlib import Path


REPO_ROOT = Path(__file__).resolve().parents[3]
SCRIPT = REPO_ROOT / "examples/hybrid-buffer/tools/packet_csv_to_single_node_backbone.py"


def load_script_module():
    spec = importlib.util.spec_from_file_location("packet_csv_to_single_node_backbone", SCRIPT)
    module = importlib.util.module_from_spec(spec)
    assert spec.loader is not None
    spec.loader.exec_module(module)
    return module


class PacketCsvToSingleNodeBackboneTest(unittest.TestCase):
    def test_write_output_flushes_in_batches(self):
        class CountingHandle:
            def __init__(self, inner):
                self.inner = inner
                self.flush_count = 0

            def write(self, data):
                return self.inner.write(data)

            def flush(self):
                self.flush_count += 1
                return self.inner.flush()

            def __getattr__(self, name):
                return getattr(self.inner, name)

            def __enter__(self):
                self.inner.__enter__()
                return self

            def __exit__(self, exc_type, exc, tb):
                return self.inner.__exit__(exc_type, exc, tb)

        class FakePath:
            def __init__(self, real_path):
                self.real_path = real_path
                self.handle = None

            def open(self, *args, **kwargs):
                raw = self.real_path.open(*args, **kwargs)
                self.handle = CountingHandle(raw)
                return self.handle

        with tempfile.TemporaryDirectory() as tmpdir:
            tmp_path = Path(tmpdir)
            output_csv = FakePath(tmp_path / "out.csv")
            rows = [{"time_us": index, **{f"port{i}_bytes": 0 for i in range(31)}} for index in range(5)]

            module = load_script_module()
            count = module.write_output(rows, output_csv, flush_every=2)

            self.assertEqual(count, 5)
            self.assertEqual(output_csv.handle.flush_count, 3)

    def test_iter_packet_csv_bins_can_zero_base_output_time(self):
        with tempfile.TemporaryDirectory() as tmpdir:
            tmp_path = Path(tmpdir)
            input_csv = tmp_path / "packets.csv"
            input_csv.write_text(
                "packet_size,time,sip,dip,sport,dport\n"
                "50,1.000010,10.0.0.1,10.0.0.2,1000,2000\n"
                "75,1.000020,10.0.0.3,10.0.0.4,3000,4000\n",
                encoding="ascii",
            )

            module = load_script_module()
            rows = list(module.iter_packet_csv_bins(input_csv, zero_base_time=True))

            self.assertEqual([row["time_us"] for row in rows], [0, 10])

    def test_hash_mapping_uses_destination_prefix(self):
        module = load_script_module()

        self.assertEqual(module.hash_key_for_dip("10.0.0.2"), "10.0.0.0/24")
        self.assertEqual(module.hash_key_for_dip("10.0.0.200"), "10.0.0.0/24")
        self.assertEqual(module.hash_key_for_dip("10.0.1.2"), "10.0.1.0/24")
        self.assertEqual(module.hash_key_for_dip("2001:db8:abcd:1::2"), "2001:db8:abcd::/48")
        self.assertEqual(module.hash_key_for_dip("2001:db8:abcd:ffff::2"), "2001:db8:abcd::/48")
        self.assertEqual(module.hash_key_for_dip("2001:db8:abce::2"), "2001:db8:abce::/48")

        same_ipv4_prefix_a = module.hash_to_port("10.0.0.2", 32)
        same_ipv4_prefix_b = module.hash_to_port("10.0.0.200", 32)
        same_ipv6_prefix_a = module.hash_to_port("2001:db8:abcd:1::2", 32)
        same_ipv6_prefix_b = module.hash_to_port("2001:db8:abcd:ffff::2", 32)

        self.assertEqual(same_ipv4_prefix_a, same_ipv4_prefix_b)
        self.assertEqual(same_ipv6_prefix_a, same_ipv6_prefix_b)
        self.assertTrue(0 <= same_ipv4_prefix_a < 31)
        self.assertTrue(0 <= same_ipv6_prefix_a < 31)

    def test_packets_with_same_destination_prefix_aggregate_to_same_port_column(self):
        with tempfile.TemporaryDirectory() as tmpdir:
            tmp_path = Path(tmpdir)
            input_csv = tmp_path / "packets.csv"
            input_csv.write_text(
                "packet_size,time,sip,dip,sport,dport\n"
                "40,1.000001,10.0.0.1,10.0.0.9,1000,2000\n"
                "60,1.000001,10.0.0.2,10.0.0.200,3000,4000\n",
                encoding="ascii",
            )

            module = load_script_module()
            rows = list(module.iter_packet_csv_bins(input_csv))
            nonzero_ports = [
                column
                for column in (f"port{i}_bytes" for i in range(31))
                if rows[0][column] != 0
            ]

            self.assertEqual(len(nonzero_ports), 1)
            self.assertEqual(rows[0][nonzero_ports[0]], 100)

    def test_iter_packet_csv_bins_respects_configured_bin_size(self):
        with tempfile.TemporaryDirectory() as tmpdir:
            tmp_path = Path(tmpdir)
            input_csv = tmp_path / "packets.csv"
            input_csv.write_text(
                "packet_size,time,sip,dip,sport,dport\n"
                "40,1.000001,10.0.0.1,10.0.0.2,1000,2000\n"
                "60,1.000009,10.0.0.3,10.0.0.4,3000,4000\n"
                "80,1.000010,10.0.0.5,10.0.0.6,5000,6000\n",
                encoding="ascii",
            )

            module = load_script_module()
            rows = list(module.iter_packet_csv_bins(input_csv, bin_size_us=10))

            self.assertEqual([row["time_us"] for row in rows], [1000000, 1000010])
            self.assertEqual(sum(rows[0][f"port{i}_bytes"] for i in range(31)), 100)
            self.assertEqual(sum(rows[1][f"port{i}_bytes"] for i in range(31)), 80)

    def test_iter_packet_csv_bins_sorts_out_of_order_packets_before_aggregation(self):
        with tempfile.TemporaryDirectory() as tmpdir:
            tmp_path = Path(tmpdir)
            input_csv = tmp_path / "packets.csv"
            input_csv.write_text(
                "packet_size,time,sip,dip,sport,dport\n"
                "80,1.000002,10.0.0.1,10.0.0.2,1000,2000\n"
                "50,1.000001,10.0.0.3,10.0.0.4,3000,4000\n"
                "25,1.0000019,10.0.0.5,10.0.0.6,5000,6000\n",
                encoding="ascii",
            )

            module = load_script_module()
            rows = list(module.iter_packet_csv_bins(input_csv))

            self.assertEqual([row["time_us"] for row in rows], [1000001, 1000002])
            self.assertEqual(sum(rows[0][f"port{i}_bytes"] for i in range(31)), 75)
            self.assertEqual(sum(rows[1][f"port{i}_bytes"] for i in range(31)), 80)

    def test_iter_packet_csv_bins_streams_rows_in_time_order(self):
        with tempfile.TemporaryDirectory() as tmpdir:
            tmp_path = Path(tmpdir)
            input_csv = tmp_path / "packets.csv"
            input_csv.write_text(
                "packet_size,time,sip,dip,sport,dport\n"
                "50,1.000001,10.0.0.1,10.0.0.2,1000,2000\n"
                "25,1.0000019,10.0.0.3,10.0.0.4,3000,4000\n"
                "75,1.000002,10.0.0.5,10.0.0.6,5000,6000\n",
                encoding="ascii",
            )

            module = load_script_module()
            rows = list(module.iter_packet_csv_bins(input_csv))

            self.assertEqual([row["time_us"] for row in rows], [1000001, 1000002])
            self.assertEqual(sum(rows[0][f"port{i}_bytes"] for i in range(31)), 75)
            self.assertEqual(sum(rows[1][f"port{i}_bytes"] for i in range(31)), 75)

    def test_aggregates_rows_into_1us_wide_port_table(self):
        with tempfile.TemporaryDirectory() as tmpdir:
            tmp_path = Path(tmpdir)
            input_csv = tmp_path / "packets.csv"
            input_csv.write_text(
                "packet_size,time,sip,dip,sport,dport\n"
                "100,1.000001,10.0.0.1,10.0.0.2,1000,2000\n"
                "60,1.0000014,10.0.0.1,10.0.0.2,1000,2000\n"
                "80,1.000002,10.0.0.3,10.0.0.4,3000,4000\n",
                encoding="ascii",
            )

            module = load_script_module()
            rows = module.convert_packet_csv(input_csv)

            self.assertEqual([row["time_us"] for row in rows], [1000001, 1000002])
            self.assertEqual(len(rows[0]), 32)
            first_ports = [rows[0][f"port{i}_bytes"] for i in range(31)]
            second_ports = [rows[1][f"port{i}_bytes"] for i in range(31)]
            self.assertEqual(sum(first_ports), 160)
            self.assertEqual(sum(second_ports), 80)

    def test_cli_writes_wide_csv_header_and_rows(self):
        with tempfile.TemporaryDirectory() as tmpdir:
            tmp_path = Path(tmpdir)
            input_csv = tmp_path / "packets.csv"
            output_csv = tmp_path / "backbone.csv"
            input_csv.write_text(
                "packet_size,time,sip,dip,sport,dport\n"
                "64,2.000001,192.0.2.1,198.51.100.2,80,50000\n",
                encoding="ascii",
            )

            subprocess.run(
                [
                    "python3",
                    str(SCRIPT),
                    str(input_csv),
                    "--output",
                    str(output_csv),
                    "--bin-size-us",
                    "10",
                    "--zero-base-time",
                ],
                check=True,
                capture_output=True,
                text=True,
            )

            with output_csv.open(newline="", encoding="ascii") as handle:
                rows = list(csv.DictReader(handle))

            self.assertEqual(rows[0]["time_us"], "0")
            self.assertEqual(sum(int(rows[0][f"port{i}_bytes"]) for i in range(31)), 64)

    def test_cli_supports_configurable_port_count(self):
        with tempfile.TemporaryDirectory() as tmpdir:
            tmp_path = Path(tmpdir)
            input_csv = tmp_path / "packets.csv"
            output_csv = tmp_path / "backbone.csv"
            input_csv.write_text(
                "packet_size,time,sip,dip,sport,dport\n"
                "64,2.000001,192.0.2.1,198.51.100.2,80,50000\n",
                encoding="ascii",
            )

            subprocess.run(
                [
                    "python3",
                    str(SCRIPT),
                    str(input_csv),
                    "--output",
                    str(output_csv),
                    "--port-count",
                    "48",
                    "--bin-size-us",
                    "10",
                    "--zero-base-time",
                ],
                check=True,
                capture_output=True,
                text=True,
            )

            with output_csv.open(newline="", encoding="ascii") as handle:
                reader = csv.DictReader(handle)
                rows = list(reader)

            self.assertEqual(len(reader.fieldnames), 48)
            self.assertEqual(reader.fieldnames[0], "time_us")
            self.assertEqual(reader.fieldnames[-1], "port46_bytes")
            self.assertEqual(sum(int(rows[0][f"port{i}_bytes"]) for i in range(47)), 64)

    def test_rejects_missing_columns(self):
        with tempfile.TemporaryDirectory() as tmpdir:
            tmp_path = Path(tmpdir)
            input_csv = tmp_path / "bad.csv"
            input_csv.write_text("packet_size,time,sip\n64,1.0,10.0.0.1\n", encoding="ascii")

            module = load_script_module()

            with self.assertRaisesRegex(ValueError, "Missing required columns"):
                module.convert_packet_csv(input_csv)


if __name__ == "__main__":
    unittest.main()
