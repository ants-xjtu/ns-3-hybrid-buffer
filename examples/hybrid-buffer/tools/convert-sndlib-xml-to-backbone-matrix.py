#!/usr/bin/env python3

import argparse
import re
import sys
import xml.etree.ElementTree as ET
from pathlib import Path

NS = {"n": "http://sndlib.zib.de/network"}


def parse_args() -> argparse.Namespace:
    parser = argparse.ArgumentParser(
        description=(
            "Convert a directory of SNDlib XML demand matrices into one or more "
            "backbone UDP traffic-matrix files."
        )
    )
    parser.add_argument("--input-dir", required=True, help="Directory containing SNDlib XML files")
    parser.add_argument(
        "--output-dir",
        help="Directory for converted backbone matrix files. Defaults to <input-dir>/converted",
    )
    parser.add_argument(
        "--epochs-per-output",
        type=int,
        default=100,
        help="Number of XML epochs packed into each output file. Default: 100",
    )
    parser.add_argument(
        "--pad-final-group",
        action="store_true",
        default=True,
        help="Pad the final group with all-zero epochs up to epochs-per-output",
    )
    parser.add_argument(
        "--mode",
        choices=["feasible", "oversubscribed_dst"],
        default="oversubscribed_dst",
        help="Output backbone matrix mode. Default: oversubscribed_dst",
    )
    parser.add_argument(
        "--port-rate-gbps",
        type=float,
        default=100.0,
        help="Per-source-port line rate written into output files. Default: 100",
    )
    parser.add_argument(
        "--target-switch-load",
        type=float,
        default=None,
        help=(
            "Optional per-epoch target load ratio in (0, 1]. Each epoch total is "
            "scaled toward target_switch_load * num_ports * port_rate_gbps."
        ),
    )
    parser.add_argument(
        "--epoch-duration-us",
        type=int,
        default=None,
        help=(
            "Optional override for the emitted epoch duration in microseconds. "
            "If omitted, the script uses the SNDlib XML granularity."
        ),
    )
    parser.add_argument(
        "--min-oversubscribed-receivers",
        type=int,
        default=None,
        help=(
            "Keep only epochs where at least this many receiver columns exceed "
            "port-rate-gbps after scaling."
        ),
    )
    parser.add_argument(
        "--min-topk-oversubscribed",
        type=str,
        default=None,
        help=(
            "Keep only epochs where at least N of the top-K receiver columns exceed "
            "port-rate-gbps. Format: K:N"
        ),
    )
    return parser.parse_args()


def require(condition: bool, message: str) -> None:
    if not condition:
        raise SystemExit(message)


def validate_args(args: argparse.Namespace) -> None:
    require(args.epochs_per_output > 0, "--epochs-per-output must be positive")
    require(args.port_rate_gbps > 0.0, "--port-rate-gbps must be positive")
    if args.epoch_duration_us is not None:
        require(args.epoch_duration_us > 0, "--epoch-duration-us must be positive")
    if args.target_switch_load is not None:
        require(0.0 < args.target_switch_load <= 1.0, "--target-switch-load must be in (0, 1]")
    if args.min_oversubscribed_receivers is not None:
        require(
            args.min_oversubscribed_receivers >= 0,
            "--min-oversubscribed-receivers must be non-negative",
        )
    if args.min_topk_oversubscribed is not None:
        parse_topk_requirement(args.min_topk_oversubscribed)


def parse_topk_requirement(value: str) -> tuple[int, int]:
    match = re.fullmatch(r"\s*(\d+)\s*:\s*(\d+)\s*", value)
    require(match is not None, "--min-topk-oversubscribed must use K:N format")
    top_k = int(match.group(1))
    min_count = int(match.group(2))
    require(top_k > 0, "top-K in --min-topk-oversubscribed must be positive")
    require(min_count >= 0, "N in --min-topk-oversubscribed must be non-negative")
    require(min_count <= top_k, "N in --min-topk-oversubscribed cannot exceed K")
    return top_k, min_count


def parse_granularity_us(granularity: str) -> int:
    match = re.fullmatch(r"\s*(\d+)\s*min\s*", granularity)
    if not match:
        raise SystemExit(f"Unsupported granularity format: {granularity!r}")
    return int(match.group(1)) * 60 * 1000 * 1000


def format_float(value: float) -> str:
    text = f"{value:.12f}"
    text = text.rstrip("0").rstrip(".")
    return text if text else "0"


def zero_diagonal(matrix: list[list[float]]) -> list[list[float]]:
    normalized = [row[:] for row in matrix]
    for index in range(len(normalized)):
        normalized[index][index] = 0.0
    return normalized


def matrix_total(matrix: list[list[float]]) -> float:
    return sum(sum(row) for row in matrix)


def enforce_row_capacity(matrix: list[list[float]], port_rate_gbps: float) -> list[list[float]]:
    normalized = [row[:] for row in matrix]
    for row_index, row in enumerate(normalized):
        row_sum = sum(row)
        if row_sum <= port_rate_gbps or row_sum == 0.0:
            continue
        factor = port_rate_gbps / row_sum
        normalized[row_index] = [value * factor for value in row]
    return normalized


