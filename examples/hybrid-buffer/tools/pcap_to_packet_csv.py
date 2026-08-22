#!/usr/bin/env python3

import argparse
import csv
import ipaddress
import os
import struct
import sys
import time
from pathlib import Path
from typing import NamedTuple


PCAP_MAGIC = {
    b"\xd4\xc3\xb2\xa1": ("<", 1_000_000),
    b"\xa1\xb2\xc3\xd4": (">", 1_000_000),
    b"\x4d\x3c\xb2\xa1": ("<", 1_000_000_000),
    b"\xa1\xb2\x3c\x4d": (">", 1_000_000_000),
}

ETHERTYPE_VLAN = 0x8100
ETHERTYPE_QINQ = 0x88A8
ETHERTYPE_IPV4 = 0x0800
ETHERTYPE_IPV6 = 0x86DD
IPPROTO_TCP = 6
IPPROTO_UDP = 17
DEFAULT_PROGRESS_EVERY_PACKETS = 1_000_000
PROGRESS_BAR_WIDTH = 30
CSV_FIELDS = [
    "packet_size",
    "time",
    "sip",
    "dip",
    "sport",
    "dport",
    "protocol",
    "next_header",
]


class ParsedPacket(NamedTuple):
    sip: str
    dip: str
    sport: int
    dport: int
    protocol: int | None
    next_header: int | None


def format_duration(seconds: float) -> str:
    seconds = max(0, round(seconds))
    hours, remainder = divmod(seconds, 3600)
    minutes, seconds = divmod(remainder, 60)
    if hours:
        return f"{hours:d}h{minutes:02d}m{seconds:02d}s"
    if minutes:
        return f"{minutes:d}m{seconds:02d}s"
    return f"{seconds:d}s"


def terminal_line_width(stream) -> int:
    try:
        return max(1, os.get_terminal_size(stream.fileno()).columns - 1)
    except (AttributeError, OSError, ValueError):
        return 79


def report_progress_stage(message: str) -> None:
    if sys.stderr.isatty():
        line = message[: terminal_line_width(sys.stderr)]
        sys.stderr.write(f"\r{line}\033[K")
        sys.stderr.flush()
    else:
        print(message, file=sys.stderr, flush=True)


def report_progress(
    processed_bytes: int,
    total_bytes: int,
    started_at: float,
    finished: bool = False,
) -> None:
    elapsed = max(time.monotonic() - started_at, 1e-9)
    fraction = min(processed_bytes / total_bytes, 1.0) if total_bytes else 1.0
    percent = fraction * 100
    eta = elapsed * (1 - fraction) / fraction if fraction > 0 else 0
    details = f"{percent:5.1f}% ETA {format_duration(eta)}"
    max_width = terminal_line_width(sys.stderr)
    bar_width = min(PROGRESS_BAR_WIDTH, max(0, max_width - len(details) - 3))
    if bar_width >= 3:
        completed = min(bar_width, int(fraction * bar_width))
        bar = "#" * completed + "-" * (bar_width - completed)
        line = f"[{bar}] {details}"
    else:
        line = details
    line = line[:max_width]
    if sys.stderr.isatty():
        sys.stderr.write(f"\r{line}\033[K")
        if finished:
            sys.stderr.write("\n")
        sys.stderr.flush()
    elif finished:
        print(line, file=sys.stderr, flush=True)


def format_timestamp(seconds: int, fraction: int, scale: int) -> str:
    width = 9 if scale == 1_000_000_000 else 6
    return f"{seconds}.{fraction:0{width}d}"


def parse_transport_ports(payload: bytes) -> tuple[int, int] | None:
    if len(payload) < 4:
        return None
    return struct.unpack("!HH", payload[:4])


def parse_ipv4_packet(payload: bytes) -> ParsedPacket | None:
    if len(payload) < 20:
        return None
    version = payload[0] >> 4
    ihl = (payload[0] & 0x0F) * 4
    if version != 4 or ihl < 20 or len(payload) < ihl:
        return None

    protocol = payload[9]
    if protocol not in (IPPROTO_TCP, IPPROTO_UDP):
        return None

    ports = parse_transport_ports(payload[ihl:])
    if ports is None:
        return None

    src = str(ipaddress.IPv4Address(payload[12:16]))
    dst = str(ipaddress.IPv4Address(payload[16:20]))
    return ParsedPacket(src, dst, ports[0], ports[1], protocol, None)


def parse_ipv6_packet(payload: bytes) -> ParsedPacket | None:
    if len(payload) < 40:
        return None
    version = payload[0] >> 4
    if version != 6:
        return None

    next_header = payload[6]
    if next_header not in (IPPROTO_TCP, IPPROTO_UDP):
        return None

    ports = parse_transport_ports(payload[40:])
    if ports is None:
        return None

    src = str(ipaddress.IPv6Address(payload[8:24]))
    dst = str(ipaddress.IPv6Address(payload[24:40]))
    return ParsedPacket(src, dst, ports[0], ports[1], None, next_header)


