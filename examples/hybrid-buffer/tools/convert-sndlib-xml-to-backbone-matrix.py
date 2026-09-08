#!/usr/bin/env python3

import argparse
import hashlib
import math
import re
import sys
import xml.etree.ElementTree as ET
from pathlib import Path

NS = {"n": "http://sndlib.zib.de/network"}
GROUP_WEIGHTED_MAPPING_VERSION_DIRECT = (
    "raw-od-source-prefix-destination-hash-group-soft-cap-v5"
)
GROUP_WEIGHTED_MAPPING_VERSION_DIRECT_NO_SOURCE_PREFIX = (
    "raw-od-destination-hash-group-soft-cap-v2"
)
GROUP_WEIGHTED_MAPPING_VERSION_DIRECT_SOURCE_PREFIX = (
    "raw-od-source-prefix-source-destination-hash-group-soft-cap-v2"
)
# Keep the historical name as an alias for callers that used the direct-mode
# mapping version before group-hash modes had distinct versions.  Buckets also
# retain this version so its existing output remains unchanged.
GROUP_WEIGHTED_MAPPING_VERSION = GROUP_WEIGHTED_MAPPING_VERSION_DIRECT
GROUP_WEIGHTED_MAPPING_VERSIONS = {
    "direct": GROUP_WEIGHTED_MAPPING_VERSION_DIRECT,
    "direct-no-source-prefix": GROUP_WEIGHTED_MAPPING_VERSION_DIRECT_NO_SOURCE_PREFIX,
    "direct-source-prefix": GROUP_WEIGHTED_MAPPING_VERSION_DIRECT_SOURCE_PREFIX,
    "buckets": GROUP_WEIGHTED_MAPPING_VERSION_DIRECT,
}

