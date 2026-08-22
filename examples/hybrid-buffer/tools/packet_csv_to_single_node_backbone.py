#!/usr/bin/env python3

import argparse
import csv
import hashlib
import ipaddress
import os
import shutil
import tempfile
from concurrent.futures import ProcessPoolExecutor, as_completed
import subprocess
import sys
from contextlib import contextmanager
import time
from functools import lru_cache
from pathlib import Path
from typing import Iterable, NamedTuple


DEFAULT_PORT_COUNT = 32
DEFAULT_BIN_SIZE_US = 1
DEFAULT_PROGRESS_EVERY_ROWS = 1_000_000
DEFAULT_WORKERS = 1
PARALLEL_COPY_BUFFER_BYTES = 4 * 1024 * 1024
DEFAULT_DESTINATION_KEY = "prefix"
DEFAULT_ECMP_WIDTH = 8
DEFAULT_HASH_TIME_SLICE_US = 0
IP_KEY_CHOICES = ("prefix", "ip")
DESTINATION_KEY_CHOICES = (*IP_KEY_CHOICES, "ip-port", "pure-ecmp", "prefix-ecmp")
PROGRESS_BAR_WIDTH = 30
REQUIRED_COLUMNS = {"packet_size", "time", "sip", "dip", "sport", "dport"}


class PacketRecord(NamedTuple):
    packet_size: str
    timestamp: str
    sip: str
    dip: str
    sport: str
    dport: str
    protocol: str
    next_header: str



class PacketCsvLayout(NamedTuple):
    fieldnames: tuple[str, ...]
    packet_size_index: int
    time_index: int
    sip_index: int
    dip_index: int
    sport_index: int
    dport_index: int
    protocol_index: int | None
    next_header_index: int | None

def default_backbone_csv_path(
    packet_csv: Path,
    bin_size_us: int,
    port_count: int,
    destination_key: str = DEFAULT_DESTINATION_KEY,
    ecmp_width: int = DEFAULT_ECMP_WIDTH,
    hash_time_slice_us: int = DEFAULT_HASH_TIME_SLICE_US,
) -> Path:
    stem = packet_csv.stem
    if stem.endswith(".packet"):
        stem = stem[: -len(".packet")]
    suffix = f"single-node-backbone-{bin_size_us}us"
    if port_count != DEFAULT_PORT_COUNT:
        suffix += f"-{port_count}port"
    suffix += f"-{destination_key}"
    if destination_key == "prefix-ecmp":
        suffix += f"-{validate_ecmp_width(ecmp_width, port_count)}way"
    hash_time_slice_us = validate_hash_time_slice_us(hash_time_slice_us)
    if hash_time_slice_us:
        suffix += f"-timeslice-{hash_time_slice_us}us"
    return packet_csv.with_name(f"{stem}.{suffix}.csv")


def validate_port_count(port_count: int) -> int:
    if port_count < 2:
        raise ValueError("port_count must be at least 2")
    return port_count


def validate_ecmp_width(ecmp_width: int, port_count: int) -> int:
    validate_port_count(port_count)
    if ecmp_width <= 0:
        raise ValueError("ecmp_width must be positive")
    if ecmp_width > port_count:
        raise ValueError("ecmp_width must not exceed port_count")
    return ecmp_width


def validate_hash_time_slice_us(hash_time_slice_us: int) -> int:
    if hash_time_slice_us < 0:
        raise ValueError("hash_time_slice_us must be non-negative")
    return hash_time_slice_us


def hash_time_slice_id(
    time_us: int,
    origin_time_us: int,
    hash_time_slice_us: int = DEFAULT_HASH_TIME_SLICE_US,
) -> int | None:
    duration_us = validate_hash_time_slice_us(hash_time_slice_us)
    if duration_us == 0:
        return None
    if time_us < origin_time_us:
        raise ValueError("packet time must not precede the hash time origin")
    return (time_us - origin_time_us) // duration_us


def port_columns_for(port_count: int) -> list[str]:
    return [f"port{i}_bytes" for i in range(validate_port_count(port_count))]


def fieldnames_for(port_count: int) -> list[str]:
    return ["time_us"] + port_columns_for(port_count)


def validate_destination_key(destination_key: str) -> str:
    if destination_key not in DESTINATION_KEY_CHOICES:
        raise ValueError(
            f"destination_key must be one of {', '.join(DESTINATION_KEY_CHOICES)}"
        )
    return destination_key


def validate_ip_key(ip_key: str) -> str:
    if ip_key not in IP_KEY_CHOICES:
        raise ValueError(f"ip_key must be one of {', '.join(IP_KEY_CHOICES)}")
    return ip_key


def hash_key_for_ip(ip_text: str, ip_key: str = DEFAULT_DESTINATION_KEY) -> str:
    validate_ip_key(ip_key)
    ip = ipaddress.ip_address(ip_text)
    if ip_key == "ip":
        return ip.compressed
    if ip.version == 4:
        return str(ipaddress.ip_network(f"{ip}/24", strict=False))
    return str(ipaddress.ip_network(f"{ip}/48", strict=False))


