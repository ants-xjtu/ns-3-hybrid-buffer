#!/usr/bin/env python3

import csv
import contextlib
import importlib.util
import io
import struct
import subprocess
import tempfile
import unittest
from pathlib import Path


REPO_ROOT = Path(__file__).resolve().parents[3]
SCRIPT = REPO_ROOT / "examples/hybrid-buffer/tools/pcap_to_packet_csv.py"


def load_script_module():
    spec = importlib.util.spec_from_file_location("pcap_to_packet_csv", SCRIPT)
    module = importlib.util.module_from_spec(spec)
    assert spec.loader is not None
    spec.loader.exec_module(module)
    return module


def ethernet_frame(ethertype: int, payload: bytes) -> bytes:
    return (
        bytes.fromhex("001122334455")
        + bytes.fromhex("66778899aabb")
        + struct.pack("!H", ethertype)
        + payload
    )


def ipv4_packet(protocol: int, src: str, dst: str, transport_payload: bytes) -> bytes:
    version_ihl = 0x45
    total_length = 20 + len(transport_payload)
    header = struct.pack(
        "!BBHHHBBH4s4s",
        version_ihl,
        0,
        total_length,
        0,
        0,
        64,
        protocol,
        0,
        bytes(int(part) for part in src.split(".")),
        bytes(int(part) for part in dst.split(".")),
    )
    return header + transport_payload


def ipv6_packet(next_header: int, src: str, dst: str, transport_payload: bytes) -> bytes:
    version_tc_fl = 6 << 28
    header = struct.pack(
        "!IHBB16s16s",
        version_tc_fl,
        len(transport_payload),
        next_header,
        64,
        ipv6_bytes(src),
        ipv6_bytes(dst),
    )
    return header + transport_payload


def ipv6_bytes(address: str) -> bytes:
    import ipaddress

    return ipaddress.IPv6Address(address).packed


def udp_segment(src_port: int, dst_port: int, payload_len: int) -> bytes:
    length = 8 + payload_len
    return struct.pack("!HHHH", src_port, dst_port, length, 0) + (b"\x00" * payload_len)


def tcp_segment(src_port: int, dst_port: int, payload_len: int) -> bytes:
    data_offset = 5 << 4
    header = struct.pack("!HHIIBBHHH", src_port, dst_port, 1, 2, data_offset, 0x18, 4096, 0, 0)
    return header + (b"\x00" * payload_len)


def write_pcap(path: Path, packets: list[tuple[int, int, bytes]]) -> None:
    global_header = struct.pack(
        "<IHHIIII",
        0xA1B2C3D4,
        2,
        4,
        0,
        0,
        65535,
        1,
    )
    with path.open("wb") as handle:
        handle.write(global_header)
        for ts_sec, ts_usec, packet in packets:
            handle.write(struct.pack("<IIII", ts_sec, ts_usec, len(packet), len(packet)))
            handle.write(packet)