def enforce_feasible_capacity(
    matrix: list[list[float]], port_rate_gbps: float, iterations: int = 8
) -> list[list[float]]:
    normalized = [row[:] for row in matrix]
    size = len(normalized)
    for _ in range(iterations):
        changed = False
        for row_index, row in enumerate(normalized):
            row_sum = sum(row)
            if row_sum <= port_rate_gbps or row_sum == 0.0:
                continue
            factor = port_rate_gbps / row_sum
            normalized[row_index] = [value * factor for value in row]
            changed = True
        for col_index in range(size):
            col_sum = sum(normalized[row][col_index] for row in range(size))
            if col_sum <= port_rate_gbps or col_sum == 0.0:
                continue
            factor = port_rate_gbps / col_sum
            for row in range(size):
                normalized[row][col_index] *= factor
            changed = True
        if not changed:
            break
    return normalized


def scale_epoch_matrix(
    matrix: list[list[float]],
    port_rate_gbps: float,
    target_switch_load: float | None,
    mode: str,
) -> list[list[float]]:
    normalized = zero_diagonal(matrix)
    raw_total = matrix_total(normalized)
    if raw_total == 0.0:
        return normalized

    if target_switch_load is not None:
        target_total = target_switch_load * len(normalized) * port_rate_gbps
        factor = target_total / raw_total
        normalized = [[value * factor for value in row] for row in normalized]

    if mode == "feasible":
        return enforce_feasible_capacity(normalized, port_rate_gbps)
    return enforce_row_capacity(normalized, port_rate_gbps)


def receiver_column_sums(matrix: list[list[float]]) -> list[float]:
    size = len(matrix)
    return [sum(matrix[row][col] for row in range(size)) for col in range(size)]


def summarize_receivers(
    matrix: list[list[float]], port_rate_gbps: float, topk_requirement: tuple[int, int] | None
) -> dict[str, int]:
    col_sums = receiver_column_sums(matrix)
    oversubscribed_count = sum(1 for value in col_sums if value > port_rate_gbps)

    topk_oversubscribed = 0
    if topk_requirement is not None:
        top_k, _ = topk_requirement
        top_values = sorted(col_sums, reverse=True)[:top_k]
        topk_oversubscribed = sum(1 for value in top_values if value > port_rate_gbps)

    return {
        "oversubscribed_receivers": oversubscribed_count,
        "topk_oversubscribed": topk_oversubscribed,
    }


def epoch_passes_filters(
    summary: dict[str, int],
    min_oversubscribed_receivers: int | None,
    topk_requirement: tuple[int, int] | None,
) -> bool:
    if (
        min_oversubscribed_receivers is not None
        and summary["oversubscribed_receivers"] < min_oversubscribed_receivers
    ):
        return False
    if topk_requirement is not None and summary["topk_oversubscribed"] < topk_requirement[1]:
        return False
    return True


def load_xml_matrix(path: Path):
    root = ET.parse(path).getroot()

    granularity_text = root.findtext(".//n:meta/n:granularity", namespaces=NS)
    require(granularity_text is not None, f"Missing granularity in {path}")

    nodes = root.findall(".//n:networkStructure/n:nodes/n:node", NS)
    node_ids = [node.attrib["id"] for node in nodes]
    require(node_ids, f"No nodes found in {path}")
    node_index = {node_id: idx for idx, node_id in enumerate(node_ids)}

    n = len(node_ids)
    matrix = [[0.0 for _ in range(n)] for _ in range(n)]

    demands = root.findall(".//n:demands/n:demand", NS)
    for demand in demands:
        src = demand.find("n:source", NS)
        dst = demand.find("n:target", NS)
        value = demand.find("n:demandValue", NS)
        require(src is not None and src.text, f"Demand missing source in {path}")
        require(dst is not None and dst.text, f"Demand missing target in {path}")
        require(value is not None and value.text, f"Demand missing demandValue in {path}")

        src_id = src.text.strip()
        dst_id = dst.text.strip()
        require(src_id in node_index, f"Unknown source node {src_id!r} in {path}")
        require(dst_id in node_index, f"Unknown target node {dst_id!r} in {path}")
        if src_id == dst_id:
            continue
        demand_value_gbps = float(value.text.strip()) / 1000.0
        require(demand_value_gbps >= 0.0, f"Negative demand in {path}")
        matrix[node_index[src_id]][node_index[dst_id]] = demand_value_gbps

    return node_ids, parse_granularity_us(granularity_text), matrix


