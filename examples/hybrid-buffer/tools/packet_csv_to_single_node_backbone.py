#!/usr/bin/env python3

import argparse
import csv
import hashlib
import ipaddress
import os
import subprocess
from functools import lru_cache
from typing import Iterable
from pathlib import Path


DEFAULT_PORT_COUNT = 32
REQUIRED_COLUMNS = {"packet_size", "time", "sip", "dip", "sport", "dport"}


def relative_port_count_for(port_count: int) -> int:
    if port_count < 2:
        raise ValueError("port_count must be at least 2")
    return port_count - 1


def port_columns_for(port_count: int) -> list[str]:
    return [f"port{i}_bytes" for i in range(relative_port_count_for(port_count))]


def fieldnames_for(port_count: int) -> list[str]:
    return ["time_us"] + port_columns_for(port_count)


def hash_key_for_dip(dip: str) -> str:
    ip = ipaddress.ip_address(dip)
    if ip.version == 4:
        return str(ipaddress.ip_network(f"{ip}/24", strict=False))
    return str(ipaddress.ip_network(f"{ip}/48", strict=False))


@lru_cache(maxsize=65_536)
def hash_to_port(dip: str, port_count: int) -> int:
    digest = hashlib.sha256(hash_key_for_dip(dip).encode("ascii")).digest()
    return int.from_bytes(digest[:8], "big") % relative_port_count_for(port_count)


def time_to_us(timestamp_text: str) -> int:
    seconds, separator, fraction = timestamp_text.partition(".")
    if not separator:
        return int(seconds) * 1_000_000
    return int(seconds) * 1_000_000 + int((fraction[:6]).ljust(6, "0"))


def normalize_time_bin(time_us: int, bin_size_us: int) -> int:
    return (time_us // bin_size_us) * bin_size_us


def iter_packet_rows(path: Path, sort_by_time: bool = True):
    """Yield packet rows in timestamp order without loading the CSV into memory."""
    process = None
    if sort_by_time:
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
        reader = csv.reader(handle)
        try:
            fieldnames = next(reader)
        except StopIteration:
            raise ValueError(f"Packet CSV is empty: {path}")
        missing = REQUIRED_COLUMNS - set(fieldnames)
        if missing:
            raise ValueError(f"Missing required columns: {sorted(missing)}")
        packet_size_index = fieldnames.index("packet_size")
        time_index = fieldnames.index("time")
        dip_index = fieldnames.index("dip")
        for row in reader:
            yield row[packet_size_index], row[time_index], row[dip_index]
    finally:
        handle.close()
        if process is not None:
            return_code = process.wait()
            if return_code != 0:
                raise RuntimeError(f"Failed to sort packet CSV by timestamp: exit code {return_code}")


def iter_packet_csv_bins(
    path: Path,
    bin_size_us: int = 1,
    zero_base_time: bool = False,
    port_count: int = DEFAULT_PORT_COUNT,
    sort_by_time: bool = True,
):
    if bin_size_us <= 0:
        raise ValueError("bin_size_us must be positive")

    port_columns = port_columns_for(port_count)
    current_time_us = None
    current_bucket = [0] * len(port_columns)
    base_time_us = None
    for packet_size, timestamp, dip in iter_packet_rows(path, sort_by_time=sort_by_time):
        time_us = normalize_time_bin(time_to_us(timestamp), bin_size_us)
        port = hash_to_port(dip, port_count)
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

        current_bucket[port] += int(packet_size)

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
) -> list[dict[str, int]]:
    return list(
        iter_packet_csv_bins(
            path,
            bin_size_us=bin_size_us,
            zero_base_time=zero_base_time,
            port_count=port_count,
            sort_by_time=sort_by_time,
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


def parse_args() -> argparse.Namespace:
    parser = argparse.ArgumentParser(
        description="Convert packet CSV into a binned single-node backbone demand table."
    )
    parser.add_argument("input_path", nargs="?", type=Path, help="Input packet CSV")
    parser.add_argument("--input", dest="input_option", type=Path, help="Input packet CSV")
    parser.add_argument("--output", type=Path, required=True, help="Output wide CSV")
    parser.add_argument(
        "--port-count",
        type=int,
        default=DEFAULT_PORT_COUNT,
        help="Number of switch ports. Output has port-count - 1 relative destination columns.",
    )
    parser.add_argument(
        "--bin-size-us",
        type=int,
        default=1,
        help="Time bin size in microseconds. Default: 1",
    )
    parser.add_argument(
        "--zero-base-time",
        action="store_true",
        help="Shift output time_us so the first emitted bin starts at 0.",
    )
    parser.add_argument(
        "--assume-time-sorted",
        action="store_true",
        help="Skip external timestamp sorting when the packet CSV is known to be ordered.",
    )
    return parser.parse_args()


def main() -> int:
    args = parse_args()
    input_path = args.input_option or args.input_path
    if input_path is None:
        raise ValueError("an input packet CSV is required")
    rows = iter_packet_csv_bins(
        input_path,
        bin_size_us=args.bin_size_us,
        zero_base_time=args.zero_base_time,
        port_count=args.port_count,
        sort_by_time=not args.assume_time_sorted,
    )
    count = write_output(rows, args.output, port_count=args.port_count)
    print(f"Wrote {count} rows to {args.output}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