def hash_key_for_dip(dip: str, destination_key: str = DEFAULT_DESTINATION_KEY) -> str:
    return hash_key_for_ip(dip, destination_key)


def validate_transport_port(port_text: str) -> int:
    try:
        port = int(port_text)
    except ValueError as exc:
        raise ValueError(f"invalid transport port: {port_text!r}") from exc
    if not 0 <= port <= 65_535:
        raise ValueError(f"transport port must be in [0, 65535]: {port}")
    return port


def validate_ip_protocol(protocol_text: str) -> int:
    if protocol_text == "":
        raise ValueError("IP protocol field is empty")
    try:
        protocol = int(protocol_text)
    except ValueError as exc:
        raise ValueError(f"invalid IP protocol: {protocol_text!r}") from exc
    if not 0 <= protocol <= 255:
        raise ValueError(f"IP protocol must be in [0, 255]: {protocol}")
    return protocol


def hash_key_for_destination(
    dip: str,
    dport: str,
    destination_key: str = DEFAULT_DESTINATION_KEY,
) -> str:
    validate_destination_key(destination_key)
    if destination_key == "ip-port":
        ip = ipaddress.ip_address(dip)
        return f"{ip.compressed}|{validate_transport_port(dport)}"
    return hash_key_for_ip(dip, destination_key)


def hash_key_for_four_tuple(
    sip: str,
    dip: str,
    sport: str,
    dport: str,
) -> str:
    source_ip = ipaddress.ip_address(sip)
    destination_ip = ipaddress.ip_address(dip)
    source_port = validate_transport_port(sport)
    destination_port = validate_transport_port(dport)
    return (
        f"{source_ip.compressed}|{destination_ip.compressed}|"
        f"{source_port}|{destination_port}"
    )


def hash_key_for_five_tuple(
    sip: str,
    dip: str,
    sport: str,
    dport: str,
    protocol: str | int,
) -> str:
    return (
        f"{hash_key_for_four_tuple(sip, dip, sport, dport)}|"
        f"{validate_ip_protocol(str(protocol))}"
    )


def hash_key_score(hash_key: str) -> int:
    digest = hashlib.sha256(hash_key.encode("ascii")).digest()
    return int.from_bytes(digest[:8], "big")


def hash_key_with_time_slice(hash_key: str, time_slice_id: int | None) -> str:
    if time_slice_id is None:
        return hash_key
    if time_slice_id < 0:
        raise ValueError("time_slice_id must be non-negative")
    return f"{hash_key}|time-slice={time_slice_id}"


def hash_key_to_port(hash_key: str, port_count: int) -> int:
    return hash_key_score(hash_key) % validate_port_count(port_count)


@lru_cache(maxsize=65_536)
def topk_ports_for_prefix(
    prefix: str,
    port_count: int,
    ecmp_width: int = DEFAULT_ECMP_WIDTH,
) -> tuple[int, ...]:
    width = validate_ecmp_width(ecmp_width, port_count)
    prefix_key = prefix
    ranked_ports = sorted(
        range(port_count),
        key=lambda port: (
            -hash_key_score(f"ecmp-group|{prefix_key}|{port}"),
            port,
        ),
    )
    return tuple(ranked_ports[:width])


def prefix_ecmp_candidate_ports(
    dip: str,
    port_count: int,
    ecmp_width: int = DEFAULT_ECMP_WIDTH,
) -> tuple[int, ...]:
    prefix = hash_key_for_ip(dip, "prefix")
    return topk_ports_for_prefix(prefix, port_count, ecmp_width)


@lru_cache(maxsize=65_536)
def hash_to_port(
    ip_text: str,
    port_count: int,
    destination_key: str = DEFAULT_DESTINATION_KEY,
    time_slice_id: int | None = None,
) -> int:
    return hash_key_to_port(
        hash_key_with_time_slice(
            hash_key_for_ip(ip_text, destination_key),
            time_slice_id,
        ),
        port_count,
    )


@lru_cache(maxsize=65_536)
def hash_destination_to_port(
    dip: str,
    dport: str,
    port_count: int,
    destination_key: str = DEFAULT_DESTINATION_KEY,
    time_slice_id: int | None = None,
) -> int:
    return hash_key_to_port(
        hash_key_with_time_slice(
            hash_key_for_destination(dip, dport, destination_key),
            time_slice_id,
        ),
        port_count,
    )


@lru_cache(maxsize=65_536)
def hash_five_tuple_to_port(
    sip: str,
    dip: str,
    sport: str,
    dport: str,
    protocol: str,
    port_count: int,
    time_slice_id: int | None = None,
) -> int:
    return hash_key_to_port(
        hash_key_with_time_slice(
            hash_key_for_five_tuple(sip, dip, sport, dport, protocol),
            time_slice_id,
        ),
        port_count,
    )


@lru_cache(maxsize=65_536)
def hash_five_tuple_to_ecmp_port(
    sip: str,
    dip: str,
    sport: str,
    dport: str,
    protocol: str,
    port_count: int,
    ecmp_width: int = DEFAULT_ECMP_WIDTH,
    time_slice_id: int | None = None,
) -> int:
    candidates = prefix_ecmp_candidate_ports(
        dip,
        port_count,
        ecmp_width,
    )
    flow_key = hash_key_for_five_tuple(sip, dip, sport, dport, protocol)
    flow_key = hash_key_with_time_slice(flow_key, time_slice_id)
    return candidates[hash_key_score(f"ecmp-flow|{flow_key}") % len(candidates)]


