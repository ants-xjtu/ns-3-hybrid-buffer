#!/usr/bin/env python3

import csv
import contextlib
import importlib.util
import io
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
    def test_default_backbone_csv_path_matches_pcap_wrapper_naming(self):
        module = load_script_module()

        self.assertEqual(
            module.default_backbone_csv_path(
                Path("traces/trace.packet.csv"),
                500,
                128,
                "ip",
            ),
            Path("traces/trace.single-node-backbone-500us-128port-ip.csv"),
        )
        self.assertEqual(
            module.default_backbone_csv_path(
                Path("traces/packets.csv"),
                1,
                32,
                "prefix",
            ),
            Path("traces/packets.single-node-backbone-1us-prefix.csv"),
        )

    def test_iter_packet_rows_reports_progress(self):
        class TerminalBuffer(io.StringIO):
            def isatty(self):
                return True

        with tempfile.TemporaryDirectory() as tmpdir:
            input_csv = Path(tmpdir) / "packets.csv"
            input_csv.write_text(
                "packet_size,time,sip,dip,sport,dport\n"
                "50,1.000010,10.0.0.1,10.0.0.2,1000,2000\n"
                "75,1.000020,10.0.0.3,10.0.0.4,3000,4000\n",
                encoding="ascii",
            )
            stderr = TerminalBuffer()

            module = load_script_module()
            with contextlib.redirect_stderr(stderr):
                rows = list(
                    module.iter_packet_rows(
                        input_csv,
                        sort_by_time=False,
                        progress=True,
                        progress_every_rows=1,
                    )
                )

            self.assertEqual(len(rows), 2)
            progress_output = stderr.getvalue()
            self.assertIn("\r[parse] packets.csv", progress_output)
            self.assertRegex(
                progress_output,
                r"\r\[#+\] 100\.0%",
            )
            self.assertNotIn("pkt ", progress_output)
            self.assertNotIn("/s", progress_output)
            self.assertIn("ETA", progress_output)
            self.assertNotIn("t=", progress_output)
            self.assertEqual(progress_output.count("\n"), 1)
            for refresh in progress_output.split("\r")[1:]:
                visible = refresh.split("\033", 1)[0]
                self.assertLessEqual(len(visible), 79)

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
            rows = [{"time_us": index, **{f"port{i}_bytes": 0 for i in range(32)}} for index in range(5)]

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
        self.assertTrue(0 <= same_ipv4_prefix_a < 32)
        self.assertTrue(0 <= same_ipv6_prefix_a < 32)

    def test_hash_mapping_can_use_complete_destination_ip(self):
        module = load_script_module()

        self.assertEqual(module.hash_key_for_dip("10.0.0.9", "ip"), "10.0.0.9")
        self.assertEqual(module.hash_key_for_dip("10.0.0.200", "ip"), "10.0.0.200")
        self.assertNotEqual(
            module.hash_to_port("10.0.0.9", 64, "ip"),
            module.hash_to_port("10.0.0.200", 64, "ip"),
        )

    def test_hash_mapping_can_use_destination_ip_and_port(self):
        module = load_script_module()

        self.assertEqual(
            module.hash_key_for_destination("2001:0db8::1", "443", "ip-port"),
            "2001:db8::1|443",
        )
        self.assertNotEqual(
            module.hash_key_for_destination("10.0.0.9", "80", "ip-port"),
            module.hash_key_for_destination("10.0.0.9", "443", "ip-port"),
        )
        self.assertEqual(
            module.hash_destination_to_port("10.0.0.9", "443", 160, "ip-port"),
            module.hash_destination_to_port("10.0.0.9", "443", 160, "ip-port"),
        )

    def test_ip_port_mapping_splits_same_destination_ip_by_destination_port(self):
        with tempfile.TemporaryDirectory() as tmpdir:
            input_csv = Path(tmpdir) / "packets.csv"
            module = load_script_module()
            first_dport = 80
            first_port = module.hash_destination_to_port(
                "10.0.0.9", str(first_dport), 160, "ip-port"
            )
            second_dport = next(
                dport
                for dport in range(81, 65_536)
                if module.hash_destination_to_port(
                    "10.0.0.9", str(dport), 160, "ip-port"
                )
                != first_port
            )
            second_port = module.hash_destination_to_port(
                "10.0.0.9", str(second_dport), 160, "ip-port"
            )
            input_csv.write_text(
                "packet_size,time,sip,dip,sport,dport\n"
                f"40,1.000001,10.1.0.1,10.0.0.9,1000,{first_dport}\n"
                f"60,1.000001,10.1.0.2,10.0.0.9,3000,{second_dport}\n"
                f"20,1.000001,10.1.0.3,10.0.0.9,5000,{first_dport}\n",
                encoding="ascii",
            )

            rows = list(
                module.iter_packet_csv_bins(
                    input_csv,
                    port_count=160,
                    destination_key="ip-port",
                )
            )

            self.assertEqual(rows[0][f"port{first_port}_bytes"], 60)
            self.assertEqual(rows[0][f"port{second_port}_bytes"], 60)
            self.assertEqual(sum(rows[0][f"port{i}_bytes"] for i in range(160)), 120)

    def test_pure_ecmp_mapping_splits_flows_to_same_destination(self):
        with tempfile.TemporaryDirectory() as tmpdir:
            input_csv = Path(tmpdir) / "packets.csv"
            module = load_script_module()
            first_sport = 1000
            first_port = module.hash_five_tuple_to_port(
                "10.1.0.1", "10.0.0.9", str(first_sport), "443", "6", 160
            )
            second_sport = next(
                sport
                for sport in range(first_sport + 1, 65_536)
                if module.hash_five_tuple_to_port(
                    "10.1.0.2", "10.0.0.9", str(sport), "443", "6", 160
                )
                != first_port
            )
            second_port = module.hash_five_tuple_to_port(
                "10.1.0.2", "10.0.0.9", str(second_sport), "443", "6", 160
            )
            input_csv.write_text(
                "packet_size,time,sip,dip,sport,dport,protocol,next_header\n"
                f"40,1.000001,10.1.0.1,10.0.0.9,{first_sport},443,6,\n"
                f"60,1.000001,10.1.0.2,10.0.0.9,{second_sport},443,6,\n"
                f"20,1.000001,10.1.0.1,10.0.0.9,{first_sport},443,6,\n",
                encoding="ascii",
            )

            rows = list(
                module.iter_packet_csv_bins(
                    input_csv,
                    port_count=160,
                    destination_key="pure-ecmp",
                )
            )

            self.assertEqual(
                module.hash_key_for_five_tuple(
                    "2001:0db8::1", "2001:0db8::2", "01000", "443", "6"
                ),
                "2001:db8::1|2001:db8::2|1000|443|6",
            )
            self.assertEqual(rows[0][f"port{first_port}_bytes"], 60)
            self.assertEqual(rows[0][f"port{second_port}_bytes"], 60)
            self.assertEqual(sum(rows[0][f"port{i}_bytes"] for i in range(160)), 120)

    def test_pure_ecmp_uses_protocol_and_all_ports(self):
        module = load_script_module()
        sip = "10.1.0.1"
        dip = "10.0.0.9"
        dport = "443"
        protocol = "6"
        candidates = module.prefix_ecmp_candidate_ports(dip, 160, 8)
        sport = next(
            str(candidate)
            for candidate in range(1_000, 65_536)
            if module.hash_five_tuple_to_port(
                sip, dip, str(candidate), dport, protocol, 160
            )
            not in candidates
        )
        pure_ecmp_port = module.hash_five_tuple_to_port(
            sip, dip, sport, dport, protocol, 160
        )
        alternate_protocol = next(
            str(candidate)
            for candidate in range(256)
            if module.hash_five_tuple_to_port(
                sip, dip, sport, dport, str(candidate), 160
            )
            != pure_ecmp_port
        )
        record = module.PacketRecord(
            "64",
            "1.000001",
            sip,
            dip,
            sport,
            dport,
            protocol,
            "",
        )

        self.assertNotIn(pure_ecmp_port, candidates)
        self.assertNotEqual(
            pure_ecmp_port,
            module.hash_five_tuple_to_port(
                sip, dip, sport, dport, alternate_protocol, 160
            ),
        )
        self.assertEqual(
            module.hash_packet_to_port(record, 160, "pure-ecmp"),
            pure_ecmp_port,
        )
        with self.assertRaisesRegex(ValueError, "must be one of"):
            module.validate_destination_key("four-tuple")

    def test_prefix_ecmp_uses_rendezvous_topk_for_destination_prefix(self):
        module = load_script_module()
        prefix = "10.0.0.0/24"
        expected = tuple(
            sorted(
                range(160),
                key=lambda port: (
                    -module.hash_key_score(f"ecmp-group|{prefix}|{port}"),
                    port,
                ),
            )[:8]
        )

        first = module.prefix_ecmp_candidate_ports("10.0.0.9", 160)
        same_prefix = module.prefix_ecmp_candidate_ports("10.0.0.200", 160)

        self.assertEqual(first, expected)
        self.assertEqual(same_prefix, expected)
        self.assertEqual(len(first), 8)
        self.assertEqual(len(set(first)), 8)

    def test_prefix_ecmp_uses_ipv4_protocol_and_ipv6_next_header(self):
        with tempfile.TemporaryDirectory() as tmpdir:
            input_csv = Path(tmpdir) / "packets.csv"
            input_csv.write_text(
                "packet_size,time,sip,dip,sport,dport,protocol,next_header\n"
                "40,1.000001,10.1.0.1,10.0.0.9,1000,443,6,17\n"
                "60,1.000001,2001:db8:1::1,2001:db8:2::9,2000,443,17,6\n",
                encoding="ascii",
            )
            module = load_script_module()
            ipv4_port = module.hash_five_tuple_to_ecmp_port(
                "10.1.0.1", "10.0.0.9", "1000", "443", "6", 160, 8
            )
            ipv6_port = module.hash_five_tuple_to_ecmp_port(
                "2001:db8:1::1", "2001:db8:2::9", "2000", "443", "6", 160, 8
            )

            rows = list(
                module.iter_packet_csv_bins(
                    input_csv,
                    port_count=160,
                    destination_key="prefix-ecmp",
                )
            )

            expected = {ipv4_port: 40, ipv6_port: 60}
            if ipv4_port == ipv6_port:
                expected = {ipv4_port: 100}
            for port, byte_count in expected.items():
                self.assertEqual(rows[0][f"port{port}_bytes"], byte_count)
            self.assertIn(
                ipv4_port,
                module.prefix_ecmp_candidate_ports("10.0.0.9", 160, 8),
            )
            self.assertIn(
                ipv6_port,
                module.prefix_ecmp_candidate_ports("2001:db8:2::9", 160, 8),
            )

    def test_five_tuple_modes_require_protocol_columns(self):
        with tempfile.TemporaryDirectory() as tmpdir:
            input_csv = Path(tmpdir) / "packets.csv"
            input_csv.write_text(
                "packet_size,time,sip,dip,sport,dport\n"
                "40,1.000001,10.1.0.1,10.0.0.9,1000,443\n",
                encoding="ascii",
            )
            module = load_script_module()

            for destination_key in ("pure-ecmp", "prefix-ecmp"):
                with self.subTest(destination_key=destination_key):
                    with self.assertRaisesRegex(ValueError, "regenerate packet.csv"):
                        list(
                            module.iter_packet_csv_bins(
                                input_csv,
                                port_count=160,
                                destination_key=destination_key,
                            )
                        )

    def test_prefix_ecmp_width_must_fit_port_count(self):
        module = load_script_module()

        with self.assertRaisesRegex(ValueError, "must not exceed"):
            module.prefix_ecmp_candidate_ports("10.0.0.9", 4, 8)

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
                for column in (f"port{i}_bytes" for i in range(32))
                if rows[0][column] != 0
            ]

            self.assertEqual(len(nonzero_ports), 1)
            self.assertEqual(rows[0][nonzero_ports[0]], 100)

    def test_complete_destination_ip_mapping_splits_addresses_in_same_prefix(self):
        with tempfile.TemporaryDirectory() as tmpdir:
            input_csv = Path(tmpdir) / "packets.csv"
            input_csv.write_text(
                "packet_size,time,sip,dip,sport,dport\n"
                "40,1.000001,10.1.0.1,10.0.0.9,1000,2000\n"
                "60,1.000001,10.1.0.2,10.0.0.200,3000,4000\n",
                encoding="ascii",
            )

            module = load_script_module()
            rows = list(
                module.iter_packet_csv_bins(
                    input_csv,
                    port_count=64,
                    destination_key="ip",
                )
            )
            nonzero_ports = [
                column
                for column in (f"port{i}_bytes" for i in range(64))
                if rows[0][column] != 0
            ]

            self.assertEqual(len(nonzero_ports), 2)
            self.assertEqual(sorted(rows[0][column] for column in nonzero_ports), [40, 60])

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
            self.assertEqual(sum(rows[0][f"port{i}_bytes"] for i in range(32)), 100)
            self.assertEqual(sum(rows[1][f"port{i}_bytes"] for i in range(32)), 80)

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
            self.assertEqual(sum(rows[0][f"port{i}_bytes"] for i in range(32)), 75)
            self.assertEqual(sum(rows[1][f"port{i}_bytes"] for i in range(32)), 80)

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
            self.assertEqual(sum(rows[0][f"port{i}_bytes"] for i in range(32)), 75)
            self.assertEqual(sum(rows[1][f"port{i}_bytes"] for i in range(32)), 75)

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
            self.assertEqual(len(rows[0]), 33)
            first_ports = [rows[0][f"port{i}_bytes"] for i in range(32)]
            second_ports = [rows[1][f"port{i}_bytes"] for i in range(32)]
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
            self.assertEqual(sum(int(rows[0][f"port{i}_bytes"]) for i in range(32)), 64)

    def test_cli_uses_default_output_name_when_output_is_omitted(self):
        with tempfile.TemporaryDirectory() as tmpdir:
            tmp_path = Path(tmpdir)
            input_csv = tmp_path / "trace.packet.csv"
            output_csv = tmp_path / "trace.single-node-backbone-10us-48port-ip.csv"
            input_csv.write_text(
                "packet_size,time,sip,dip,sport,dport\n"
                "64,2.000001,192.0.2.1,198.51.100.2,80,50000\n",
                encoding="ascii",
            )

            result = subprocess.run(
                [
                    "python3",
                    str(SCRIPT),
                    str(input_csv),
                    "--port-count",
                    "48",
                    "--bin-size-us",
                    "10",
                    "--destination-key",
                    "ip",
                ],
                check=True,
                capture_output=True,
                text=True,
            )

            self.assertTrue(output_csv.is_file())
            self.assertIn(str(output_csv), result.stdout)

    def test_cli_ip_port_mode_uses_distinct_default_output_name(self):
        with tempfile.TemporaryDirectory() as tmpdir:
            tmp_path = Path(tmpdir)
            input_csv = tmp_path / "trace.packet.csv"
            output_csv = tmp_path / "trace.single-node-backbone-10us-160port-ip-port.csv"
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
                    "--port-count",
                    "160",
                    "--bin-size-us",
                    "10",
                    "--destination-key",
                    "ip-port",
                ],
                check=True,
                capture_output=True,
                text=True,
            )

            self.assertTrue(output_csv.is_file())

    def test_cli_pure_ecmp_mode_uses_distinct_default_output_name(self):
        with tempfile.TemporaryDirectory() as tmpdir:
            tmp_path = Path(tmpdir)
            input_csv = tmp_path / "trace.packet.csv"
            output_csv = (
                tmp_path / "trace.single-node-backbone-10us-160port-pure-ecmp.csv"
            )
            input_csv.write_text(
                "packet_size,time,sip,dip,sport,dport,protocol,next_header\n"
                "64,2.000001,192.0.2.1,198.51.100.2,80,50000,6,\n",
                encoding="ascii",
            )

            subprocess.run(
                [
                    "python3",
                    str(SCRIPT),
                    str(input_csv),
                    "--port-count",
                    "160",
                    "--bin-size-us",
                    "10",
                    "--destination-key",
                    "pure-ecmp",
                ],
                check=True,
                capture_output=True,
                text=True,
            )

            self.assertTrue(output_csv.is_file())

    def test_cli_prefix_ecmp_uses_width_in_default_output_name(self):
        with tempfile.TemporaryDirectory() as tmpdir:
            tmp_path = Path(tmpdir)
            input_csv = tmp_path / "trace.packet.csv"
            output_csv = (
                tmp_path
                / "trace.single-node-backbone-10us-160port-prefix-ecmp-4way.csv"
            )
            input_csv.write_text(
                "packet_size,time,sip,dip,sport,dport,protocol,next_header\n"
                "64,2.000001,192.0.2.1,198.51.100.2,80,50000,6,\n",
                encoding="ascii",
            )

            subprocess.run(
                [
                    "python3",
                    str(SCRIPT),
                    str(input_csv),
                    "--port-count",
                    "160",
                    "--bin-size-us",
                    "10",
                    "--destination-key",
                    "prefix-ecmp",
                    "--ecmp-width",
                    "4",
                ],
                check=True,
                capture_output=True,
                text=True,
            )

            self.assertTrue(output_csv.is_file())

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

            self.assertEqual(len(reader.fieldnames), 49)
            self.assertEqual(reader.fieldnames[0], "time_us")
            self.assertEqual(reader.fieldnames[-1], "port47_bytes")
            self.assertEqual(sum(int(rows[0][f"port{i}_bytes"]) for i in range(48)), 64)

    def test_extract_source_destination_segments_uses_common_time_axis(self):
        with tempfile.TemporaryDirectory() as tmpdir:
            tmp_path = Path(tmpdir)
            input_csv = tmp_path / "packets.csv"
            output_dir = tmp_path / "segments"
            input_csv.write_text(
                "packet_size,time,sip,dip,sport,dport\n"
                "40,1.000001,10.0.0.1,10.0.0.2,1000,2000\n"
                "60,1.000001,10.0.0.1,10.0.0.3,1000,3000\n"
                "80,1.000011,10.0.0.4,10.0.0.2,4000,2000\n"
                "100,1.000021,10.0.0.1,10.0.0.2,1000,2000\n",
                encoding="ascii",
            )

            module = load_script_module()
            groups = module.extract_source_destination_segment_groups(
                path=input_csv,
                segments=[
                    {
                        "start_row_index": 0,
                        "end_row_index": 2,
                    }
                ],
                output_dir=output_dir,
                bin_size_us=10,
                port_count=4,
                destination_key="ip",
            )

            self.assertEqual(len(groups), 4)
            self.assertTrue(all(len(group) == 1 for group in groups))
            total_bytes = 0
            for group in groups:
                with group[0].open(newline="", encoding="ascii") as handle:
                    rows = list(csv.DictReader(handle))
                self.assertEqual([row["time_us"] for row in rows], ["0", "10"])
                total_bytes += sum(
                    int(row[f"port{port}_bytes"])
                    for row in rows
                    for port in range(4)
                )
            self.assertEqual(total_bytes, 180)

            source_port = module.hash_to_port("10.0.0.1", 4, "ip")
            destination_port = module.hash_to_port("10.0.0.2", 4, "ip")
            with groups[source_port][0].open(newline="", encoding="ascii") as handle:
                rows = list(csv.DictReader(handle))
            expected = 40
            if module.hash_to_port("10.0.0.3", 4, "ip") == destination_port:
                expected += 60
            self.assertEqual(
                int(rows[0][f"port{destination_port}_bytes"]), expected
            )

    def test_source_destination_ip_mapping_ignores_transport_ports(self):
        with tempfile.TemporaryDirectory() as tmpdir:
            tmp_path = Path(tmpdir)
            input_csv = tmp_path / "packets.csv"
            output_dir = tmp_path / "segments"
            input_csv.write_text(
                "packet_size,time,sip,dip,sport,dport\n"
                "40,1.000001,10.0.0.1,10.0.0.2,1000,80\n"
                "60,1.000001,10.0.0.1,10.0.0.2,2000,443\n",
                encoding="ascii",
            )

            module = load_script_module()
            groups = module.extract_source_destination_segment_groups(
                path=input_csv,
                segments=[{"start_row_index": 0, "end_row_index": 1}],
                output_dir=output_dir,
                bin_size_us=10,
                port_count=8,
                destination_key="ip",
            )

            source_port = module.hash_to_port("10.0.0.1", 8, "ip")
            destination_port = module.hash_to_port("10.0.0.2", 8, "ip")
            with groups[source_port][0].open(newline="", encoding="ascii") as handle:
                rows = list(csv.DictReader(handle))
            self.assertEqual(int(rows[0][f"port{destination_port}_bytes"]), 100)

    def test_source_destination_extraction_uses_ip_source_and_ecmp_destination_keys(self):
        with tempfile.TemporaryDirectory() as tmpdir:
            tmp_path = Path(tmpdir)
            input_csv = tmp_path / "packets.csv"
            input_csv.write_text(
                "packet_size,time,sip,dip,sport,dport,protocol,next_header\n"
                "40,1.000001,10.0.0.1,10.0.0.9,1000,80,6,\n"
                "60,1.000001,10.0.0.200,10.0.0.9,2000,443,6,\n",
                encoding="ascii",
            )
            module = load_script_module()
            record_values = [
                ("40", "1.000001", "10.0.0.1", "10.0.0.9", "1000", "80", "6", ""),
                ("60", "1.000001", "10.0.0.200", "10.0.0.9", "2000", "443", "6", ""),
            ]
            records = [module.PacketRecord(*values) for values in record_values]
            self.assertEqual(
                module.hash_key_for_ip(records[0].sip, "prefix"),
                module.hash_key_for_ip(records[1].sip, "prefix"),
            )
            source_ports = [
                module.hash_to_port(record.sip, 16, "ip")
                for record in records
            ]
            self.assertNotEqual(source_ports[0], source_ports[1])

            for destination_key in ("pure-ecmp", "prefix-ecmp"):
                with self.subTest(destination_key=destination_key):
                    groups = module.extract_source_destination_segment_groups(
                        path=input_csv,
                        segments=[{"start_row_index": 0, "end_row_index": 1}],
                        output_dir=tmp_path / destination_key,
                        bin_size_us=10,
                        port_count=16,
                        destination_key=destination_key,
                        ecmp_width=4,
                    )
                    for record, source_port in zip(records, source_ports):
                        destination_port = module.hash_packet_to_port(
                            record,
                            16,
                            destination_key,
                            4,
                        )
                        with groups[source_port][0].open(
                            newline="",
                            encoding="ascii",
                        ) as handle:
                            rows = list(csv.DictReader(handle))
                        self.assertEqual(
                            int(rows[0][f"port{destination_port}_bytes"]),
                            int(record.packet_size),
                        )
                        if destination_key == "prefix-ecmp":
                            self.assertIn(
                                destination_port,
                                module.prefix_ecmp_candidate_ports(
                                    record.dip,
                                    16,
                                    4,
                                ),
                            )

    def test_source_destination_extraction_rejects_unsorted_packet_csv(self):
        with tempfile.TemporaryDirectory() as tmpdir:
            input_csv = Path(tmpdir) / "packets.csv"
            input_csv.write_text(
                "packet_size,time,sip,dip,sport,dport\n"
                "40,1.000011,10.0.0.1,10.0.0.2,1000,2000\n"
                "60,1.000001,10.0.0.3,10.0.0.4,3000,4000\n",
                encoding="ascii",
            )

            module = load_script_module()
            with self.assertRaisesRegex(ValueError, "time-sorted"):
                module.extract_source_destination_segment_groups(
                    path=input_csv,
                    segments=[{"start_row_index": 0, "end_row_index": 2}],
                    output_dir=Path(tmpdir) / "segments",
                    bin_size_us=10,
                    port_count=4,
                )
    def test_hash_time_slice_changes_final_mapping_for_every_mode(self):
        module = load_script_module()
        record = module.PacketRecord(
            "64",
            "1.000001",
            "192.0.2.10",
            "198.51.100.20",
            "12345",
            "443",
            "6",
            "",
        )

        for destination_key in module.DESTINATION_KEY_CHOICES:
            with self.subTest(destination_key=destination_key):
                baseline = module.hash_packet_to_port(
                    record,
                    160,
                    destination_key,
                    8,
                )
                self.assertEqual(
                    baseline,
                    module.hash_packet_to_port(
                        record,
                        160,
                        destination_key,
                        8,
                        None,
                    ),
                )
                ports = {
                    module.hash_packet_to_port(
                        record,
                        160,
                        destination_key,
                        8,
                        time_slice_id,
                    )
                    for time_slice_id in range(32)
                }
                self.assertGreater(len(ports), 1)

        candidates = set(
            module.prefix_ecmp_candidate_ports(
                record.dip,
                160,
                8,
            )
        )
        mapped_ports = {
            module.hash_packet_to_port(
                record,
                160,
                "prefix-ecmp",
                8,
                time_slice_id,
            )
            for time_slice_id in range(32)
        }
        self.assertGreater(len(mapped_ports), 1)
        self.assertTrue(mapped_ports.issubset(candidates))

    def test_hash_time_slice_uses_capture_relative_boundaries(self):
        module = load_script_module()

        self.assertIsNone(module.hash_time_slice_id(1_000, 1_000, 0))
        self.assertEqual(module.hash_time_slice_id(1_000, 1_000, 100), 0)
        self.assertEqual(module.hash_time_slice_id(1_099, 1_000, 100), 0)
        self.assertEqual(module.hash_time_slice_id(1_100, 1_000, 100), 1)
        with self.assertRaisesRegex(ValueError, "non-negative"):
            module.validate_hash_time_slice_us(-1)

    def test_pure_ecmp_mapping_can_move_a_flow_between_time_slices(self):
        with tempfile.TemporaryDirectory() as tmpdir:
            input_csv = Path(tmpdir) / "packets.csv"
            module = load_script_module()
            record = module.PacketRecord(
                "64",
                "1.000000",
                "192.0.2.10",
                "198.51.100.20",
                "12345",
                "443",
                "6",
                "",
            )
            first_port = module.hash_packet_to_port(
                record,
                160,
                "pure-ecmp",
                8,
                0,
            )
            later_slice = next(
                time_slice_id
                for time_slice_id in range(1, 64)
                if module.hash_packet_to_port(
                    record,
                    160,
                    "pure-ecmp",
                    8,
                    time_slice_id,
                )
                != first_port
            )
            later_port = module.hash_packet_to_port(
                record,
                160,
                "pure-ecmp",
                8,
                later_slice,
            )
            later_time_us = later_slice * 100
            input_csv.write_text(
                "packet_size,time,sip,dip,sport,dport,protocol,next_header\n"
                "64,1.000000,192.0.2.10,198.51.100.20,12345,443,6,\n"
                f"96,1.{later_time_us:06d},192.0.2.10,198.51.100.20,"
                "12345,443,6,\n",
                encoding="ascii",
            )

            rows = list(
                module.iter_packet_csv_bins(
                    input_csv,
                    port_count=160,
                    destination_key="pure-ecmp",
                    hash_time_slice_us=100,
                )
            )

            self.assertEqual(rows[0][f"port{first_port}_bytes"], 64)
            self.assertEqual(rows[1][f"port{later_port}_bytes"], 96)
            self.assertEqual(
                sum(
                    row[f"port{port}_bytes"]
                    for row in rows
                    for port in range(160)
                ),
                160,
            )

    def test_time_slice_suffix_only_appears_when_enabled(self):
        module = load_script_module()

        self.assertEqual(
            module.default_backbone_csv_path(
                Path("trace.packet.csv"),
                400,
                160,
                "prefix-ecmp",
                8,
            ),
            Path("trace.single-node-backbone-400us-160port-prefix-ecmp-8way.csv"),
        )
        self.assertEqual(
            module.default_backbone_csv_path(
                Path("trace.packet.csv"),
                400,
                160,
                "prefix-ecmp",
                8,
                100,
            ),
            Path(
                "trace.single-node-backbone-400us-160port-"
                "prefix-ecmp-8way-timeslice-100us.csv"
            ),
        )


    def test_source_destination_extraction_hashes_both_endpoints_with_time_slice(self):
        with tempfile.TemporaryDirectory() as tmpdir:
            tmp_path = Path(tmpdir)
            input_csv = tmp_path / "packets.csv"
            output_dir = tmp_path / "segments"
            input_csv.write_text(
                "packet_size,time,sip,dip,sport,dport\n"
                "40,1.000000,192.0.2.10,198.51.100.20,12345,443\n"
                "60,1.000100,192.0.2.10,198.51.100.20,12345,443\n",
                encoding="ascii",
            )
            module = load_script_module()

            groups = module.extract_source_destination_segment_groups(
                path=input_csv,
                segments=[{"start_row_index": 0, "end_row_index": 2}],
                output_dir=output_dir,
                bin_size_us=100,
                port_count=64,
                destination_key="ip",
                hash_time_slice_us=100,
            )

            for row_index, time_slice_id, expected_bytes in (
                (0, 0, 40),
                (1, 1, 60),
            ):
                source_port = module.hash_to_port(
                    "192.0.2.10",
                    64,
                    "ip",
                    time_slice_id,
                )
                destination_port = module.hash_to_port(
                    "198.51.100.20",
                    64,
                    "ip",
                    time_slice_id,
                )
                with groups[source_port][0].open(
                    newline="",
                    encoding="ascii",
                ) as handle:
                    rows = list(csv.DictReader(handle))
                self.assertEqual(
                    int(rows[row_index][f"port{destination_port}_bytes"]),
                    expected_bytes,
                )


    def test_parallel_cli_matches_serial_output(self):
        with tempfile.TemporaryDirectory() as tmpdir:
            tmp_path = Path(tmpdir)
            input_csv = tmp_path / "packets.csv"
            serial_csv = tmp_path / "serial.csv"
            parallel_csv = tmp_path / "parallel.csv"
            packet_rows = [
                "packet_size,time,sip,dip,sport,dport,protocol,next_header"
            ]
            for packet_index in range(120):
                if packet_index < 100:
                    offset_us = packet_index
                elif packet_index < 110:
                    offset_us = 100 + packet_index - 100
                else:
                    offset_us = 200 + packet_index - 110
                packet_rows.append(
                    "64,1.{:06d},10.0.0.{},10.1.0.{},{},443,6,".format(
                        offset_us,
                        packet_index % 8 + 1,
                        packet_index % 11 + 1,
                        10_000 + packet_index,
                    )
                )
            input_csv.write_text("\n".join(packet_rows) + "\n", encoding="ascii")
            common_args = [
                "python3",
                str(SCRIPT),
                str(input_csv),
                "--port-count",
                "16",
                "--bin-size-us",
                "100",
                "--destination-key",
                "pure-ecmp",
                "--hash-time-slice-us",
                "50",
                "--zero-base-time",
            ]

            subprocess.run(
                [*common_args, "--output", str(serial_csv)],
                check=True,
                capture_output=True,
                text=True,
            )
            subprocess.run(
                [*common_args, "--output", str(parallel_csv), "--workers", "3"],
                check=True,
                capture_output=True,
                text=True,
            )

            self.assertEqual(parallel_csv.read_bytes(), serial_csv.read_bytes())
            with parallel_csv.open(newline="", encoding="ascii") as handle:
                rows = list(csv.DictReader(handle))
            self.assertEqual([int(row["time_us"]) for row in rows], [0, 100, 200])

    def test_parallel_cli_sorts_unsorted_input_automatically(self):
        with tempfile.TemporaryDirectory() as tmpdir:
            tmp_path = Path(tmpdir)
            input_csv = tmp_path / "packets.csv"
            output_csv = tmp_path / "backbone.csv"
            original = (
                "packet_size,time,sip,dip,sport,dport,protocol,next_header\n"
                "64,1.000200,10.0.0.1,10.0.0.2,1000,443,6,\n"
                "32,1.000000,10.0.0.3,10.0.0.4,1001,443,6,\n"
                "48,1.000100,10.0.0.5,10.0.0.6,1002,443,6,\n"
            )
            input_csv.write_text(original, encoding="ascii")

            result = subprocess.run(
                [
                    "python3",
                    str(SCRIPT),
                    str(input_csv),
                    "--output",
                    str(output_csv),
                    "--workers",
                    "2",
                    "--bin-size-us",
                    "100",
                    "--zero-base-time",
                ],
                check=False,
                capture_output=True,
                text=True,
            )

            self.assertEqual(result.returncode, 0, result.stderr)
            with output_csv.open(newline="", encoding="ascii") as handle:
                rows = list(csv.DictReader(handle))
            self.assertEqual([int(row["time_us"]) for row in rows], [0, 100, 200])
            self.assertEqual(input_csv.read_text(encoding="ascii"), original)
            self.assertEqual(list(tmp_path.glob(".packets.csv.sorted-*.csv")), [])

    def test_sort_check_error_includes_sort_diagnostic(self):
        with tempfile.TemporaryDirectory() as tmpdir:
            tmp_path = Path(tmpdir)
            missing_csv = tmp_path / "missing.csv"
            module = load_script_module()

            with self.assertRaisesRegex(RuntimeError, r"exit code 2: sort:"):
                with module.time_sorted_packet_csv(missing_csv, tmp_path):
                    pass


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