# Keep this in Gbps to match the traffic-matrix validator in the C++
# application. It is intentionally independent from the tolerances used to
# compare aggregate traffic totals: a large target total must not make an
# individual source port's capacity check more permissive.
SOURCE_CAPACITY_TOLERANCE_GBPS = 1e-8
GROUP_TRAFFIC_CONSERVATION_REL_TOLERANCE = 1e-10
GROUP_TRAFFIC_CONSERVATION_ABS_TOLERANCE_SCALE = 1e-12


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
            "group_weighted",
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
        "--group-hash-buckets",
        type=int,
        default=256,
        help=(
            "Exact number of virtual buckets per source-port/destination-group flow in "
            "group_weighted mode. Default: 256"
        ),
    )
    parser.add_argument(
        "--group-hash-mode",
        choices=[
            "direct",
            "direct-no-source-prefix",
            "direct-source-prefix",
            "buckets",
        ],
        default="direct",
        help=(
            "group_weighted mapping: direct processes raw ODs from small to large, keeps "
            "an OD whole when its preferred source-group hash port can carry it, and "
            "otherwise spills it in a deterministic hash-derived port order within the "
            "source group; each source-group port has an equal per-epoch soft capacity; "
            "direct-no-source-prefix uses the legacy source preferred-port hash, omits "
            "sourcePrefix from the destination hash, and uses a no-label spill hash; "
            "direct-source-prefix adds sourcePrefix to the source preferred-port and "
            "destination hashes and uses a source-prefix-aware spill hash without the "
            "spill label; buckets uses virtual bucket hashing. "
            "Default: direct"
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
    if args.mode in {
        "balanced_incast",
        "demand_weighted",
        "demand_fitted",
        "zipf_incast",
        "group_weighted",
    }:
        require(
            args.target_switch_load is not None,
            f"--mode {args.mode} requires --target-switch-load",
        )
    if args.mode == "group_weighted":
        require(
            args.prefix_isolated_port_count == 0,
            "--prefix-isolated-port-count cannot be used with --mode group_weighted",
        )
    require(args.zipf_alpha >= 0.0, "--zipf-alpha must be non-negative")
    require(args.group_hash_buckets > 0, "--group-hash-buckets must be positive")
    require(
        args.group_hash_mode
        in {"direct", "direct-no-source-prefix", "direct-source-prefix", "buckets"},
        "--group-hash-mode must be direct, direct-no-source-prefix, "
        "direct-source-prefix, or buckets",
    )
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


def prefix_groups(node_ids: list[str]) -> tuple[list[str], dict[str, list[int]], list[str]]:
    """Return stable prefix order, node indices per prefix, and each node's prefix."""
    prefixes = [prefix_from_host_id(node_id) for node_id in node_ids]
    groups: dict[str, list[int]] = {}
    for node_index, prefix in enumerate(prefixes):
        groups.setdefault(prefix, []).append(node_index)
    ordered_prefixes = sorted(groups)
    return ordered_prefixes, groups, prefixes


def aggregate_prefix_matrix(
    node_ids: list[str], matrix: list[list[float]]
) -> tuple[list[str], list[list[float]]]:
    """Aggregate a node-level OD matrix into a stable prefix-level matrix."""
    require(len(matrix) == len(node_ids), "prefix aggregation has inconsistent row count")
    require(
        all(len(row) == len(node_ids) for row in matrix),
        "prefix aggregation has inconsistent column count",
    )
    ordered_prefixes, groups, prefixes = prefix_groups(node_ids)
    prefix_index = {prefix: index for index, prefix in enumerate(ordered_prefixes)}
    group_matrix = [[0.0 for _ in ordered_prefixes] for _ in ordered_prefixes]
    for source, row in enumerate(matrix):
        source_group = prefix_index[prefixes[source]]
        for destination, demand in enumerate(row):
            if demand == 0.0:
                continue
            destination_group = prefix_index[prefixes[destination]]
            group_matrix[source_group][destination_group] += demand
    return ordered_prefixes, group_matrix


def _group_target_sends(
    node_ids: list[str],
    epoch_matrices: list[list[list[float]]],
    target_total_gbps: float,
) -> tuple[list[str], dict[str, list[int]], list[list[float]], list[bool]]:
    """Calculate per-epoch target sends used by stable group-port allocation."""
    require(epoch_matrices, "group_weighted requires at least one output epoch")
    ordered_prefixes, groups, _ = prefix_groups(node_ids)
    target_sends = [[0.0 for _ in ordered_prefixes] for _ in epoch_matrices]
    has_internal_traffic = [False for _ in ordered_prefixes]
    for epoch_index, matrix in enumerate(epoch_matrices):
        _, group_matrix = aggregate_prefix_matrix(node_ids, zero_diagonal(matrix))
        raw_total = matrix_total(group_matrix)
        if raw_total == 0.0:
            continue
        for group_index in range(len(ordered_prefixes)):
            raw_send = sum(group_matrix[group_index])
            target_sends[epoch_index][group_index] = target_total_gbps * raw_send / raw_total
            if group_matrix[group_index][group_index] > 0.0:
                has_internal_traffic[group_index] = True
    return ordered_prefixes, groups, target_sends, has_internal_traffic


def allocate_group_port_quotas(
    node_ids: list[str],
    epoch_matrices: list[list[list[float]]],
    target_port_count: int,
    port_rate_gbps: float,
    target_switch_load: float,
    tolerance: float = SOURCE_CAPACITY_TOLERANCE_GBPS,
) -> tuple[list[str], dict[str, list[int]], list[int]]:
    """Allocate stable logical ports to prefix groups.

    The hard lower bound is derived from the maximum scaled source demand seen by
    each group across all output epochs. ``tolerance`` is a source-capacity
    tolerance in Gbps. Remaining ports use the original node counts and a
    deterministic largest-remainder allocation.
    """
    require(target_port_count >= 0, "group_weighted target port count must be non-negative")
    require(node_ids, "group_weighted requires at least one source node")
    require(port_rate_gbps > 0.0, "group_weighted port rate must be positive")
    require(0.0 < target_switch_load <= 1.0, "group_weighted target load must be in (0, 1]")
    require(tolerance >= 0.0, "group_weighted tolerance must be non-negative")
    if target_port_count == 0:
        target_port_count = len(node_ids)
    require(target_port_count > 0, "group_weighted requires at least one logical port")

    target_total_gbps = target_switch_load * target_port_count * port_rate_gbps
    ordered_prefixes, groups, target_sends, has_internal_traffic = _group_target_sends(
        node_ids, epoch_matrices, target_total_gbps
    )
    group_count = len(ordered_prefixes)
    require(
        target_port_count >= group_count,
        "group_weighted target port count is smaller than the number of prefix groups",
    )

    lower_bounds: list[int] = []
    for group_index, _ in enumerate(ordered_prefixes):
        max_target_send = max(
            (target_send[group_index] for target_send in target_sends), default=0.0
        )
        hard_lower_bound = math.ceil(
            max(0.0, max_target_send - tolerance) / port_rate_gbps
        )
        lower_bounds.append(
            max(1, 2 if has_internal_traffic[group_index] else 1, hard_lower_bound)
        )

    lower_bound_total = sum(lower_bounds)
    require(
        lower_bound_total <= target_port_count,
        "group_weighted target port count is infeasible: "
        f"hard group-port lower bounds require {lower_bound_total}, "
        f"but target is {target_port_count}",
    )

    remaining = target_port_count - lower_bound_total
    node_count_total = len(node_ids)
    exact_extra = [remaining * len(groups[prefix]) / node_count_total for prefix in ordered_prefixes]
    extra = [math.floor(value) for value in exact_extra]
    leftover = remaining - sum(extra)
    remainder_order = sorted(
        range(group_count),
        key=lambda index: (-(exact_extra[index] - extra[index]), index),
    )
    for index in remainder_order[:leftover]:
        extra[index] += 1

    quotas = [lower + additional for lower, additional in zip(lower_bounds, extra)]
    require(sum(quotas) == target_port_count, "group_weighted port allocation did not conserve ports")
    return ordered_prefixes, groups, quotas


def build_group_port_map(
    node_ids: list[str],
    epoch_matrices: list[list[list[float]]],
    target_port_count: int,
    port_rate_gbps: float,
    target_switch_load: float,
) -> list[dict[str, int | str]]:
    """Build a stable logical-port map without heat-based node ordering."""
    ordered_prefixes, _, quotas = allocate_group_port_quotas(
        node_ids,
        epoch_matrices,
        target_port_count,
        port_rate_gbps,
        target_switch_load,
    )
    port_map: list[dict[str, int | str]] = []
    logical_port = 0
    for prefix, quota in zip(ordered_prefixes, quotas):
        for group_port_index in range(quota):
            port_map.append(
                {
                    "logical_port": logical_port,
                    "prefix": prefix,
                    "group_port_index": group_port_index,
                }
            )
            logical_port += 1
    return port_map


def write_group_port_map(output_path: Path, port_map: list[dict[str, int | str]]) -> None:
    with output_path.open("w", encoding="ascii") as handle:
        handle.write("logical_port,prefix,group_port_index\n")
        for entry in port_map:
            handle.write(
                f"{entry['logical_port']},{entry['prefix']},{entry['group_port_index']}\n"
            )


def group_hash_destination_port(
    source_port: int,
    destination_prefix: str,
    bucket: int,
    candidate_ports: list[int],
) -> int:
    """Map one virtual bucket to a candidate destination using stable SHA-256."""
    require(candidate_ports, "group_weighted hash has no destination candidate ports")
    key = f"{source_port}|{destination_prefix}|{bucket}".encode("utf-8")
    digest = hashlib.sha256(key).digest()
    hash_value = int.from_bytes(digest[:8], byteorder="big", signed=False)
    return candidate_ports[hash_value % len(candidate_ports)]


def direct_hash_destination_port(
    source_prefix: str,
    source_node_id: str,
    destination_node_id: str,
    candidate_ports: list[int],
) -> int:
    """Map one source-group/raw-OD flow to one stable destination port."""
    require(candidate_ports, "group_weighted direct hash has no destination candidates")
    key = f"{source_prefix}|{source_node_id}|{destination_node_id}".encode("utf-8")
    digest = hashlib.sha256(key).digest()
    hash_value = int.from_bytes(digest[:8], byteorder="big", signed=False)
    return candidate_ports[hash_value % len(candidate_ports)]


def direct_hash_destination_port_no_source_prefix(
    source_node_id: str,
    destination_node_id: str,
    candidate_ports: list[int],
) -> int:
    """Map a raw OD to one destination port without source-prefix salt."""
    require(
        candidate_ports,
        "group_weighted direct hash has no destination candidates",
    )
    key = f"{source_node_id}|{destination_node_id}".encode("utf-8")
    digest = hashlib.sha256(key).digest()
    hash_value = int.from_bytes(digest[:8], byteorder="big", signed=False)
    return candidate_ports[hash_value % len(candidate_ports)]


def direct_hash_source_port_order(
    source_node_id: str,
    destination_node_id: str,
    candidate_ports: list[int],
) -> list[int]:
    """Return a stable raw-OD-specific preference order for logical source ports."""
    require(candidate_ports, "group_weighted direct hash has no source candidates")
    key = f"{source_node_id}|{destination_node_id}".encode("utf-8")
    digest = hashlib.sha256(key).digest()
    hash_value = int.from_bytes(digest[:8], byteorder="big", signed=False)
    start = hash_value % len(candidate_ports)
    return candidate_ports[start:] + candidate_ports[:start]


def direct_hash_source_port_order_with_source_prefix(
    source_prefix: str,
    source_node_id: str,
    destination_node_id: str,
    candidate_ports: list[int],
) -> list[int]:
    """Return a stable source-prefix-aware raw-OD port preference order."""
    require(candidate_ports, "group_weighted direct hash has no source candidates")
    key = f"{source_prefix}|{source_node_id}|{destination_node_id}".encode("utf-8")
    digest = hashlib.sha256(key).digest()
    hash_value = int.from_bytes(digest[:8], byteorder="big", signed=False)
    start = hash_value % len(candidate_ports)
    return candidate_ports[start:] + candidate_ports[:start]


def direct_hash_spill_port_order(
    source_node_id: str,
    destination_node_id: str,
    candidate_ports: list[int],
) -> list[int]:
    """Return a deterministic pseudo-random order for capacity spill ports.

    The spill order is deliberately independent of the preferred-port hash.  It
    is derived from the raw OD and each candidate logical port, so it remains
    stable without exposing or depending on a configurable random seed.
    """
    require(candidate_ports, "group_weighted direct hash has no spill candidates")

    def spill_key(source_port: int) -> bytes:
        key = f"spill|{source_node_id}|{destination_node_id}|{source_port}".encode(
            "utf-8"
        )
        return hashlib.sha256(key).digest()

    return sorted(candidate_ports, key=spill_key)


def direct_hash_spill_port_order_no_source_prefix(
    source_node_id: str,
    destination_node_id: str,
    candidate_ports: list[int],
) -> list[int]:
    """Return spill order without a spill label or source-prefix component."""
    require(candidate_ports, "group_weighted direct hash has no spill candidates")

    def spill_key(source_port: int) -> bytes:
        key = f"{source_node_id}|{destination_node_id}|{source_port}".encode(
            "utf-8"
        )
        return hashlib.sha256(key).digest()

    return sorted(candidate_ports, key=spill_key)


def direct_hash_spill_port_order_with_source_prefix(
    source_prefix: str,
    source_node_id: str,
    destination_node_id: str,
    candidate_ports: list[int],
) -> list[int]:
    """Return spill order for direct-source-prefix without a spill label."""
    require(candidate_ports, "group_weighted direct hash has no spill candidates")

    def spill_key(source_port: int) -> bytes:
        key = f"{source_prefix}|{source_node_id}|{destination_node_id}|{source_port}".encode(
            "utf-8"
        )
        return hashlib.sha256(key).digest()

    return sorted(candidate_ports, key=spill_key)


def allocate_direct_source_chunks(
    source_node_id: str,
    destination_node_id: str,
    demand: float,
    candidate_ports: list[int],
    remaining_capacity: dict[int, float],
    tolerance: float,
    source_prefix: str | None = None,
    spill_hash_mode: str = "direct",
) -> list[tuple[int, float]]:
    """Assign one raw OD, preferring its hash port and spilling if it cannot fit."""
    require(demand > 0.0, "group_weighted direct source assignment requires positive demand")
    require(
        spill_hash_mode in {"direct", "direct-no-source-prefix", "direct-source-prefix"},
        "group_weighted direct spill hash mode must be direct, direct-no-source-prefix, "
        "or direct-source-prefix",
    )
    if source_prefix is None:
        preferred_ports = direct_hash_source_port_order(
            source_node_id,
            destination_node_id,
            candidate_ports,
        )
    else:
        preferred_ports = direct_hash_source_port_order_with_source_prefix(
            source_prefix,
            source_node_id,
            destination_node_id,
            candidate_ports,
        )
    preferred_port = preferred_ports[0]

    # A complete placement is allowed only on the raw-OD hash preference.  In
    # particular, do not search another candidate for a complete placement:
    # once the preferred port cannot fit, enter the spill path below.
    if remaining_capacity[preferred_port] + tolerance >= demand:
        remaining_capacity[preferred_port] -= demand
        return [(preferred_port, demand)]

    if spill_hash_mode == "direct-source-prefix":
        require(
            source_prefix is not None,
            "source-prefix-aware spill hashing requires source_prefix",
        )
        spill_ports = direct_hash_spill_port_order_with_source_prefix(
            source_prefix,
            source_node_id,
            destination_node_id,
            candidate_ports,
        )
    elif spill_hash_mode == "direct-no-source-prefix":
        spill_ports = direct_hash_spill_port_order_no_source_prefix(
            source_node_id,
            destination_node_id,
            candidate_ports,
        )
    else:
        spill_ports = direct_hash_spill_port_order(
            source_node_id,
            destination_node_id,
            candidate_ports,
        )
    chunks: list[tuple[int, float]] = []
    remaining_demand = demand
    for source_port in spill_ports:
        available = max(0.0, remaining_capacity[source_port])
        if available == 0.0:
            continue
        assigned = min(remaining_demand, available)
        chunks.append((source_port, assigned))
        remaining_capacity[source_port] -= assigned
        remaining_demand -= assigned
        if remaining_demand <= 0.0:
            break

    require(
        remaining_demand <= tolerance and chunks,
        "group_weighted direct source assignment exceeds group source capacity",
    )
    if remaining_demand > 0.0:
        source_port, assigned = chunks[-1]
        chunks[-1] = (source_port, assigned + remaining_demand)
        remaining_capacity[source_port] -= remaining_demand
    return chunks


def generate_group_weighted_matrix(
    node_ids: list[str],
    matrix: list[list[float]],
    port_map: list[dict[str, int | str]],
    port_rate_gbps: float,
    target_switch_load: float,
    group_hash_buckets: int = 256,
    group_hash_mode: str = "direct",
) -> list[list[float]]:
    """Scale node OD to target load, then hash each group flow across group ports."""
    require(group_hash_buckets > 0, "--group-hash-buckets must be positive")
    require(
        group_hash_mode
        in {"direct", "direct-no-source-prefix", "direct-source-prefix", "buckets"},
        "--group-hash-mode must be direct, direct-no-source-prefix, "
        "direct-source-prefix, or buckets",
    )
    require(port_rate_gbps > 0.0, "group_weighted port rate must be positive")
    require(0.0 < target_switch_load <= 1.0, "group_weighted target load must be in (0, 1]")
    require(len(port_map) > 0, "group_weighted requires at least one logical port")
    require(len(matrix) == len(node_ids), "group_weighted has inconsistent node row count")
    require(
        all(len(row) == len(node_ids) for row in matrix),
        "group_weighted has inconsistent node column count",
    )

    ordered_prefixes = []
    group_ports: dict[str, list[int]] = {}
    for entry in port_map:
        prefix = str(entry["prefix"])
        if prefix not in group_ports:
            ordered_prefixes.append(prefix)
            group_ports[prefix] = []
        group_ports[prefix].append(int(entry["logical_port"]))
    require(ordered_prefixes, "group_weighted port map has no prefix groups")
    node_prefixes = [prefix_from_host_id(node_id) for node_id in node_ids]
    require(
        set(node_prefixes) == set(ordered_prefixes),
        "group_weighted port map does not cover all node prefix groups",
    )
    group_index = {prefix: index for index, prefix in enumerate(ordered_prefixes)}
    _, raw_group_matrix = aggregate_prefix_matrix(node_ids, zero_diagonal(matrix))
    raw_total = matrix_total(raw_group_matrix)
    output = [[0.0 for _ in port_map] for _ in port_map]
    if raw_total == 0.0:
        return output

    target_total_gbps = target_switch_load * len(port_map) * port_rate_gbps
    scale = target_total_gbps / raw_total
    scaled_group_matrix = [
        [value * scale for value in row] for row in raw_group_matrix
    ]
    capacity_tolerance_gbps = SOURCE_CAPACITY_TOLERANCE_GBPS
    traffic_conservation_abs_tolerance_gbps = max(
        SOURCE_CAPACITY_TOLERANCE_GBPS,
        target_total_gbps * GROUP_TRAFFIC_CONSERVATION_ABS_TOLERANCE_SCALE,
    )

    # A source group's scaled epoch send total is divided equally across the
    # logical source ports assigned to that group.  This is the direct-mode
    # placement budget (and also the expected row sum for buckets mode).  The
    # group quota calculation should make every soft cap no larger than the
    # physical line rate; retain the existing small Gbps tolerance for decimal
    # rounding at the boundary.
    group_soft_cap: dict[str, float] = {}
    for source_prefix in ordered_prefixes:
        source_group_index = group_index[source_prefix]
        soft_cap = sum(scaled_group_matrix[source_group_index]) / len(
            group_ports[source_prefix]
        )
        require(
            soft_cap <= port_rate_gbps + capacity_tolerance_gbps,
            "group_weighted source-group soft cap exceeds group source capacity "
            "or line rate",
        )
        group_soft_cap[source_prefix] = soft_cap

    if group_hash_mode in {
        "direct",
        "direct-no-source-prefix",
        "direct-source-prefix",
    }:
        # Process smaller ODs first so they can populate the source-port hash
        # preferences before larger ODs consume the remaining capacity.  Each
        # OD still stays intact when its preferred hash port can carry it; only
        # a preferred-port capacity miss enters the deterministic spill path.
        remaining_capacity = {
            source_port: group_soft_cap[source_prefix]
            for source_prefix, source_ports in group_ports.items()
            for source_port in source_ports
        }
        direct_flows = [
            (demand * scale, source_index, destination_index)
            for source_index, row in enumerate(zero_diagonal(matrix))
            for destination_index, demand in enumerate(row)
            if demand > 0.0
        ]
        direct_flows.sort(key=lambda flow: (flow[0], flow[1], flow[2]))
        for scaled_demand, source_index, destination_index in direct_flows:
            source_prefix = node_prefixes[source_index]
            source_chunks = allocate_direct_source_chunks(
                node_ids[source_index],
                node_ids[destination_index],
                scaled_demand,
                group_ports[source_prefix],
                remaining_capacity,
                capacity_tolerance_gbps,
                source_prefix=(
                    source_prefix if group_hash_mode == "direct-source-prefix" else None
                ),
                spill_hash_mode=group_hash_mode,
            )
            destination_prefix = node_prefixes[destination_index]
            candidates = group_ports[destination_prefix]
            for source_port, source_demand in source_chunks:
                source_candidates = candidates
                if destination_prefix == source_prefix:
                    source_candidates = [
                        port for port in candidates if port != source_port
                    ]
                require(
                    source_candidates,
                    "group_weighted cannot hash positive intra-group traffic with "
                    "only one destination port",
                )
                if group_hash_mode in {"direct", "direct-source-prefix"}:
                    destination_port = direct_hash_destination_port(
                        source_prefix,
                        node_ids[source_index],
                        node_ids[destination_index],
                        source_candidates,
                    )
                else:
                    destination_port = direct_hash_destination_port_no_source_prefix(
                        node_ids[source_index],
                        node_ids[destination_index],
                        source_candidates,
                    )
                output[source_port][destination_port] += source_demand
    else:
        for source_prefix in ordered_prefixes:
            source_ports = group_ports[source_prefix]
            source_group_index = group_index[source_prefix]
            for destination_prefix in ordered_prefixes:
                destination_group_index = group_index[destination_prefix]
                group_flow = scaled_group_matrix[source_group_index][destination_group_index]
                if group_flow == 0.0:
                    continue
                flow_per_source_port = group_flow / len(source_ports)
                for source_port in source_ports:
                    candidates = group_ports[destination_prefix]
                    if destination_prefix == source_prefix:
                        candidates = [port for port in candidates if port != source_port]
                    require(
                        candidates,
                        "group_weighted cannot hash positive intra-group traffic with "
                        "only one destination port",
                    )
                    bucket_count = group_hash_buckets
                    bucket_value = flow_per_source_port / bucket_count
                    assigned = 0.0
                    for bucket in range(bucket_count):
                        destination_port = group_hash_destination_port(
                            source_port,
                            destination_prefix,
                            bucket,
                            candidates,
                        )
                        value = (
                            flow_per_source_port - assigned
                            if bucket == bucket_count - 1
                            else bucket_value
                        )
                        output[source_port][destination_port] += value
                        assigned += value

    for source_prefix in ordered_prefixes:
        source_group_index = group_index[source_prefix]
        for destination_prefix in ordered_prefixes:
            destination_group_index = group_index[destination_prefix]
            block_total = sum(
                output[source_port][destination_port]
                for source_port in group_ports[source_prefix]
                for destination_port in group_ports[destination_prefix]
            )
            require(
                math.isclose(
                    block_total,
                    scaled_group_matrix[source_group_index][destination_group_index],
                    rel_tol=GROUP_TRAFFIC_CONSERVATION_REL_TOLERANCE,
                    abs_tol=traffic_conservation_abs_tolerance_gbps,
                ),
                "group_weighted did not conserve a prefix traffic block",
            )
    for source_port, row in enumerate(output):
        require(
            row[source_port] == 0.0,
            f"group_weighted produced diagonal traffic at logical port {source_port}",
        )
        require(
            sum(row) <= port_rate_gbps + capacity_tolerance_gbps,
            f"group_weighted source port {source_port} exceeds capacity",
        )
        source_prefix = str(port_map[source_port]["prefix"])
        require(
            math.isclose(
                sum(row),
                group_soft_cap[source_prefix],
                rel_tol=GROUP_TRAFFIC_CONSERVATION_REL_TOLERANCE,
                abs_tol=traffic_conservation_abs_tolerance_gbps,
            ),
            f"group_weighted source group {source_prefix} did not balance its "
            "logical source-port sends",
        )
    require(
        math.isclose(
            matrix_total(output),
            target_total_gbps,
            rel_tol=GROUP_TRAFFIC_CONSERVATION_REL_TOLERANCE,
            abs_tol=traffic_conservation_abs_tolerance_gbps,
        ),
        "group_weighted did not conserve target total traffic",
    )
    return output


def convert_group_weighted_matrices(
    node_ids: list[str],
    epoch_matrices: list[list[list[float]]],
    target_port_count: int,
    port_rate_gbps: float,
    target_switch_load: float,
    group_hash_buckets: int = 256,
    group_hash_mode: str = "direct",
) -> tuple[list[dict[str, int | str]], list[list[list[float]]]]:
    """Build one stable group-port map and convert every grouped output epoch."""
    port_map = build_group_port_map(
        node_ids,
        epoch_matrices,
        target_port_count,
        port_rate_gbps,
        target_switch_load,
    )
    matrices = [
        generate_group_weighted_matrix(
            node_ids,
            matrix,
            port_map,
            port_rate_gbps,
            target_switch_load,
            group_hash_buckets,
            group_hash_mode,
        )
        for matrix in epoch_matrices
    ]
    return port_map, matrices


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
    group_port_mapping = None
    if args.mode == "group_weighted":
        # Group raw node matrices before any target-port reduction/splitting. The
        # resulting epoch groups are also the data used for stable port quotas.
        target_port_count = args.target_port_count or len(first_nodes)
        raw_epoch_groups: list[list[list[list[float]]]] = []
        input_epoch_groups: list[list[int]] = []
        group_size = args.aggregate_epoch_count if args.aggregate_epochs else 1
        for start in range(0, len(raw_matrices), group_size):
            raw_epoch_groups.append(raw_matrices[start : start + group_size])
            input_epoch_groups.append(
                list(range(start, min(start + group_size, len(raw_matrices))))
            )
        grouped_raw_matrices = [
            sum_epoch_matrices(group) if args.aggregate_epochs else group[0]
            for group in raw_epoch_groups
        ]
        group_port_mapping, matrices = convert_group_weighted_matrices(
            first_nodes,
            grouped_raw_matrices,
            target_port_count,
            args.port_rate_gbps,
            args.target_switch_load,
            args.group_hash_buckets,
            args.group_hash_mode,
        )
        num_ports = len(group_port_mapping)
    else:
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
        raw_epoch_groups = []
        input_epoch_groups = []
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
    if group_port_mapping is not None:
        write_group_port_map(output_dir / "group-port-map.csv", group_port_mapping)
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
    print(f"group_hash_buckets={args.group_hash_buckets}")
    print(f"group_hash_mode={args.group_hash_mode}")
    if args.mode == "group_weighted":
        print(
            "group_mapping_version="
            f"{GROUP_WEIGHTED_MAPPING_VERSIONS[args.group_hash_mode]}"
        )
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
