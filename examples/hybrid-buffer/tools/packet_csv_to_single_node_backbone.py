#!/usr/bin/env python3

import argparse
import csv
import hashlib
from decimal import Decimal, ROUND_FLOOR
from typing import Iterable
from pathlib import Path


NUM_PORTS = 31
FIELDNAMES = ["time_us"] + [f"port{i}_bytes" for i in range(NUM_PORTS)]
REQUIRED_COLUMNS = {"packet_size", "time", "sip", "dip", "sport", "dport"}


def hash_to_port(sip: str, dip: str, sport: str, dport: str) -> int:
    digest = hashlib.sha256(f"{sip}|{dip}|{sport}|{dport}".encode("ascii")).digest()
    return int.from_bytes(digest[:8], "big") % NUM_PORTS


def time_to_us(timestamp_text: str) -> int:
    scaled = Decimal(timestamp_text) * Decimal(1_000_000)
    return int(scaled.to_integral_value(rounding=ROUND_FLOOR))


def normalize_time_bin(time_us: int, bin_size_us: int) -> int:
    return (time_us // bin_size_us) * bin_size_us


def iter_packet_csv_bins(path: Path, bin_size_us: int = 1, zero_base_time: bool = False):
    if bin_size_us <= 0:
        raise ValueError("bin_size_us must be positive")

    with path.open(newline="", encoding="ascii") as handle:
        reader = csv.DictReader(handle)
        missing = REQUIRED_COLUMNS - set(reader.fieldnames or [])
        if missing:
            raise ValueError(f"Missing required columns: {sorted(missing)}")

        current_time_us = None
        current_bucket = [0] * NUM_PORTS
        base_time_us = None
        for row in reader:
            time_us = normalize_time_bin(time_to_us(row["time"]), bin_size_us)
            port = hash_to_port(row["sip"], row["dip"], row["sport"], row["dport"])
            if zero_base_time and base_time_us is None:
                base_time_us = time_us

            if current_time_us is None:
                current_time_us = time_us
            elif time_us != current_time_us:
                output_time_us = current_time_us - base_time_us if zero_base_time else current_time_us
                output_row = {"time_us": output_time_us}
                for index, value in enumerate(current_bucket):
                    output_row[f"port{index}_bytes"] = value
                yield output_row
                current_time_us = time_us
                current_bucket = [0] * NUM_PORTS

            current_bucket[port] += int(row["packet_size"])

        if current_time_us is not None:
            output_time_us = current_time_us - base_time_us if zero_base_time else current_time_us
            output_row = {"time_us": output_time_us}
            for index, value in enumerate(current_bucket):
                output_row[f"port{index}_bytes"] = value
            yield output_row


def convert_packet_csv(
    path: Path, bin_size_us: int = 1, zero_base_time: bool = False
) -> list[dict[str, int]]:
    return list(iter_packet_csv_bins(path, bin_size_us=bin_size_us, zero_base_time=zero_base_time))


def write_output(rows: Iterable[dict[str, int]], output_path: Path, flush_every: int = 10_000) -> int:
    if flush_every <= 0:
        raise ValueError("flush_every must be positive")

    with output_path.open("w", newline="", encoding="ascii") as handle:
        writer = csv.DictWriter(handle, fieldnames=FIELDNAMES)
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
        description="Convert packet CSV into a 1us-binned single-node backbone demand table."
    )
    parser.add_argument("input_csv", type=Path, help="Input packet CSV")
    parser.add_argument("--output", type=Path, required=True, help="Output wide CSV")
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
        args.input_csv, bin_size_us=args.bin_size_us, zero_base_time=args.zero_base_time
    )
    count = write_output(rows, args.output)
    print(f"Wrote {count} rows to {args.output}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