class PcapToPacketCsvTest(unittest.TestCase):
    def test_parse_pcap_extracts_ipv4_ipv6_tcp_udp_packets(self):
        with tempfile.TemporaryDirectory() as tmpdir:
            tmp_path = Path(tmpdir)
            pcap_path = tmp_path / "sample.pcap"

            packets = [
                (
                    10,
                    125000,
                    ethernet_frame(
                        0x0800,
                        ipv4_packet(17, "10.0.0.1", "10.0.0.2", udp_segment(1234, 4321, 5)),
                    ),
                ),
                (
                    11,
                    500,
                    ethernet_frame(
                        0x0800,
                        ipv4_packet(6, "192.0.2.1", "198.51.100.2", tcp_segment(80, 50000, 3)),
                    ),
                ),
                (
                    12,
                    42,
                    ethernet_frame(
                        0x86DD,
                        ipv6_packet(
                            17,
                            "2001:db8::1",
                            "2001:db8::2",
                            udp_segment(53, 53000, 4),
                        ),
                    ),
                ),
                (
                    13,
                    900001,
                    ethernet_frame(
                        0x86DD,
                        ipv6_packet(
                            6,
                            "2001:db8::10",
                            "2001:db8::20",
                            tcp_segment(443, 60000, 2),
                        ),
                    ),
                ),
            ]
            write_pcap(pcap_path, packets)

            module = load_script_module()
            rows = list(module.parse_pcap(pcap_path))

            self.assertEqual(
                rows,
                [
                    {
                        "packet_size": 47,
                        "time": "10.125000",
                        "sip": "10.0.0.1",
                        "dip": "10.0.0.2",
                        "sport": 1234,
                        "dport": 4321,
                        "protocol": 17,
                        "next_header": "",
                    },
                    {
                        "packet_size": 57,
                        "time": "11.000500",
                        "sip": "192.0.2.1",
                        "dip": "198.51.100.2",
                        "sport": 80,
                        "dport": 50000,
                        "protocol": 6,
                        "next_header": "",
                    },
                    {
                        "packet_size": 66,
                        "time": "12.000042",
                        "sip": "2001:db8::1",
                        "dip": "2001:db8::2",
                        "sport": 53,
                        "dport": 53000,
                        "protocol": "",
                        "next_header": 17,
                    },
                    {
                        "packet_size": 76,
                        "time": "13.900001",
                        "sip": "2001:db8::10",
                        "dip": "2001:db8::20",
                        "sport": 443,
                        "dport": 60000,
                        "protocol": "",
                        "next_header": 6,
                    },
                ],
            )

    def test_parse_pcap_reports_live_progress(self):
        class TerminalBuffer(io.StringIO):
            def isatty(self):
                return True

        with tempfile.TemporaryDirectory() as tmpdir:
            tmp_path = Path(tmpdir)
            pcap_path = tmp_path / "sample.pcap"
            packet = ethernet_frame(
                0x0800,
                ipv4_packet(17, "10.0.0.1", "10.0.0.2", udp_segment(1234, 4321, 5)),
            )
            write_pcap(pcap_path, [(10, 125000, packet)])
            stderr = TerminalBuffer()

            module = load_script_module()
            with contextlib.redirect_stderr(stderr):
                rows = list(
                    module.parse_pcap(
                        pcap_path,
                        progress=True,
                        progress_every_packets=1,
                    )
                )

            self.assertEqual(len(rows), 1)
            progress_output = stderr.getvalue()
            self.assertIn("\r[parse] sample.pcap", progress_output)
            self.assertRegex(progress_output, r"\r\[#+\] 100\.0%")
            self.assertIn("ETA", progress_output)
            self.assertEqual(progress_output.count("\n"), 1)
            for refresh in progress_output.split("\r")[1:]:
                visible = refresh.split("\033", 1)[0]
                self.assertLessEqual(len(visible), 79)

    def test_cli_writes_requested_csv(self):
        with tempfile.TemporaryDirectory() as tmpdir:
            tmp_path = Path(tmpdir)
            pcap_path = tmp_path / "sample.pcap"
            csv_path = tmp_path / "packets.csv"

            packet = ethernet_frame(
                0x0800,
                ipv4_packet(17, "172.16.1.10", "172.16.1.20", udp_segment(1000, 2000, 1)),
            )
            write_pcap(pcap_path, [(42, 7, packet)])

            result = subprocess.run(
                [
                    "python3",
                    str(SCRIPT),
                    str(pcap_path),
                    "--output",
                    str(csv_path),
                    "--progress",
                    "--progress-every-packets",
                    "1",
                ],
                check=True,
                capture_output=True,
                text=True,
            )

            with csv_path.open(newline="", encoding="ascii") as handle:
                rows = list(csv.DictReader(handle))

            self.assertEqual(
                rows,
                [
                    {
                        "packet_size": "43",
                        "time": "42.000007",
                        "sip": "172.16.1.10",
                        "dip": "172.16.1.20",
                        "sport": "1000",
                        "dport": "2000",
                        "protocol": "17",
                        "next_header": "",
                    }
                ],
            )
            self.assertIn("100.0%", result.stderr)
            self.assertIn("[parse] sample.pcap", result.stderr)


if __name__ == "__main__":
    unittest.main()