def parse_ethernet_frame(frame: bytes) -> ParsedPacket | None:
    if len(frame) < 14:
        return None

    offset = 12
    ethertype = struct.unpack("!H", frame[offset : offset + 2])[0]
    offset += 2

    while ethertype in (ETHERTYPE_VLAN, ETHERTYPE_QINQ):
        if len(frame) < offset + 4:
            return None
        ethertype = struct.unpack("!H", frame[offset + 2 : offset + 4])[0]
        offset += 4

    payload = frame[offset:]
    if ethertype == ETHERTYPE_IPV4:
        return parse_ipv4_packet(payload)
    if ethertype == ETHERTYPE_IPV6:
        return parse_ipv6_packet(payload)
    return None


def parse_pcap(
    path: Path,
    progress: bool = False,
    progress_every_packets: int = DEFAULT_PROGRESS_EVERY_PACKETS,
):
    if progress_every_packets <= 0:
        raise ValueError("progress_every_packets must be positive")

    total_bytes = path.stat().st_size
    started_at = time.monotonic()
    packet_count = 0
    with path.open("rb") as handle:
        magic = handle.read(4)
        if magic not in PCAP_MAGIC:
            raise ValueError(f"Unsupported pcap format in {path}")

        endian, ts_scale = PCAP_MAGIC[magic]
        rest = handle.read(20)
        if len(rest) != 20:
            raise ValueError(f"Truncated global header in {path}")

        _version_major, _version_minor, _thiszone, _sigfigs, _snaplen, network = struct.unpack(
            f"{endian}HHIIII", rest
        )
        if network != 1:
            raise ValueError(f"Unsupported link type {network} in {path}; expected Ethernet")

        if progress:
            report_progress_stage(f"[parse] {path.name} ({total_bytes:,} bytes)")

        packet_header_struct = struct.Struct(f"{endian}IIII")
        while True:
            packet_header = handle.read(packet_header_struct.size)
            if not packet_header:
                break
            if len(packet_header) != packet_header_struct.size:
                raise ValueError(f"Truncated packet header in {path}")

            ts_sec, ts_frac, incl_len, orig_len = packet_header_struct.unpack(packet_header)
            packet_data = handle.read(incl_len)
            if len(packet_data) != incl_len:
                raise ValueError(f"Truncated packet data in {path}")

            packet_count += 1
            parsed = parse_ethernet_frame(packet_data)
            if progress and packet_count % progress_every_packets == 0:
                report_progress(
                    handle.tell(),
                    total_bytes,
                    started_at,
                )
            if parsed is None:
                continue

            yield {
                "packet_size": orig_len,
                "time": format_timestamp(ts_sec, ts_frac, ts_scale),
                "sip": parsed.sip,
                "dip": parsed.dip,
                "sport": parsed.sport,
                "dport": parsed.dport,
                "protocol": parsed.protocol if parsed.protocol is not None else "",
                "next_header": (
                    parsed.next_header if parsed.next_header is not None else ""
                ),
            }

        if progress:
            report_progress(
                handle.tell(),
                total_bytes,
                started_at,
                finished=True,
            )


def default_output_path(input_path: Path) -> Path:
    return input_path.with_suffix(".packet.csv")


def write_csv(rows, output_path: Path) -> int:
    count = 0
    with output_path.open("w", newline="", encoding="ascii") as handle:
        writer = csv.DictWriter(handle, fieldnames=CSV_FIELDS)
        writer.writeheader()
        for row in rows:
            writer.writerow(row)
            count += 1
    return count


def parse_args() -> argparse.Namespace:
    parser = argparse.ArgumentParser(
        description="Convert an Ethernet pcap file into packet-level CSV rows for IPv4/IPv6 TCP/UDP traffic."
    )
    parser.add_argument("pcap", type=Path, help="Input .pcap file")
    parser.add_argument(
        "--output",
        type=Path,
        default=None,
        help="Output CSV path. Defaults to <input>.packet.csv",
    )
    parser.add_argument(
        "--progress",
        action="store_true",
        help="Show a single-line parsing progress bar with ETA.",
    )
    parser.add_argument(
        "--progress-every-packets",
        type=int,
        default=DEFAULT_PROGRESS_EVERY_PACKETS,
        help=(
            "Refresh progress after every N scanned packets. "
            f"Default: {DEFAULT_PROGRESS_EVERY_PACKETS}"
        ),
    )
    return parser.parse_args()


def main() -> int:
    args = parse_args()
    if args.progress_every_packets <= 0:
        raise ValueError("--progress-every-packets must be positive")
    input_path = args.pcap
    output_path = args.output or default_output_path(input_path)
    row_count = write_csv(
        parse_pcap(
            input_path,
            progress=args.progress,
            progress_every_packets=args.progress_every_packets,
        ),
        output_path,
    )
    print(f"Wrote {row_count} rows to {output_path}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