def protocol_for_record(record: PacketRecord, destination_key: str) -> int:
    ip_version = ipaddress.ip_address(record.dip).version
    field_name = "protocol" if ip_version == 4 else "next_header"
    field_value = record.protocol if ip_version == 4 else record.next_header
    if field_value == "":
        raise ValueError(
            f"{destination_key} requires a non-empty {field_name} column for {record.dip}; "
            "regenerate packet.csv from the original PCAP"
        )
    return validate_ip_protocol(field_value)


def hash_packet_to_port(
    record: PacketRecord,
    port_count: int,
    destination_key: str = DEFAULT_DESTINATION_KEY,
    ecmp_width: int = DEFAULT_ECMP_WIDTH,
    time_slice_id: int | None = None,
) -> int:
    validate_destination_key(destination_key)
    if destination_key == "pure-ecmp":
        return hash_five_tuple_to_port(
            record.sip,
            record.dip,
            record.sport,
            record.dport,
            str(protocol_for_record(record, destination_key)),
            port_count,
            time_slice_id,
        )
    if destination_key == "prefix-ecmp":
        return hash_five_tuple_to_ecmp_port(
            record.sip,
            record.dip,
            record.sport,
            record.dport,
            str(protocol_for_record(record, destination_key)),
            port_count,
            ecmp_width,
            time_slice_id,
        )
    return hash_destination_to_port(
        record.dip,
        record.dport,
        port_count,
        destination_key,
        time_slice_id,
    )


def time_to_us(timestamp_text: str) -> int:
    seconds, separator, fraction = timestamp_text.partition(".")
    if not separator:
        return int(seconds) * 1_000_000
    return int(seconds) * 1_000_000 + int((fraction[:6]).ljust(6, "0"))


