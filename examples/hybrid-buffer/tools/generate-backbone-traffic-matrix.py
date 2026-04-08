#!/usr/bin/env python3

import argparse
import random
import sys
from pathlib import Path


def format_rate(value: float) -> str:
    text = f"{value:.6f}"
    text = text.rstrip("0").rstrip(".")
    return text if text else "0"


def parse_args() -> argparse.Namespace:
    parser = argparse.ArgumentParser(
        description="Generate a multi-epoch backbone UDP traffic matrix file."
    )
    parser.add_argument("--num-ports", type=int, required=True)
    parser.add_argument("--num-epochs", type=int, required=True)
    parser.add_argument("--epoch-duration-ms", type=int, required=True)
    parser.add_argument("--port-rate-gbps", type=float, required=True)
    parser.add_argument(
        "--mode",
        choices=["feasible", "oversubscribed_dst"],
        required=True,
    )
    parser.add_argument("--seed", type=int, required=True)
    parser.add_argument("--load", type=float, required=True)
    parser.add_argument("--output", required=True)
    return parser.parse_args()


def validate_args(args: argparse.Namespace) -> None:
    if args.num_ports <= 0:
        raise SystemExit("--num-ports must be positive")
    if args.num_epochs <= 0:
        raise SystemExit("--num-epochs must be positive")
    if args.epoch_duration_ms <= 0:
        raise SystemExit("--epoch-duration-ms must be positive")
    if args.port_rate_gbps <= 0.0:
        raise SystemExit("--port-rate-gbps must be positive")
    if not (0.0 < args.load <= 1.0):
        raise SystemExit("--load must be in (0, 1]")


def generate_feasible_epoch(
    num_ports: int, port_rate_gbps: float, load: float, rng: random.Random
) -> list[list[float]]:
    row_remaining = [port_rate_gbps * load for _ in range(num_ports)]
    col_remaining = [port_rate_gbps * load for _ in range(num_ports)]
    matrix = [[0.0 for _ in range(num_ports)] for _ in range(num_ports)]

    for src in range(num_ports):
        for dst in range(num_ports):
            if src == dst:
                continue
            cap = min(row_remaining[src], col_remaining[dst])
            if cap <= 0.0:
                continue
            value = round(rng.uniform(0.0, cap), 6)
            matrix[src][dst] = value
            row_remaining[src] -= value
            col_remaining[dst] -= value

    return matrix


def generate_oversubscribed_epoch(
    num_ports: int, port_rate_gbps: float, load: float, rng: random.Random
) -> list[list[float]]:
    row_remaining = [port_rate_gbps * load for _ in range(num_ports)]
    matrix = [[0.0 for _ in range(num_ports)] for _ in range(num_ports)]

    for src in range(num_ports):
        for dst in range(num_ports):
            if src == dst:
                continue
            cap = row_remaining[src]
            if cap <= 0.0:
                continue
            value = round(rng.uniform(0.0, cap), 6)
            matrix[src][dst] = value
            row_remaining[src] -= value

    return matrix


def generate_epoch(
    num_ports: int, port_rate_gbps: float, load: float, mode: str, rng: random.Random
) -> list[list[float]]:
    if mode == "feasible":
        return generate_feasible_epoch(num_ports, port_rate_gbps, load, rng)
    return generate_oversubscribed_epoch(num_ports, port_rate_gbps, load, rng)


def write_matrix_file(args: argparse.Namespace) -> None:
    rng = random.Random(args.seed)
    output = Path(args.output)
    output.parent.mkdir(parents=True, exist_ok=True)

    with output.open("w", encoding="ascii") as fh:
        fh.write(f"num_ports {args.num_ports}\n")
        fh.write(f"port_rate_gbps {format_rate(args.port_rate_gbps)}\n")
        fh.write(f"num_epochs {args.num_epochs}\n")
        fh.write(f"epoch_duration_ms {args.epoch_duration_ms}\n")
        fh.write(f"mode {args.mode}\n\n")

        for epoch in range(args.num_epochs):
            fh.write(f"epoch {epoch}\n")
            matrix = generate_epoch(
                args.num_ports, args.port_rate_gbps, args.load, args.mode, rng
            )
            for row in matrix:
                fh.write(" ".join(format_rate(value) for value in row))
                fh.write("\n")
            if epoch + 1 != args.num_epochs:
                fh.write("\n")


def main() -> int:
    args = parse_args()
    validate_args(args)
    write_matrix_file(args)
    return 0


if __name__ == "__main__":
    sys.exit(main())