def write_output(
    output_path: Path,
    num_ports: int,
    port_rate_gbps: float,
    epoch_duration_us: int,
    mode: str,
    matrices: list[list[list[float]]],
) -> None:
    with output_path.open("w", encoding="ascii") as fh:
        fh.write(f"num_ports {num_ports}\n")
        fh.write(f"port_rate_gbps {format_float(port_rate_gbps)}\n")
        fh.write(f"num_epochs {len(matrices)}\n")
        fh.write(f"epoch_duration_us {epoch_duration_us}\n")
        fh.write(f"mode {mode}\n\n")

        for epoch_index, matrix in enumerate(matrices):
            fh.write(f"epoch {epoch_index}\n")
            for row in matrix:
                fh.write(" ".join(format_float(value) for value in row))
                fh.write("\n")
            if epoch_index + 1 != len(matrices):
                fh.write("\n")


def main() -> int:
    args = parse_args()
    validate_args(args)
    input_dir = Path(args.input_dir)
    require(input_dir.is_dir(), f"Input directory does not exist: {input_dir}")
    output_dir = Path(args.output_dir) if args.output_dir else input_dir / "converted"

    xml_files = sorted(input_dir.glob("*.xml"))
    require(xml_files, f"No XML files found in {input_dir}")

    first_nodes, source_epoch_duration_us, first_matrix = load_xml_matrix(xml_files[0])
    num_ports = len(first_nodes)
    epoch_duration_us = (
        args.epoch_duration_us if args.epoch_duration_us is not None else source_epoch_duration_us
    )
    topk_requirement = (
        parse_topk_requirement(args.min_topk_oversubscribed)
        if args.min_topk_oversubscribed is not None
        else None
    )
    matrices = []
    epoch_summaries = []

    first_scaled_matrix = scale_epoch_matrix(
        first_matrix,
        args.port_rate_gbps,
        args.target_switch_load,
        args.mode,
    )
    matrices.append(first_scaled_matrix)
    epoch_summaries.append(summarize_receivers(first_scaled_matrix, args.port_rate_gbps, topk_requirement))

    for xml_path in xml_files[1:]:
        node_ids, file_epoch_duration_us, matrix = load_xml_matrix(xml_path)
        require(
            node_ids == first_nodes,
            f"Node ordering mismatch in {xml_path}",
        )
        require(
            file_epoch_duration_us == source_epoch_duration_us,
            f"Granularity mismatch in {xml_path}",
        )
        scaled_matrix = scale_epoch_matrix(
            matrix,
            args.port_rate_gbps,
            args.target_switch_load,
            args.mode,
        )
        matrices.append(scaled_matrix)
        epoch_summaries.append(
            summarize_receivers(scaled_matrix, args.port_rate_gbps, topk_requirement)
        )

    filtered_matrices = []
    kept_epoch_indices = []
    for epoch_index, (matrix, summary) in enumerate(zip(matrices, epoch_summaries)):
        if epoch_passes_filters(
            summary, args.min_oversubscribed_receivers, topk_requirement
        ):
            filtered_matrices.append(matrix)
            kept_epoch_indices.append(epoch_index)

    zero_matrix = [[0.0 for _ in range(num_ports)] for _ in range(num_ports)]
    output_dir.mkdir(parents=True, exist_ok=True)
    print(f"input_dir={input_dir}")
    print(f"output_dir={output_dir}")
    print(f"num_ports={num_ports}")
    print(f"num_xml_epochs={len(xml_files)}")
    print(f"port_rate_gbps={format_float(args.port_rate_gbps)}")
    print(
        "target_switch_load="
        + ("none" if args.target_switch_load is None else format_float(args.target_switch_load))
    )
    print(f"mode={args.mode}")
    if args.min_oversubscribed_receivers is not None:
        print(f"min_oversubscribed_receivers={args.min_oversubscribed_receivers}")
    if topk_requirement is not None:
        print(f"min_topk_oversubscribed={topk_requirement[0]}:{topk_requirement[1]}")
    print(f"kept_epochs={len(filtered_matrices)}/{len(matrices)}")
    print(f"filtered_epochs={len(matrices) - len(filtered_matrices)}")

    for epoch_index, summary in enumerate(epoch_summaries):
        print(
            f"epoch {epoch_index} oversubscribed_receivers={summary['oversubscribed_receivers']}"
            f" topk_oversubscribed={summary['topk_oversubscribed']}"
        )

    for group_index, start in enumerate(range(0, len(filtered_matrices), args.epochs_per_output)):
        group = filtered_matrices[start : start + args.epochs_per_output]
        if len(group) < args.epochs_per_output and args.pad_final_group:
            group = group + [zero_matrix for _ in range(args.epochs_per_output - len(group))]

        output_path = output_dir / f"part-{group_index:03d}.txt"
        write_output(
            output_path,
            num_ports,
            args.port_rate_gbps,
            epoch_duration_us,
            args.mode,
            group,
        )
        end = min(start + args.epochs_per_output, len(filtered_matrices)) - 1
        if end >= start:
            kept_start = kept_epoch_indices[start]
            kept_end = kept_epoch_indices[end]
            print(f"{output_path} kept_input_epochs={kept_start}-{kept_end}")
        else:
            print(f"{output_path} kept_input_epochs=none")

    return 0


if __name__ == "__main__":
    sys.exit(main())