def normalize_time_bin(time_us: int, bin_size_us: int) -> int:
    return (time_us // bin_size_us) * bin_size_us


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


class CountingLineIterator:
    def __init__(self, handle):
        self.handle = handle
        self.bytes_read = 0

    def __iter__(self):
        return self

    def __next__(self):
        line = next(self.handle)
        self.bytes_read += len(line)
        return line


def iter_packet_records(
    path: Path,
    sort_by_time: bool = True,
    progress: bool = False,
    progress_every_rows: int = DEFAULT_PROGRESS_EVERY_ROWS,
):
    """Yield packet rows in timestamp order without loading the CSV into memory."""
    if progress_every_rows <= 0:
        raise ValueError("progress_every_rows must be positive")

    process = None
    total_bytes = path.stat().st_size
    if sort_by_time:
        if progress:
            report_progress_stage(f"[sort] {path.name} ({total_bytes:,} bytes)")
        environment = {**os.environ, "LC_ALL": "C"}
        try:
            process = subprocess.Popen(
                ["sort", "--stable", "-t,", "-k2,2n", str(path)],
                stdout=subprocess.PIPE,
                text=True,
                encoding="ascii",
                env=environment,
            )
        except FileNotFoundError as exc:
            raise RuntimeError("The system 'sort' command is required to order packet timestamps") from exc
        assert process.stdout is not None
        handle = process.stdout
    else:
        handle = path.open(newline="", encoding="ascii")

    try:
        lines = CountingLineIterator(handle) if progress else handle
        reader = csv.reader(lines)
        try:
            fieldnames = next(reader)
        except StopIteration:
            raise ValueError(f"Packet CSV is empty: {path}")
        missing = REQUIRED_COLUMNS - set(fieldnames)
        if missing:
            raise ValueError(f"Missing required columns: {sorted(missing)}")
        packet_size_index = fieldnames.index("packet_size")
        time_index = fieldnames.index("time")
        sip_index = fieldnames.index("sip")
        dip_index = fieldnames.index("dip")
        sport_index = fieldnames.index("sport")
        dport_index = fieldnames.index("dport")
        protocol_index = fieldnames.index("protocol") if "protocol" in fieldnames else None
        next_header_index = (
            fieldnames.index("next_header") if "next_header" in fieldnames else None
        )
        started_at = time.monotonic()
        processed_rows = 0
        if progress:
            report_progress_stage(f"[parse] {path.name} ({total_bytes:,} bytes)")
        for row in reader:
            processed_rows += 1
            if progress and processed_rows % progress_every_rows == 0:
                report_progress(
                    lines.bytes_read,
                    total_bytes,
                    started_at,
                )
            yield PacketRecord(
                row[packet_size_index],
                row[time_index],
                row[sip_index],
                row[dip_index],
                row[sport_index],
                row[dport_index],
                row[protocol_index] if protocol_index is not None else "",
                row[next_header_index] if next_header_index is not None else "",
            )
        if progress:
            report_progress(
                lines.bytes_read,
                total_bytes,
                started_at,
                finished=True,
            )
    finally:
        handle.close()
        if process is not None:
            return_code = process.wait()
            if return_code != 0:
                raise RuntimeError(f"Failed to sort packet CSV by timestamp: exit code {return_code}")


def iter_packet_rows(
    path: Path,
    sort_by_time: bool = True,
    progress: bool = False,
    progress_every_rows: int = DEFAULT_PROGRESS_EVERY_ROWS,
):
    """Yield the legacy packet_size, timestamp, dip tuples."""
    for record in iter_packet_records(
        path,
        sort_by_time=sort_by_time,
        progress=progress,
        progress_every_rows=progress_every_rows,
    ):
        yield record.packet_size, record.timestamp, record.dip

def extract_source_destination_segment_groups(
    path: Path,
    segments: list[dict[str, int]],
    output_dir: Path,
    bin_size_us: int,
    port_count: int,
    destination_key: str = DEFAULT_DESTINATION_KEY,
    ecmp_width: int = DEFAULT_ECMP_WIDTH,
    sort_by_time: bool = False,
    progress: bool = False,
    progress_every_rows: int = DEFAULT_PROGRESS_EVERY_ROWS,
    hash_time_slice_us: int = DEFAULT_HASH_TIME_SLICE_US,
) -> list[list[Path]]:
    """Aggregate common packet-CSV row blocks into one segment group per source port.

    The legacy wide CSV contains one row per nonempty packet time bin. Segment row indexes
    therefore refer to the ordinal nonempty bin, not elapsed wall-clock time. Reconstructing
    that same ordinal here keeps OD extraction aligned with the existing sampler even when
    the capture has gaps.
    """
    if bin_size_us <= 0:
        raise ValueError("bin_size_us must be positive")
    validate_port_count(port_count)
    validate_destination_key(destination_key)
    if destination_key == "prefix-ecmp":
        validate_ecmp_width(ecmp_width, port_count)
    validate_hash_time_slice_us(hash_time_slice_us)
    if not segments:
        raise ValueError("at least one segment is required")

    indexed_segments = sorted(
        enumerate(segments), key=lambda item: item[1]["start_row_index"]
    )
    previous_end = -1
    for _, segment in indexed_segments:
        start = segment["start_row_index"]
        end = segment["end_row_index"]
        if start < 0 or end <= start:
            raise ValueError("segments must have non-negative, increasing row indexes")
        if start < previous_end:
            raise ValueError("segments must not overlap")
        previous_end = end

    # Keep only populated (source, bin) rows in memory. Selected traces are short, while
    # the packet input can be tens of gigabytes.
    buckets: list[dict[tuple[int, int], dict[int, int]]] = [
        {} for _ in segments
    ]
    current_packet_bin = None
    packet_bin_index = -1
    segment_cursor = 0
    hash_time_origin_us = None

    for record in iter_packet_records(
        path,
        sort_by_time=sort_by_time,
        progress=progress,
        progress_every_rows=progress_every_rows,
    ):
        packet_time_us = time_to_us(record.timestamp)
        if hash_time_origin_us is None:
            hash_time_origin_us = packet_time_us
        time_slice_id = hash_time_slice_id(
            packet_time_us,
            hash_time_origin_us,
            hash_time_slice_us,
        )
        packet_bin = normalize_time_bin(packet_time_us, bin_size_us)
        if current_packet_bin is not None and packet_bin < current_packet_bin:
            raise ValueError(
                "packet CSV must be time-sorted for source-destination extraction"
            )
        if packet_bin != current_packet_bin:
            current_packet_bin = packet_bin
            packet_bin_index += 1

        while (
            segment_cursor < len(indexed_segments)
            and packet_bin_index >= indexed_segments[segment_cursor][1]["end_row_index"]
        ):
            segment_cursor += 1
        if segment_cursor >= len(indexed_segments):
            break

        original_index, segment = indexed_segments[segment_cursor]
        if packet_bin_index < segment["start_row_index"]:
            continue

        source_port = hash_to_port(
            record.sip,
            port_count,
            "ip",
            time_slice_id,
        )
        destination_port = hash_packet_to_port(
            record,
            port_count,
            destination_key,
            ecmp_width,
            time_slice_id,
        )
        local_row = packet_bin_index - segment["start_row_index"]
        destinations = buckets[original_index].setdefault(
            (source_port, local_row), {}
        )
        destinations[destination_port] = (
            destinations.get(destination_port, 0) + int(record.packet_size)
        )

    output_dir.mkdir(parents=True, exist_ok=True)
    grouped_paths: list[list[Path]] = [[] for _ in range(port_count)]
    columns = port_columns_for(port_count)
    width = max(2, len(str(port_count - 1)))
    for source_port in range(port_count):
        for segment_index, segment in enumerate(segments):
            output_path = output_dir / (
                f"trace-{source_port:0{width}d}-segment-{segment_index:02d}.csv"
            )
            grouped_paths[source_port].append(output_path)
            row_count = segment["end_row_index"] - segment["start_row_index"]
            with output_path.open("w", newline="", encoding="ascii") as handle:
                writer = csv.DictWriter(handle, fieldnames=fieldnames_for(port_count))
                writer.writeheader()
                for local_row in range(row_count):
                    destinations = buckets[segment_index].get(
                        (source_port, local_row), {}
                    )
                    row = {
                        "time_us": (
                            segment["start_row_index"] + local_row
                        ) * bin_size_us
                    }
                    for destination_port, column in enumerate(columns):
                        row[column] = destinations.get(destination_port, 0)
                    writer.writerow(row)

    return grouped_paths


def iter_packet_csv_bins(
    path: Path,
    bin_size_us: int = 1,
    zero_base_time: bool = False,
    port_count: int = DEFAULT_PORT_COUNT,
    sort_by_time: bool = True,
    progress: bool = False,
    progress_every_rows: int = DEFAULT_PROGRESS_EVERY_ROWS,
    destination_key: str = DEFAULT_DESTINATION_KEY,
    ecmp_width: int = DEFAULT_ECMP_WIDTH,
    hash_time_slice_us: int = DEFAULT_HASH_TIME_SLICE_US,
):
    if bin_size_us <= 0:
        raise ValueError("bin_size_us must be positive")
    validate_destination_key(destination_key)
    validate_hash_time_slice_us(hash_time_slice_us)
    if destination_key == "prefix-ecmp":
        validate_ecmp_width(ecmp_width, port_count)

    port_columns = port_columns_for(port_count)
    current_time_us = None
    current_bucket = [0] * len(port_columns)
    base_time_us = None
    hash_time_origin_us = None
    for record in iter_packet_records(
        path,
        sort_by_time=sort_by_time,
        progress=progress,
        progress_every_rows=progress_every_rows,
    ):
        packet_time_us = time_to_us(record.timestamp)
        if hash_time_origin_us is None:
            hash_time_origin_us = packet_time_us
        time_slice_id = hash_time_slice_id(
            packet_time_us,
            hash_time_origin_us,
            hash_time_slice_us,
        )
        time_us = normalize_time_bin(packet_time_us, bin_size_us)
        port = hash_packet_to_port(
            record,
            port_count,
            destination_key,
            ecmp_width,
            time_slice_id,
        )
        if zero_base_time and base_time_us is None:
            base_time_us = time_us

        if current_time_us is None:
            current_time_us = time_us
        elif time_us != current_time_us:
            output_time_us = current_time_us - base_time_us if zero_base_time else current_time_us
            output_row = {"time_us": output_time_us}
            for column, value in zip(port_columns, current_bucket):
                output_row[column] = value
            yield output_row
            current_time_us = time_us
            current_bucket = [0] * len(port_columns)

        current_bucket[port] += int(record.packet_size)

    if current_time_us is not None:
        output_time_us = current_time_us - base_time_us if zero_base_time else current_time_us
        output_row = {"time_us": output_time_us}
        for column, value in zip(port_columns, current_bucket):
            output_row[column] = value
        yield output_row


def convert_packet_csv(
    path: Path,
    bin_size_us: int = 1,
    zero_base_time: bool = False,
    port_count: int = DEFAULT_PORT_COUNT,
    sort_by_time: bool = True,
    progress: bool = False,
    progress_every_rows: int = DEFAULT_PROGRESS_EVERY_ROWS,
    destination_key: str = DEFAULT_DESTINATION_KEY,
    ecmp_width: int = DEFAULT_ECMP_WIDTH,
    hash_time_slice_us: int = DEFAULT_HASH_TIME_SLICE_US,
) -> list[dict[str, int]]:
    return list(
        iter_packet_csv_bins(
            path,
            bin_size_us=bin_size_us,
            zero_base_time=zero_base_time,
            port_count=port_count,
            sort_by_time=sort_by_time,
            progress=progress,
            progress_every_rows=progress_every_rows,
            destination_key=destination_key,
            ecmp_width=ecmp_width,
            hash_time_slice_us=hash_time_slice_us,
        )
    )


def write_output(
    rows: Iterable[dict[str, int]],
    output_path: Path,
    flush_every: int = 10_000,
    port_count: int = DEFAULT_PORT_COUNT,
) -> int:
    if flush_every <= 0:
        raise ValueError("flush_every must be positive")

    with output_path.open("w", newline="", encoding="ascii") as handle:
        writer = csv.DictWriter(handle, fieldnames=fieldnames_for(port_count))
        writer.writeheader()
        count = 0
        for row in rows:
            writer.writerow(row)
            count += 1
            if count % flush_every == 0:
                handle.flush()
        handle.flush()
    return count


def packet_csv_layout(fieldnames: list[str]) -> PacketCsvLayout:
    missing = REQUIRED_COLUMNS - set(fieldnames)
    if missing:
        raise ValueError(f"Missing required columns: {sorted(missing)}")
    return PacketCsvLayout(
        tuple(fieldnames),
        fieldnames.index("packet_size"),
        fieldnames.index("time"),
        fieldnames.index("sip"),
        fieldnames.index("dip"),
        fieldnames.index("sport"),
        fieldnames.index("dport"),
        fieldnames.index("protocol") if "protocol" in fieldnames else None,
        fieldnames.index("next_header") if "next_header" in fieldnames else None,
    )


def packet_csv_sort_command(path: Path, check_only: bool = False) -> list[str]:
    command = ["sort", "-c"] if check_only else ["sort"]
    command.extend(["-s", "-t,", "-k2,2n", "--", str(path)])
    return command


@contextmanager
def time_sorted_packet_csv(
    path: Path,
    temporary_dir: Path,
    progress: bool = False,
):
    """Yield a sorted input path, creating and cleaning a temporary copy when needed."""
    environment = {**os.environ, "LC_ALL": "C"}
    if progress:
        report_progress_stage(f"[check-sort] {path.name}")
    check = subprocess.run(
        packet_csv_sort_command(path, check_only=True),
        env=environment,
        stdout=subprocess.DEVNULL,
        stderr=subprocess.PIPE,
        text=True,
        check=False,
    )
    if check.returncode == 0:
        if progress:
            report_progress_stage(f"[check-sort] {path.name}: sorted")
        yield path
        return
    if check.returncode != 1:
        diagnostic = check.stderr.strip()
        message = (
            "Failed to check packet CSV timestamp order: "
            f"exit code {check.returncode}"
        )
        if diagnostic:
            message += f": {diagnostic}"
        raise RuntimeError(message)

    temporary_dir.mkdir(parents=True, exist_ok=True)
    descriptor, temporary_name = tempfile.mkstemp(
        prefix=f".{path.name}.sorted-",
        suffix=".csv",
        dir=temporary_dir,
    )
    os.close(descriptor)
    sorted_path = Path(temporary_name)
    sort_message = f"[sort] {path.name} -> {sorted_path.name}"
    if progress:
        report_progress_stage(sort_message)
    else:
        print(sort_message, file=sys.stderr, flush=True)
    try:
        with sorted_path.open("w", encoding="ascii") as handle:
            subprocess.run(
                packet_csv_sort_command(path),
                check=True,
                stdout=handle,
                env=environment,
            )
        with sorted_path.open(newline="", encoding="ascii") as handle:
            fieldnames = next(csv.reader(handle), [])
        packet_csv_layout(fieldnames)
        yield sorted_path
    finally:
        sorted_path.unlink(missing_ok=True)


def packet_record_from_row(row: list[str], layout: PacketCsvLayout) -> PacketRecord:
    return PacketRecord(
        row[layout.packet_size_index],
        row[layout.time_index],
        row[layout.sip_index],
        row[layout.dip_index],
        row[layout.sport_index],
        row[layout.dport_index],
        row[layout.protocol_index] if layout.protocol_index is not None else "",
        row[layout.next_header_index] if layout.next_header_index is not None else "",
    )


def inspect_packet_csv(
    path: Path,
) -> tuple[PacketCsvLayout, int, int, int | None, int | None]:
    file_size = path.stat().st_size
    with path.open("rb") as handle:
        header_line = handle.readline()
        if not header_line:
            raise ValueError(f"Packet CSV is empty: {path}")
        fieldnames = next(csv.reader([header_line.decode("ascii")]))
        layout = packet_csv_layout(fieldnames)
        data_start = handle.tell()
        first_line = handle.readline()
    if not first_line:
        return layout, data_start, file_size, None, None
    first_row = next(csv.reader([first_line.decode("ascii")]))
    first_time_us = time_to_us(first_row[layout.time_index])
    return (
        layout,
        data_start,
        file_size,
        first_time_us,
        first_time_us,
    )


def iter_ascii_lines_in_range(path: Path, start: int, end: int):
    with path.open("rb") as handle:
        handle.seek(start)
        offset = start
        while offset < end:
            line = handle.readline()
            if not line:
                break
            offset += len(line)
            yield line.decode("ascii")


def find_next_bin_boundary(
    path: Path,
    nominal_offset: int,
    data_start: int,
    file_size: int,
    layout: PacketCsvLayout,
    bin_size_us: int,
) -> int:
    with path.open("rb") as handle:
        if nominal_offset <= data_start:
            handle.seek(data_start)
        else:
            handle.seek(nominal_offset - 1)
            if handle.read(1) != b"\n":
                handle.readline()

        first_line = handle.readline()
        if not first_line:
            return file_size
        first_row = next(csv.reader([first_line.decode("ascii")]))
        boundary_bin = normalize_time_bin(
            time_to_us(first_row[layout.time_index]),
            bin_size_us,
        )

        while True:
            line_start = handle.tell()
            line = handle.readline()
            if not line:
                return file_size
            row = next(csv.reader([line.decode("ascii")]))
            row_bin = normalize_time_bin(
                time_to_us(row[layout.time_index]),
                bin_size_us,
            )
            if row_bin != boundary_bin:
                return line_start


def parallel_range_boundaries(
    path: Path,
    data_start: int,
    file_size: int,
    workers: int,
    layout: PacketCsvLayout,
    bin_size_us: int,
) -> list[int]:
    if workers <= 0:
        raise ValueError("workers must be positive")
    if file_size <= data_start:
        return [data_start]
    data_bytes = file_size - data_start
    boundaries = [data_start]
    for worker_index in range(1, workers):
        nominal_offset = data_start + data_bytes * worker_index // workers
        boundaries.append(
            find_next_bin_boundary(
                path,
                nominal_offset,
                data_start,
                file_size,
                layout,
                bin_size_us,
            )
        )
    boundaries.append(file_size)
    return sorted(set(boundaries))


def write_packet_csv_range(
    path: Path,
    output_path: Path,
    start: int,
    end: int,
    layout: PacketCsvLayout,
    bin_size_us: int,
    zero_base_time: bool,
    port_count: int,
    destination_key: str,
    ecmp_width: int,
    hash_time_slice_us: int,
    hash_time_origin_us: int,
    base_time_us: int,
) -> tuple[int, int]:
    current_time_us = None
    current_bucket = [0] * port_count
    row_count = 0
    with output_path.open("w", newline="", encoding="ascii") as output_handle:
        writer = csv.writer(output_handle)
        reader = csv.reader(iter_ascii_lines_in_range(path, start, end))
        for row in reader:
            record = packet_record_from_row(row, layout)
            packet_time_us = time_to_us(record.timestamp)
            time_us = normalize_time_bin(packet_time_us, bin_size_us)
            if current_time_us is not None and time_us < current_time_us:
                raise ValueError("packet CSV must be time-sorted for parallel processing")

            time_slice_id = hash_time_slice_id(
                packet_time_us,
                hash_time_origin_us,
                hash_time_slice_us,
            )
            port = hash_packet_to_port(
                record,
                port_count,
                destination_key,
                ecmp_width,
                time_slice_id,
            )

            if current_time_us is None:
                current_time_us = time_us
            elif time_us != current_time_us:
                output_time_us = (
                    current_time_us - base_time_us
                    if zero_base_time
                    else current_time_us
                )
                writer.writerow([output_time_us, *current_bucket])
                row_count += 1
                current_time_us = time_us
                current_bucket = [0] * port_count
            current_bucket[port] += int(record.packet_size)

        if current_time_us is not None:
            output_time_us = (
                current_time_us - base_time_us
                if zero_base_time
                else current_time_us
            )
            writer.writerow([output_time_us, *current_bucket])
            row_count += 1

    return row_count, end - start


def write_parallel_output(
    input_path: Path,
    output_path: Path,
    workers: int,
    bin_size_us: int = DEFAULT_BIN_SIZE_US,
    zero_base_time: bool = False,
    port_count: int = DEFAULT_PORT_COUNT,
    progress: bool = False,
    destination_key: str = DEFAULT_DESTINATION_KEY,
    ecmp_width: int = DEFAULT_ECMP_WIDTH,
    hash_time_slice_us: int = DEFAULT_HASH_TIME_SLICE_US,
) -> int:
    if workers <= 1:
        raise ValueError("parallel output requires at least two workers")
    if bin_size_us <= 0:
        raise ValueError("bin_size_us must be positive")
    validate_port_count(port_count)
    validate_destination_key(destination_key)
    validate_hash_time_slice_us(hash_time_slice_us)
    if destination_key == "prefix-ecmp":
        validate_ecmp_width(ecmp_width, port_count)

    layout, data_start, file_size, hash_origin, base_time = inspect_packet_csv(
        input_path
    )
    if hash_origin is None or base_time is None:
        return write_output([], output_path, port_count=port_count)
    base_time = normalize_time_bin(base_time, bin_size_us)

    boundaries = parallel_range_boundaries(
        input_path,
        data_start,
        file_size,
        workers,
        layout,
        bin_size_us,
    )
    ranges = list(zip(boundaries, boundaries[1:]))
    actual_workers = len(ranges)
    started_at = time.monotonic()
    completed_bytes = 0
    total_bytes = file_size - data_start
    if progress:
        report_progress_stage(
            "[parallel] {} worker(s), {:,} bytes".format(
                actual_workers,
                total_bytes,
            )
        )

    with tempfile.TemporaryDirectory(
        prefix=".{}.parts-".format(output_path.name),
        dir=output_path.parent,
    ) as temp_dir:
        temp_root = Path(temp_dir)
        part_paths = [
            temp_root / "part-{:04d}.csv".format(index)
            for index in range(actual_workers)
        ]
        row_counts = [0] * actual_workers
        with ProcessPoolExecutor(max_workers=actual_workers) as executor:
            futures = {
                executor.submit(
                    write_packet_csv_range,
                    input_path,
                    part_paths[index],
                    start,
                    end,
                    layout,
                    bin_size_us,
                    zero_base_time,
                    port_count,
                    destination_key,
                    ecmp_width,
                    hash_time_slice_us,
                    hash_origin,
                    base_time,
                ): index
                for index, (start, end) in enumerate(ranges)
            }
            for future in as_completed(futures):
                index = futures[future]
                row_counts[index], processed_bytes = future.result()
                completed_bytes += processed_bytes
                if progress:
                    report_progress(
                        completed_bytes,
                        total_bytes,
                        started_at,
                        finished=completed_bytes >= total_bytes,
                    )

        with output_path.open("wb") as output_handle:
            header = ",".join(fieldnames_for(port_count)) + "\r\n"
            output_handle.write(header.encode("ascii"))
            for part_path in part_paths:
                with part_path.open("rb") as part_handle:
                    shutil.copyfileobj(
                        part_handle,
                        output_handle,
                        length=PARALLEL_COPY_BUFFER_BYTES,
                    )
                part_path.unlink()

    return sum(row_counts)


def parse_args() -> argparse.Namespace:
    parser = argparse.ArgumentParser(
        description="Convert packet CSV into a binned single-node backbone demand table."
    )
    parser.add_argument("input_path", nargs="?", type=Path, help="Input packet CSV")
    parser.add_argument("--input", dest="input_option", type=Path, help="Input packet CSV")
    parser.add_argument(
        "--output",
        type=Path,
        help=(
            "Output wide CSV. By default, write next to the input using the same naming "
            "scheme as pcap_to_single_node_backbone.py."
        ),
    )
    parser.add_argument(
        "--port-count",
        type=int,
        default=DEFAULT_PORT_COUNT,
        help="Number of switch ports. Output has one absolute destination column per port.",
    )
    parser.add_argument(
        "--destination-key",
        choices=DESTINATION_KEY_CHOICES,
        default=DEFAULT_DESTINATION_KEY,
        help=(
            "Destination identity used for stable port hashing: prefix uses IPv4 /24 and "
            "IPv6 /48; ip uses the complete destination address; ip-port uses the complete "
            "destination address and transport destination port; pure-ecmp hashes the ECMP "
            "five-tuple directly across all ports; prefix-ecmp selects a Top-K port group by "
            "destination prefix, then selects a member by five-tuple. "
            f"Default: {DEFAULT_DESTINATION_KEY}"
        ),
    )
    parser.add_argument(
        "--ecmp-width",
        type=int,
        default=DEFAULT_ECMP_WIDTH,
        help=(
            "Number of Rendezvous Top-K candidate ports used by prefix-ecmp. "
            f"Default: {DEFAULT_ECMP_WIDTH}"
        ),
    )
    parser.add_argument(
        "--hash-time-slice-us",
        type=int,
        default=DEFAULT_HASH_TIME_SLICE_US,
        help=(
            "Hash time-slice duration in microseconds; 0 disables time slicing. For "
            "prefix-ecmp, time slicing affects only the second-stage flow selection. "
            f"Default: {DEFAULT_HASH_TIME_SLICE_US}"
        ),
    )
    parser.add_argument(
        "--workers",
        type=int,
        default=DEFAULT_WORKERS,
        help=f"Worker processes after the automatic sort check. Default: {DEFAULT_WORKERS}",
    )

    parser.add_argument(
        "--bin-size-us",
        type=int,
        default=DEFAULT_BIN_SIZE_US,
        help=f"Time bin size in microseconds. Default: {DEFAULT_BIN_SIZE_US}",
    )
    parser.add_argument(
        "--zero-base-time",
        action="store_true",
        help="Shift output time_us so the first emitted bin starts at 0.",
    )
    parser.add_argument(
        "--progress",
        action="store_true",
        help="Show a single-line parsing progress bar with ETA.",
    )
    parser.add_argument(
        "--progress-every-rows",
        type=int,
        default=DEFAULT_PROGRESS_EVERY_ROWS,
        help=(
            "When progress is enabled, print an update every N packets. "
            f"Default: {DEFAULT_PROGRESS_EVERY_ROWS}"
        ),
    )
    return parser.parse_args()


def main() -> int:
    args = parse_args()
    input_path = args.input_option or args.input_path
    if input_path is None:
        raise ValueError("an input packet CSV is required")
    if args.progress_every_rows <= 0:
        raise ValueError("--progress-every-rows must be positive")
    if args.workers <= 0:
        raise ValueError("--workers must be positive")
    validate_hash_time_slice_us(args.hash_time_slice_us)
    output_path = args.output or default_backbone_csv_path(
        input_path,
        args.bin_size_us,
        args.port_count,
        args.destination_key,
        args.ecmp_width,
        args.hash_time_slice_us,
    )
    with time_sorted_packet_csv(
        input_path,
        output_path.parent,
        progress=args.progress,
    ) as sorted_input_path:
        if args.workers == 1:
            rows = iter_packet_csv_bins(
                sorted_input_path,
                bin_size_us=args.bin_size_us,
                zero_base_time=args.zero_base_time,
                port_count=args.port_count,
                sort_by_time=False,
                progress=args.progress,
                progress_every_rows=args.progress_every_rows,
                destination_key=args.destination_key,
                ecmp_width=args.ecmp_width,
                hash_time_slice_us=args.hash_time_slice_us,
            )
            count = write_output(rows, output_path, port_count=args.port_count)
        else:
            count = write_parallel_output(
                sorted_input_path,
                output_path,
                args.workers,
                bin_size_us=args.bin_size_us,
                zero_base_time=args.zero_base_time,
                port_count=args.port_count,
                progress=args.progress,
                destination_key=args.destination_key,
                ecmp_width=args.ecmp_width,
                hash_time_slice_us=args.hash_time_slice_us,
            )
    print(f"Wrote {count} rows to {output_path}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
