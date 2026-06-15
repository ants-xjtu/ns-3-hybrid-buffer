#!/usr/bin/env python3

import argparse
import csv
import hashlib
import ipaddress
from decimal import Decimal, ROUND_FLOOR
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


def hash_to_port(dip: str, port_count: int) -> int:
    digest = hashlib.sha256(hash_key_for_dip(dip).encode("ascii")).digest()
    return int.from_bytes(digest[:8], "big") % relative_port_count_for(port_count)


def time_to_us(timestamp_text: str) -> int:
    scaled = Decimal(timestamp_text) * Decimal(1_000_000)
    return int(scaled.to_integral_value(rounding=ROUND_FLOOR))


def normalize_time_bin(time_us: int, bin_size_us: int) -> int:
    return (time_us // bin_size_us) * bin_size_us


def iter_packet_csv_bins(
    path: Path,
    bin_size_us: int = 1,
    zero_base_time: bool = False,
    port_count: int = DEFAULT_PORT_COUNT,
):
    if bin_size_us <= 0:
        raise ValueError("bin_size_us must be positive")

    port_columns = port_columns_for(port_count)

    with path.open(newline="", encoding="ascii") as handle:
        reader = csv.DictReader(handle)
        missing = REQUIRED_COLUMNS - set(reader.fieldnames or [])
        if missing:
            raise ValueError(f"Missing required columns: {sorted(missing)}")

        current_time_us = None
        current_bucket = [0] * len(port_columns)
        base_time_us = None
        for row in reader:
            time_us = normalize_time_bin(time_to_us(row["time"]), bin_size_us)
            port = hash_to_port(row["dip"], port_count)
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

            current_bucket[port] += int(row["packet_size"])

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
) -> list[dict[str, int]]:
    return list(
        iter_packet_csv_bins(
            path,
            bin_size_us=bin_size_us,
            zero_base_time=zero_base_time,
            port_count=port_count,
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
    parser.add_argument("--input", type=Path, required=True, help="Input packet CSV")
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
    return parser.parse_args()


def main() -> int:
    args = parse_args()
    rows = iter_packet_csv_bins(
        args.input,
        bin_size_us=args.bin_size_us,
        zero_base_time=args.zero_base_time,
        port_count=args.port_count,
    )
    count = write_output(rows, args.output, port_count=args.port_count)
    print(f"Wrote {count} rows to {args.output}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
