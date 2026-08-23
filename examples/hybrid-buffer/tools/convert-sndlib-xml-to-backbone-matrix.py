#!/usr/bin/env python3

import argparse
import math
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
    parser.add_argument("--input-dir", required=True, help="Directory scanned for SNDlib XML files when --input-file-list is omitted")
    parser.add_argument(
        "--input-file-list",
        type=Path,
        default=None,
        help=(
            "Optional newline-delimited list of XML paths to convert; relative paths resolve from the current working directory. "
            "When set, only these files are read, in list order."
        ),
    )
    parser.add_argument(
        "--prefix-isolated-port-count",
        type=int,
        default=0,
        help=(
            "Reduce digit-suffixed hosts into this many prefix-isolated logical ports. "
            "0 preserves all input ports."
        ),
    )
    parser.add_argument(
        "--target-port-count",
        type=int,
        default=0,
        help=(
            "Target logical-port count. Smaller values reduce nodes according to "
            "--reduction-method; larger values recursively split matrix rows and columns. "
            "0 preserves the source-node count."
        ),
    )
    parser.add_argument(
        "--reduction-method",
        choices=["drop-coldest", "aggregate"],
        default="drop-coldest",
        help=(
            "Reduction used when --target-port-count is smaller than the source-node "
            "count. drop-coldest keeps the hottest nodes and removes the rest; "
            "aggregate uses the communication-aware balanced mapping. Default: "
            "drop-coldest"
        ),
    )
    parser.add_argument(
        "--split-alpha",
        type=float,
        default=0.8,
        help=(
            "Fraction assigned to the top sub-row and sub-column after each recursive "
            "split. The bottom pair receives the remainder. Must be in [0.5, 1]. "
            "Default: 0.8"
        ),
    )
    parser.add_argument(
        "--split-selection",
        choices=["heat", "receive"],
        default="heat",
        help=(
            "Node ranking used within the shallowest recursive split level: heat "
            "uses outgoing plus incoming traffic; receive uses incoming traffic only. "
            "Default: heat"
        ),
    )
    parser.add_argument(
        "--host-node-id-regex",
        default=None,
        help=(
            "Optional regular expression. When set, retain only nodes whose IDs fully match it "
            "as traffic-matrix hosts; demands involving other nodes are ignored."
        ),
    )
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
        "--aggregate-epochs",
        action="store_true",
        help=(
            "Sum consecutive raw demand epochs, then scale the merged demand into one epoch. "
            "Use --aggregate-epoch-count to set the group size."
        ),
    )
    parser.add_argument(
        "--aggregate-epoch-count",
        type=int,
        default=1,
        help=(
            "Number of consecutive raw demand epochs summed per output epoch when --aggregate-epochs "
            "is set. Default: 1"
        ),
    )
    parser.add_argument(
        "--pad-final-group",
        action="store_true",
        default=True,
        help="Pad the final group with all-zero epochs up to epochs-per-output",
    )
    parser.add_argument(
        "--mode",
        choices=[
            "feasible",
            "oversubscribed_dst",
            "balanced_incast",
            "demand_weighted",
            "demand_fitted",
            "zipf_incast",
        ],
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
        "--zipf-alpha",
        type=float,
        default=0.8,
        help=(
            "Zipf exponent for zipf_incast's per-source destination ranks. "
            "Default: 0.8"
        ),
    )
    parser.add_argument(
        "--uniform-mix",
        type=float,
        default=0.0,
        help=(
            "Uniform-prior weight for demand_weighted and demand_fitted in [0, 1]. "
            "Default: 0.0"
        ),
    )
    parser.add_argument(
        "--destination-uniform-mix",
        type=float,
        default=0.0,
        help=(
            "Destination-share smoothing weight for demand_fitted in [0, 1]. "
            "Default: 0.0"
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


def input_xml_files(input_dir: Path, input_file_list: Path | None) -> list[Path]:
    if input_file_list is None:
        xml_files = sorted(input_dir.glob("*.xml"))
        require(xml_files, f"No XML files found in {input_dir}")
        return xml_files

    xml_files: list[Path] = []
    seen_paths: set[Path] = set()
    for line_number, line in enumerate(input_file_list.read_text(encoding="utf-8").splitlines(), start=1):
        entry = line.strip()
        if not entry:
            continue
        xml_path = Path(entry)
        if not xml_path.is_absolute():
            xml_path = Path.cwd() / xml_path
        require(xml_path.suffix == ".xml", f"Input file list entry is not an XML file: {entry}")
        require(xml_path.is_file(), f"Input XML file does not exist: {xml_path}")
        xml_path = xml_path.resolve()
        require(xml_path not in seen_paths, f"Duplicate input file list entry: {xml_path}")
        seen_paths.add(xml_path)
        xml_files.append(xml_path)

    require(xml_files, f"No XML files listed in {input_file_list}")
    return xml_files


def validate_args(args: argparse.Namespace) -> None:
    require(args.epochs_per_output > 0, "--epochs-per-output must be positive")
    require(args.aggregate_epoch_count > 0, "--aggregate-epoch-count must be positive")
    if args.aggregate_epochs:
        require(
            args.aggregate_epoch_count >= 2,
            "--aggregate-epoch-count must be at least 2 with --aggregate-epochs",
        )
        require(
            args.epochs_per_output == 1,
            "--epochs-per-output must be 1 with --aggregate-epochs",
        )
    else:
        require(
            args.aggregate_epoch_count == 1,
            "--aggregate-epoch-count requires --aggregate-epochs",
        )
    require(args.prefix_isolated_port_count >= 0, "--prefix-isolated-port-count must be non-negative")
    require(args.target_port_count >= 0, "--target-port-count must be non-negative")
    require(
        math.isfinite(args.split_alpha) and 0.5 <= args.split_alpha <= 1.0,
        "--split-alpha must be a finite value in [0.5, 1]",
    )
    require(args.port_rate_gbps > 0.0, "--port-rate-gbps must be positive")
    if args.epoch_duration_us is not None:
        require(args.epoch_duration_us > 0, "--epoch-duration-us must be positive")
    if args.target_switch_load is not None:
        require(0.0 < args.target_switch_load <= 1.0, "--target-switch-load must be in (0, 1]")
    if args.mode in {"balanced_incast", "demand_weighted", "demand_fitted", "zipf_incast"}:
        require(
            args.target_switch_load is not None,
            f"--mode {args.mode} requires --target-switch-load",
        )
    require(args.zipf_alpha >= 0.0, "--zipf-alpha must be non-negative")
    require(0.0 <= args.uniform_mix <= 1.0, "--uniform-mix must be in [0, 1]")
    require(
        0.0 <= args.destination_uniform_mix <= 1.0,
        "--destination-uniform-mix must be in [0, 1]",
    )
    if args.host_node_id_regex is not None:
        try:
            re.compile(args.host_node_id_regex)
        except re.error as error:
            raise SystemExit(f"Invalid --host-node-id-regex: {error}") from error
    if args.input_file_list is not None:
        require(args.input_file_list.is_file(), f"Input file list does not exist: {args.input_file_list}")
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
    match = re.fullmatch(
        r"\s*(\d+)\s*(min|mins|minute|minutes|h|hour|hours)\s*",
        granularity,
        flags=re.IGNORECASE,
    )
    if not match:
        raise SystemExit(f"Unsupported granularity format: {granularity!r}")

    seconds_per_unit = 3600 if match.group(2).lower().startswith("h") else 60
    return int(match.group(1)) * seconds_per_unit * 1000 * 1000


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


def balance_destination_incast(
    matrix: list[list[float]], port_rate_gbps: float, target_switch_load: float
) -> list[list[float]]:
    normalized = zero_diagonal(matrix)
    raw_total = matrix_total(normalized)
    if raw_total == 0.0:
        return normalized

    size = len(normalized)
    destination_weights = receiver_column_sums(normalized)
    source_budget_gbps = target_switch_load * port_rate_gbps
    balanced = [[0.0 for _ in range(size)] for _ in range(size)]

    for src in range(size):
        row_weight_total = raw_total - destination_weights[src]
        for dst in range(size):
            if src == dst:
                continue
            if row_weight_total == 0.0:
                balanced[src][dst] = source_budget_gbps / (size - 1)
            else:
                balanced[src][dst] = source_budget_gbps * destination_weights[dst] / row_weight_total

    return balanced


def zipf_receiver_weights(matrix: list[list[float]], alpha: float) -> list[float]:
    raw_receivers = receiver_column_sums(matrix)
    ranked_ports = sorted(range(len(raw_receivers)), key=lambda port: (-raw_receivers[port], port))
    weights = [0.0 for _ in raw_receivers]
    for rank, port in enumerate(ranked_ports, start=1):
        weights[port] = 1.0 / (rank**alpha)
    return weights


def balance_to_row_and_column_targets(
    column_weights: list[float], source_budget_gbps: float, iterations: int = 64
) -> list[list[float]]:
    size = len(column_weights)
    total_weight = sum(column_weights)
    if size <= 1 or total_weight == 0.0:
        return [[0.0 for _ in range(size)] for _ in range(size)]

    target_columns = [size * source_budget_gbps * weight / total_weight for weight in column_weights]
    balanced = [[0.0 for _ in range(size)] for _ in range(size)]
    for src in range(size):
        for dst in range(size):
            if src != dst:
                balanced[src][dst] = column_weights[dst]

    for _ in range(iterations):
        for src, row in enumerate(balanced):
            row_sum = sum(row)
            if row_sum == 0.0:
                continue
            factor = source_budget_gbps / row_sum
            for dst in range(size):
                balanced[src][dst] *= factor

        for dst in range(size):
            col_sum = sum(balanced[src][dst] for src in range(size))
            if col_sum == 0.0:
                continue
            factor = target_columns[dst] / col_sum
            for src in range(size):
                balanced[src][dst] *= factor

    return balanced


def balance_zipf_incast(
    matrix: list[list[float]], port_rate_gbps: float, target_switch_load: float, alpha: float
) -> list[list[float]]:
    normalized = zero_diagonal(matrix)
    if matrix_total(normalized) == 0.0:
        return normalized

    size = len(normalized)
    source_budget_gbps = target_switch_load * port_rate_gbps
    balanced = [[0.0 for _ in range(size)] for _ in range(size)]

    for src, row in enumerate(normalized):
        # Rank all non-self destinations by their SNDlib demand. Missing demands
        # are zero and therefore follow explicit demands; destination index makes
        # equal demands deterministic. Including zero-demand destinations ensures
        # every source port reaches its requested load.
        ranked_destinations = sorted(
            (dst for dst in range(size) if dst != src),
            key=lambda dst: (-row[dst], dst),
        )
        if not ranked_destinations:
            continue

        weights = [1.0 / (rank**alpha) for rank in range(1, len(ranked_destinations) + 1)]
        weight_total = sum(weights)
        for dst, weight in zip(ranked_destinations, weights):
            balanced[src][dst] = source_budget_gbps * weight / weight_total

    return balanced


def balance_demand_weighted(
    matrix: list[list[float]],
    port_rate_gbps: float,
    target_switch_load: float,
    uniform_mix: float = 0.0,
) -> list[list[float]]:
    """Give every source its budget while preserving original OD proportions."""
    normalized = zero_diagonal(matrix)
    if matrix_total(normalized) == 0.0:
        return normalized

    size = len(normalized)
    source_budget_gbps = target_switch_load * port_rate_gbps
    balanced = [[0.0 for _ in range(size)] for _ in range(size)]
    for src, row in enumerate(normalized):
        row_weight_total = sum(row)
        for dst in range(size):
            if src == dst:
                continue
            if row_weight_total == 0.0:
                raw_weight = 1.0 / (size - 1)
            else:
                raw_weight = row[dst] / row_weight_total
            balanced[src][dst] = source_budget_gbps * (
                (1.0 - uniform_mix) * raw_weight + uniform_mix / (size - 1)
            )
    return balanced


def balance_demand_fitted(
    matrix: list[list[float]],
    port_rate_gbps: float,
    target_switch_load: float,
    uniform_mix: float = 0.0,
    destination_uniform_mix: float = 0.0,
) -> list[list[float]]:
    """Fit the raw OD matrix to fixed source budgets using iterative proportional fitting."""
    normalized = zero_diagonal(matrix)
    raw_total = matrix_total(normalized)
    if raw_total == 0.0:
        return normalized

    size = len(normalized)
    source_budget_gbps = target_switch_load * port_rate_gbps
    uniform_value = raw_total / (size * (size - 1))
    # Keep negligible all-OD support when destination smoothing gives a raw-zero
    # destination a positive target.
    prior_uniform_mix = max(uniform_mix, 1e-12 if destination_uniform_mix > 0.0 else 0.0)
    prior = [[0.0 for _ in range(size)] for _ in range(size)]
    for src in range(size):
        for dst in range(size):
            if src != dst:
                prior[src][dst] = (
                    (1.0 - prior_uniform_mix) * normalized[src][dst]
                    + prior_uniform_mix * uniform_value
                )
        if sum(prior[src]) == 0.0:
            for dst in range(size):
                if src != dst:
                    prior[src][dst] = uniform_value

    raw_target_columns = [
        source_budget_gbps * size * sum(normalized[src][dst] for src in range(size)) / raw_total
        for dst in range(size)
    ]
    target_columns = [
        (1.0 - destination_uniform_mix) * target_column
        + destination_uniform_mix * source_budget_gbps
        for target_column in raw_target_columns
    ]
    fitted = [row[:] for row in prior]
    tolerance = 1e-10 * source_budget_gbps

    for _ in range(10000):
        for src, row in enumerate(fitted):
            row_sum = sum(row)
            require(row_sum > 0.0, f"demand_fitted has no usable destination for source {src}")
            factor = source_budget_gbps / row_sum
            for dst in range(size):
                row[dst] *= factor

        for dst, target_column in enumerate(target_columns):
            column_sum = sum(fitted[src][dst] for src in range(size))
            if target_column == 0.0:
                for src in range(size):
                    fitted[src][dst] = 0.0
                continue
            require(column_sum > 0.0, f"demand_fitted cannot supply destination {dst}")
            factor = target_column / column_sum
            for src in range(size):
                fitted[src][dst] *= factor

        row_error = max(abs(sum(row) - source_budget_gbps) for row in fitted)
        column_error = max(
            abs(sum(fitted[src][dst] for src in range(size)) - target_columns[dst])
            for dst in range(size)
        )
        if max(row_error, column_error) <= tolerance:
            return fitted

    raise SystemExit(
        "demand_fitted IPF did not converge; increase --uniform-mix to give every OD pair support"
    )


def scale_epoch_matrix(
    matrix: list[list[float]],
    port_rate_gbps: float,
    target_switch_load: float | None,
    mode: str,
    zipf_alpha: float,
    uniform_mix: float,
    destination_uniform_mix: float,
) -> list[list[float]]:
    normalized = zero_diagonal(matrix)
    raw_total = matrix_total(normalized)
    if raw_total == 0.0:
        return normalized
    if mode == "balanced_incast":
        require(target_switch_load is not None, "--mode balanced_incast requires --target-switch-load")
        return balance_destination_incast(normalized, port_rate_gbps, target_switch_load)
    if mode == "demand_weighted":
        require(target_switch_load is not None, "--mode demand_weighted requires --target-switch-load")
        return balance_demand_weighted(
            normalized, port_rate_gbps, target_switch_load, uniform_mix
        )
    if mode == "demand_fitted":
        require(target_switch_load is not None, "--mode demand_fitted requires --target-switch-load")
        return balance_demand_fitted(
            normalized,
            port_rate_gbps,
            target_switch_load,
            uniform_mix,
            destination_uniform_mix,
        )
    if mode == "zipf_incast":
        require(target_switch_load is not None, "--mode zipf_incast requires --target-switch-load")
        return balance_zipf_incast(normalized, port_rate_gbps, target_switch_load, zipf_alpha)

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


def node_id_sort_key(node_id: str) -> list[tuple[int, int | str]]:
    return [
        (0, int(part)) if part.isdigit() else (1, part)
        for part in re.split(r"(\d+)", node_id)
    ]


def load_xml_matrix(path: Path, host_node_id_pattern: re.Pattern | None = None):
    root = ET.parse(path).getroot()

    granularity_text = root.findtext(".//n:meta/n:granularity", namespaces=NS)
    require(granularity_text is not None, f"Missing granularity in {path}")

    nodes = root.findall(".//n:networkStructure/n:nodes/n:node", NS)
    all_node_ids = [node.attrib["id"] for node in nodes]
    require(all_node_ids, f"No nodes found in {path}")
    all_node_id_set = set(all_node_ids)
    node_ids = (
        [node_id for node_id in all_node_ids if host_node_id_pattern.fullmatch(node_id)]
        if host_node_id_pattern is not None
        else all_node_ids
    )
    require(node_ids, f"No host nodes selected in {path}")
    # SNDlib snapshots may declare the same nodes in a different XML order.
    # Use a stable order so matrix rows and columns retain their meaning across epochs.
    node_ids = sorted(node_ids, key=node_id_sort_key)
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
        require(src_id in all_node_id_set, f"Unknown source node {src_id!r} in {path}")
        require(dst_id in all_node_id_set, f"Unknown target node {dst_id!r} in {path}")
        if src_id not in node_index or dst_id not in node_index or src_id == dst_id:
            continue
        demand_value_gbps = float(value.text.strip()) / 1000.0
        require(demand_value_gbps >= 0.0, f"Negative demand in {path}")
        matrix[node_index[src_id]][node_index[dst_id]] = demand_value_gbps

    return node_ids, parse_granularity_us(granularity_text), matrix


def prefix_from_host_id(node_id: str) -> str:
    match = re.fullmatch(r"(.+?)[0-9]+", node_id)
    require(match is not None, f"host node ID must end in digits: {node_id!r}")
    return match.group(1)


def reduce_prefix_isolated_ports(
    node_ids: list[str], matrices: list[list[list[float]]], port_count: int
) -> tuple[list[int], list[str], list[list[list[float]]]]:
    prefixes = [prefix_from_host_id(node_id) for node_id in node_ids]
    groups: dict[str, list[int]] = {}
    for index, prefix in enumerate(prefixes):
        groups.setdefault(prefix, []).append(index)
    ordered_prefixes = sorted(groups)
    require(port_count >= len(ordered_prefixes),
            f"--prefix-isolated-port-count must be at least {len(ordered_prefixes)}")
    require(port_count <= len(node_ids),
            f"--prefix-isolated-port-count cannot exceed host count {len(node_ids)}")

    external_demand = [0.0 for _ in node_ids]
    for matrix in matrices:
        for src, row in enumerate(matrix):
            for dst, demand in enumerate(row):
                if prefixes[src] != prefixes[dst]:
                    external_demand[src] += demand
                    external_demand[dst] += demand

    ports_per_prefix = {prefix: 1 for prefix in ordered_prefixes}
    for _ in range(port_count - len(ordered_prefixes)):
        candidates = [
            prefix for prefix in ordered_prefixes
            if ports_per_prefix[prefix] < len(groups[prefix])
        ]
        prefix = max(candidates,
                     key=lambda value: (
                         sum(external_demand[index] for index in groups[value])
                         / ports_per_prefix[value],
                         value,
                     ))
        ports_per_prefix[prefix] += 1

    mapping = [0 for _ in node_ids]
    port_prefixes: list[str] = []
    next_port = 0
    for prefix in ordered_prefixes:
        group_ports = ports_per_prefix[prefix]
        bucket_loads = [0.0 for _ in range(group_ports)]
        for index in sorted(groups[prefix], key=lambda value: (-external_demand[value], node_ids[value])):
            bucket = min(range(group_ports), key=lambda value: (bucket_loads[value], value))
            mapping[index] = next_port + bucket
            bucket_loads[bucket] += external_demand[index]
        port_prefixes.extend([prefix] * group_ports)
        next_port += group_ports

    reduced_matrices = []
    for matrix in matrices:
        reduced = [[0.0 for _ in range(port_count)] for _ in range(port_count)]
        for src, row in enumerate(matrix):
            for dst, demand in enumerate(row):
                if demand == 0.0:
                    continue
                reduced_src = mapping[src]
                reduced_dst = mapping[dst]
                if reduced_src != reduced_dst:
                    reduced[reduced_src][reduced_dst] += demand
        reduced_matrices.append(reduced)

    return mapping, port_prefixes, reduced_matrices


def write_prefix_port_map(
    output_path: Path, node_ids: list[str], mapping: list[int], port_prefixes: list[str]
) -> None:
    with output_path.open("w", encoding="ascii") as handle:
        handle.write("logical_port,prefix,host_index,host_id\n")
        for host_index, host_id in enumerate(node_ids):
            logical_port = mapping[host_index]
            handle.write(
                f"{logical_port},{port_prefixes[logical_port]},{host_index},{host_id}\n"
            )


def aggregate_traffic_nodes(
    node_ids: list[str], matrices: list[list[list[float]]], target_port_count: int
) -> tuple[list[int], list[list[list[float]]], list[list[float]], list[float]]:
    """Aggregate nodes while minimizing internal traffic under a load-balance constraint."""
    source_count = len(node_ids)
    require(
        2 <= target_port_count < source_count,
        "aggregated target port count must be in [2, source-node-count)",
    )

    heat = [0.0 for _ in node_ids]
    pair_demand = [[0.0 for _ in node_ids] for _ in node_ids]
    for matrix in matrices:
        for src, row in enumerate(matrix):
            for dst, demand in enumerate(row):
                if demand == 0.0 or src == dst:
                    continue
                heat[src] += demand
                heat[dst] += demand
                pair_demand[src][dst] += demand
                pair_demand[dst][src] += demand

    ordered_nodes = sorted(
        range(source_count), key=lambda index: (-heat[index], node_ids[index])
    )
    mapping = [-1 for _ in node_ids]
    bucket_members: list[list[int]] = [[] for _ in range(target_port_count)]
    bucket_heat = [0.0 for _ in range(target_port_count)]

    for logical_port, node_index in enumerate(ordered_nodes[:target_port_count]):
        mapping[node_index] = logical_port
        bucket_members[logical_port].append(node_index)
        bucket_heat[logical_port] = heat[node_index]

    total_heat = sum(heat)
    target_bucket_heat = total_heat / target_port_count if total_heat > 0.0 else 0.0
    balance_limit = max(
        max(heat, default=0.0),
        1.25 * target_bucket_heat,
    )
    for node_index in ordered_nodes[target_port_count:]:
        eligible = [
            logical_port
            for logical_port in range(target_port_count)
            if bucket_heat[logical_port] + heat[node_index] <= balance_limit + 1e-12
        ]
        candidates = eligible or list(range(target_port_count))

        def bucket_score(logical_port: int) -> tuple[float, float, int]:
            internal_increment = sum(
                pair_demand[node_index][member]
                for member in bucket_members[logical_port]
            )
            return (
                internal_increment,
                bucket_heat[logical_port] + heat[node_index],
                logical_port,
            )

        selected_port = min(candidates, key=bucket_score)
        mapping[node_index] = selected_port
        bucket_members[selected_port].append(node_index)
        bucket_heat[selected_port] += heat[node_index]

    aggregated_matrices: list[list[list[float]]] = []
    internal_by_epoch: list[list[float]] = []
    for matrix in matrices:
        aggregated = [
            [0.0 for _ in range(target_port_count)] for _ in range(target_port_count)
        ]
        internal = [0.0 for _ in range(target_port_count)]
        for src, row in enumerate(matrix):
            for dst, demand in enumerate(row):
                if demand == 0.0 or src == dst:
                    continue
                reduced_src = mapping[src]
                reduced_dst = mapping[dst]
                if reduced_src == reduced_dst:
                    internal[reduced_src] += demand
                else:
                    aggregated[reduced_src][reduced_dst] += demand
        aggregated_matrices.append(aggregated)
        internal_by_epoch.append(internal)

    return mapping, aggregated_matrices, internal_by_epoch, heat


def drop_coldest_traffic_nodes(
    node_ids: list[str], matrices: list[list[list[float]]], target_port_count: int
) -> tuple[list[int], list[list[list[float]]], list[float], list[float]]:
    """Keep the hottest nodes and remove all rows and columns for the rest."""
    source_count = len(node_ids)
    require(
        2 <= target_port_count < source_count,
        "drop-coldest target port count must be in [2, source-node-count)",
    )

    heat = [0.0 for _ in node_ids]
    for matrix in matrices:
        for src, row in enumerate(matrix):
            for dst, demand in enumerate(row):
                if demand == 0.0 or src == dst:
                    continue
                heat[src] += demand
                heat[dst] += demand

    hottest_indices = sorted(
        range(source_count), key=lambda index: (-heat[index], node_ids[index])
    )[:target_port_count]
    kept_indices = sorted(hottest_indices)
    mapping = [-1 for _ in node_ids]
    for logical_port, node_index in enumerate(kept_indices):
        mapping[node_index] = logical_port

    reduced_matrices: list[list[list[float]]] = []
    dropped_by_epoch: list[float] = []
    for matrix in matrices:
        reduced = [
            [matrix[src][dst] for dst in kept_indices]
            for src in kept_indices
        ]
        reduced_matrices.append(reduced)
        dropped_by_epoch.append(matrix_total(matrix) - matrix_total(reduced))

    return mapping, reduced_matrices, dropped_by_epoch, heat


def write_reduced_port_map(
    output_path: Path, node_ids: list[str], mapping: list[int], heat: list[float]
) -> None:
    with output_path.open("w", encoding="ascii") as handle:
        handle.write("logical_port,host_index,host_id,retained,node_heat_gbps\n")
        ordered_hosts = sorted(
            range(len(node_ids)),
            key=lambda index: (mapping[index] < 0, mapping[index], node_ids[index]),
        )
        for host_index in ordered_hosts:
            logical_port = mapping[host_index]
            handle.write(
                f"{logical_port},{host_index},{node_ids[host_index]},"
                f"{int(logical_port >= 0)},{format_float(heat[host_index])}\n"
            )


def write_reduction_summary(
    output_path: Path,
    original_matrices: list[list[list[float]]],
    reduced_matrices: list[list[list[float]]],
    dropped_by_epoch: list[float],
) -> None:
    with output_path.open("w", encoding="ascii") as handle:
        handle.write(
            "epoch_index,original_total_gbps,retained_total_gbps,"
            "dropped_total_gbps,dropped_share\n"
        )
        for epoch_index, (original, reduced, dropped) in enumerate(
            zip(original_matrices, reduced_matrices, dropped_by_epoch)
        ):
            original_total = matrix_total(original)
            retained_total = matrix_total(reduced)
            dropped_share = dropped / original_total if original_total > 0.0 else 0.0
            handle.write(
                f"{epoch_index},{format_float(original_total)},"
                f"{format_float(retained_total)},{format_float(dropped)},"
                f"{format_float(dropped_share)}\n"
            )


def write_aggregated_port_map(
    output_path: Path, node_ids: list[str], mapping: list[int], heat: list[float]
) -> None:
    with output_path.open("w", encoding="ascii") as handle:
        handle.write("logical_port,host_index,host_id,node_heat_gbps\n")
        ordered_hosts = sorted(
            range(len(node_ids)), key=lambda index: (mapping[index], node_ids[index])
        )
        for host_index in ordered_hosts:
            handle.write(
                f"{mapping[host_index]},{host_index},{node_ids[host_index]},"
                f"{format_float(heat[host_index])}\n"
            )


def write_aggregation_summaries(
    output_dir: Path,
    original_matrices: list[list[list[float]]],
    aggregated_matrices: list[list[list[float]]],
    internal_by_epoch: list[list[float]],
) -> None:
    with (output_dir / "aggregation-summary.csv").open("w", encoding="ascii") as handle:
        handle.write(
            "epoch_index,original_total_gbps,external_total_gbps,"
            "internal_total_gbps,internal_share\n"
        )
        for epoch_index, (original, aggregated, internal) in enumerate(
            zip(original_matrices, aggregated_matrices, internal_by_epoch)
        ):
            original_total = matrix_total(original)
            external_total = matrix_total(aggregated)
            internal_total = sum(internal)
            internal_share = internal_total / original_total if original_total > 0.0 else 0.0
            handle.write(
                f"{epoch_index},{format_float(original_total)},"
                f"{format_float(external_total)},{format_float(internal_total)},"
                f"{format_float(internal_share)}\n"
            )

    with (output_dir / "aggregation-internal-traffic.csv").open(
        "w", encoding="ascii"
    ) as handle:
        handle.write("epoch_index,logical_port,internal_traffic_gbps\n")
        for epoch_index, internal in enumerate(internal_by_epoch):
            for logical_port, demand in enumerate(internal):
                handle.write(
                    f"{epoch_index},{logical_port},{format_float(demand)}\n"
                )


def expand_nodes_by_recursive_splitting(
    node_ids: list[str],
    matrices: list[list[list[float]]],
    target_port_count: int,
    split_alpha: float = 0.8,
    split_selection: str = "heat",
) -> tuple[list[dict[str, int | float | str]], list[list[list[float]]]]:
    """Expand a square TM using breadth-first recursive row and column splits."""
    source_count = len(node_ids)
    require(
        math.isfinite(split_alpha) and 0.5 <= split_alpha <= 1.0,
        "split_alpha must be a finite value in [0.5, 1]",
    )
    require(
        split_selection in {"heat", "receive"},
        "split_selection must be heat or receive",
    )
    require(
        target_port_count > source_count,
        "--target-port-count must exceed the source-node count when expanding nodes",
    )

    port_map: list[dict[str, int | float | str]] = [
        {
            "logical_port": port,
            "host_index": port,
            "host_id": host_id,
            "parent_logical_port": -1,
            "split_step": -1,
            "split_depth": 0,
            "weight": 1.0,
        }
        for port, host_id in enumerate(node_ids)
    ]
    expanded_matrices = [[row[:] for row in matrix] for matrix in matrices]

    for split_step in range(target_port_count - source_count):
        current_port_count = len(port_map)
        split_score = [0.0 for _ in range(current_port_count)]
        for matrix in expanded_matrices:
            for src, row in enumerate(matrix):
                for dst, demand in enumerate(row):
                    if demand == 0.0:
                        continue
                    if split_selection == "heat":
                        split_score[src] += demand
                    split_score[dst] += demand

        minimum_depth = min(int(entry["split_depth"]) for entry in port_map)
        hottest = min(
            (
                port
                for port in range(current_port_count)
                if int(port_map[port]["split_depth"]) == minimum_depth
            ),
            key=lambda port: (-split_score[port], port),
        )
        new_port = current_port_count
        next_matrices: list[list[list[float]]] = []
        for matrix in expanded_matrices:
            expanded = [row[:] + [0.0] for row in matrix]
            expanded.append([0.0 for _ in range(current_port_count + 1)])
            self_demand = matrix[hottest][hottest]
            bottom_share = 1.0 - split_alpha
            for other in range(current_port_count):
                if other == hottest:
                    continue
                outgoing = matrix[hottest][other]
                incoming = matrix[other][hottest]
                expanded[hottest][other] = split_alpha * outgoing
                expanded[new_port][other] = bottom_share * outgoing
                expanded[other][hottest] = split_alpha * incoming
                expanded[other][new_port] = bottom_share * incoming
            expanded[hottest][hottest] = split_alpha * split_alpha * self_demand
            expanded[hottest][new_port] = split_alpha * bottom_share * self_demand
            expanded[new_port][hottest] = bottom_share * split_alpha * self_demand
            expanded[new_port][new_port] = bottom_share * bottom_share * self_demand
            next_matrices.append(expanded)
        expanded_matrices = next_matrices

        parent = port_map[hottest]
        parent_weight = float(parent["weight"])
        child_depth = int(parent["split_depth"]) + 1
        parent["weight"] = split_alpha * parent_weight
        parent["split_depth"] = child_depth
        port_map.append(
            {
                "logical_port": new_port,
                "host_index": parent["host_index"],
                "host_id": parent["host_id"],
                "parent_logical_port": hottest,
                "split_step": split_step,
                "split_depth": child_depth,
                "weight": (1.0 - split_alpha) * parent_weight,
            }
        )

    return port_map, expanded_matrices


def write_expanded_port_map(
    output_path: Path, port_map: list[dict[str, int | float | str]]
) -> None:
    with output_path.open("w", encoding="ascii") as handle:
        handle.write(
            "logical_port,host_index,host_id,parent_logical_port,split_step,split_depth,weight\n"
        )
        for entry in port_map:
            handle.write(
                f"{entry['logical_port']},{entry['host_index']},{entry['host_id']},"
                f"{entry['parent_logical_port']},{entry['split_step']},"
                f"{entry['split_depth']},"
                f"{format_float(float(entry['weight']))}\n"
            )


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


def sum_epoch_matrices(matrices: list[list[list[float]]]) -> list[list[float]]:
    """Return the element-wise sum of compatible raw demand matrices."""
    require(matrices, "cannot sum an empty epoch group")
    num_ports = len(matrices[0])
    require(num_ports > 0, "cannot sum a zero-port matrix")
    for matrix in matrices:
        require(len(matrix) == num_ports, "epoch group has inconsistent row counts")
        require(
            all(len(row) == num_ports for row in matrix),
            "epoch group has inconsistent column counts",
        )

    return [
        [
            sum(matrix[row][column] for matrix in matrices)
            for column in range(num_ports)
        ]
        for row in range(num_ports)
    ]


def main() -> int:
    args = parse_args()
    validate_args(args)
    input_dir = Path(args.input_dir)
    if args.input_file_list is None:
        require(input_dir.is_dir(), f"Input directory does not exist: {input_dir}")
    output_dir = Path(args.output_dir) if args.output_dir else input_dir / "converted"

    xml_files = input_xml_files(input_dir, args.input_file_list)

    host_node_id_pattern = (
        re.compile(args.host_node_id_regex) if args.host_node_id_regex is not None else None
    )
    first_nodes, source_epoch_duration_us, first_matrix = load_xml_matrix(
        xml_files[0], host_node_id_pattern
    )
    num_ports = len(first_nodes)
    epoch_duration_us = (
        args.epoch_duration_us if args.epoch_duration_us is not None else source_epoch_duration_us
    )
    topk_requirement = (
        parse_topk_requirement(args.min_topk_oversubscribed)
        if args.min_topk_oversubscribed is not None
        else None
    )
    raw_matrices = [first_matrix]
    for xml_path in xml_files[1:]:
        node_ids, file_epoch_duration_us, matrix = load_xml_matrix(xml_path, host_node_id_pattern)
        require(
            node_ids == first_nodes,
            f"Node set mismatch in {xml_path}",
        )
        require(
            file_epoch_duration_us == source_epoch_duration_us,
            f"Granularity mismatch in {xml_path}",
        )
        raw_matrices.append(matrix)

    prefix_mapping = None
    port_prefixes: list[str] = []
    expanded_port_map = None
    aggregated_port_mapping = None
    aggregation_internal_by_epoch = None
    aggregation_original_matrices = None
    aggregation_raw_matrices = None
    aggregation_heat: list[float] = []
    reduced_port_mapping = None
    reduction_original_matrices = None
    reduction_raw_matrices = None
    reduction_dropped_by_epoch = None
    reduction_heat: list[float] = []
    target_port_count = args.target_port_count or num_ports
    if args.prefix_isolated_port_count:
        require(
            args.target_port_count in (0, args.prefix_isolated_port_count),
            "--target-port-count must be 0 or match --prefix-isolated-port-count",
        )
        prefix_mapping, port_prefixes, raw_matrices = reduce_prefix_isolated_ports(
            first_nodes,
            raw_matrices,
            args.prefix_isolated_port_count,
        )
        num_ports = args.prefix_isolated_port_count
    elif target_port_count > num_ports:
        expanded_port_map, raw_matrices = expand_nodes_by_recursive_splitting(
            first_nodes,
            raw_matrices,
            target_port_count,
            args.split_alpha,
            args.split_selection,
        )
        num_ports = target_port_count
    elif target_port_count < num_ports:
        if args.reduction_method == "drop-coldest":
            reduction_original_matrices = raw_matrices
            (
                reduced_port_mapping,
                raw_matrices,
                reduction_dropped_by_epoch,
                reduction_heat,
            ) = drop_coldest_traffic_nodes(
                first_nodes, raw_matrices, target_port_count
            )
            reduction_raw_matrices = raw_matrices
        else:
            aggregation_original_matrices = raw_matrices
            (
                aggregated_port_mapping,
                raw_matrices,
                aggregation_internal_by_epoch,
                aggregation_heat,
            ) = aggregate_traffic_nodes(first_nodes, raw_matrices, target_port_count)
            aggregation_raw_matrices = raw_matrices
        num_ports = target_port_count
    raw_epoch_groups: list[list[list[list[float]]]] = []
    input_epoch_groups: list[list[int]] = []
    group_size = args.aggregate_epoch_count if args.aggregate_epochs else 1
    for start in range(0, len(raw_matrices), group_size):
        raw_epoch_groups.append(raw_matrices[start : start + group_size])
        input_epoch_groups.append(
            list(range(start, min(start + group_size, len(raw_matrices))))
        )

    matrices = [
        scale_epoch_matrix(
            sum_epoch_matrices(group) if args.aggregate_epochs else group[0],
            args.port_rate_gbps,
            args.target_switch_load,
            args.mode,
            args.zipf_alpha,
            args.uniform_mix,
            args.destination_uniform_mix,
        )
        for group in raw_epoch_groups
    ]
    epoch_summaries = [
        summarize_receivers(matrix, args.port_rate_gbps, topk_requirement) for matrix in matrices
    ]

    filtered_matrices = []
    kept_input_epoch_groups = []
    for matrix, summary, input_epoch_group in zip(
        matrices, epoch_summaries, input_epoch_groups
    ):
        if epoch_passes_filters(
            summary, args.min_oversubscribed_receivers, topk_requirement
        ):
            filtered_matrices.append(matrix)
            kept_input_epoch_groups.append(input_epoch_group)

    zero_matrix = [[0.0 for _ in range(num_ports)] for _ in range(num_ports)]
    output_dir.mkdir(parents=True, exist_ok=True)
    if prefix_mapping is not None:
        write_prefix_port_map(
            output_dir / "prefix-isolated-port-map.csv", first_nodes, prefix_mapping, port_prefixes
        )
    if expanded_port_map is not None:
        write_expanded_port_map(output_dir / "expanded-port-map.csv", expanded_port_map)
    if reduced_port_mapping is not None:
        write_reduced_port_map(
            output_dir / "reduced-port-map.csv",
            first_nodes,
            reduced_port_mapping,
            reduction_heat,
        )
        write_reduction_summary(
            output_dir / "reduction-summary.csv",
            reduction_original_matrices,
            reduction_raw_matrices,
            reduction_dropped_by_epoch,
        )
    if aggregated_port_mapping is not None:
        write_aggregated_port_map(
            output_dir / "aggregated-port-map.csv",
            first_nodes,
            aggregated_port_mapping,
            aggregation_heat,
        )
        write_aggregation_summaries(
            output_dir,
            aggregation_original_matrices,
            aggregation_raw_matrices,
            aggregation_internal_by_epoch,
        )
    print(f"input_dir={input_dir}")
    print(f"output_dir={output_dir}")
    print(f"num_ports={num_ports}")
    print(f"num_xml_epochs={len(xml_files)}")
    print(f"port_rate_gbps={format_float(args.port_rate_gbps)}")
    print(
        "target_switch_load="
        + ("none" if args.target_switch_load is None else format_float(args.target_switch_load))
    )
    print("zipf_alpha=" + format_float(args.zipf_alpha))
    print("destination_uniform_mix=" + format_float(args.destination_uniform_mix))
    print(f"mode={args.mode}")
    print(f"reduction_method={args.reduction_method}")
    print(f"aggregate_epochs={int(args.aggregate_epochs)}")
    print(f"aggregate_epoch_count={args.aggregate_epoch_count}")
    if args.aggregate_epochs:
        print("aggregate_method=sum_raw_demands_then_scale")
    if prefix_mapping is not None:
        print(f"prefix_isolated_port_count={num_ports}")
    if expanded_port_map is not None:
        print(f"target_port_count={num_ports}")
        print(f"split_alpha={format_float(args.split_alpha)}")
        print(f"split_selection={args.split_selection}")
    if reduced_port_mapping is not None:
        print(f"target_port_count={num_ports}")
        for epoch_index, dropped in enumerate(reduction_dropped_by_epoch):
            print(
                f"epoch {epoch_index} dropped_traffic_gbps="
                f"{format_float(dropped)}"
            )
    if aggregated_port_mapping is not None:
        print(f"target_port_count={num_ports}")
        for epoch_index, internal in enumerate(aggregation_internal_by_epoch):
            print(
                f"epoch {epoch_index} internal_traffic_gbps="
                f"{format_float(sum(internal))}"
            )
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

    for group_index, start in enumerate(
        range(0, len(filtered_matrices), args.epochs_per_output)
    ):
        group = filtered_matrices[start : start + args.epochs_per_output]
        if len(group) < args.epochs_per_output and args.pad_final_group:
            group = group + [zero_matrix for _ in range(args.epochs_per_output - len(group))]

        source_epoch_stem = xml_files[kept_input_epoch_groups[start][0]].stem
        output_path = output_dir / f"epoch-{group_index:03d}-{source_epoch_stem}.txt"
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
            kept_start = kept_input_epoch_groups[start][0]
            kept_end = kept_input_epoch_groups[end][-1]
            merged_input_epoch_count = sum(
                len(input_epoch_group)
                for input_epoch_group in kept_input_epoch_groups[start : end + 1]
            )
            print(
                f"{output_path} kept_input_epochs={kept_start}-{kept_end} "
                f"merged_input_epochs={merged_input_epoch_count}"
            )
        else:
            print(f"{output_path} kept_input_epochs=none")

    return 0


if __name__ == "__main__":
    sys.exit(main())
