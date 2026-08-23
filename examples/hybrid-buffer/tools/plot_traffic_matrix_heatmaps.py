#!/usr/bin/env python3
"""Plot matched raw-SNDlib and converted traffic-matrix heatmaps."""

import argparse
import csv
import re
import xml.etree.ElementTree as ET
from pathlib import Path

import matplotlib

matplotlib.use("Agg")
import matplotlib.pyplot as plt
from matplotlib.colors import PowerNorm
import numpy as np


NS = {"n": "http://sndlib.zib.de/network"}
EPOCH_RE = re.compile(r"epoch-(\d+)-(.+)\.txt$")


def parse_args() -> argparse.Namespace:
    parser = argparse.ArgumentParser(
        description="Plot normalized raw and converted traffic-matrix heatmaps for selected epochs."
    )
    parser.add_argument("--input-dir", type=Path, required=True)
    parser.add_argument(
        "--input-file-list",
        type=Path,
        default=None,
        help="Optional newline-delimited XML path list; relative paths resolve from the current working directory and preserve converted epoch order.",
    )
    parser.add_argument(
        "--host-node-id-regex",
        default=None,
        help="Optional full-match regex used to retain XML nodes as host ports.",
    )
    parser.add_argument("--matrix-dir", type=Path, required=True)
    parser.add_argument("--selection-file", type=Path, required=True)
    parser.add_argument("--output-dir", type=Path, required=True)
    parser.add_argument("--mode", default="converted")
    parser.add_argument("--epochs-per-output", type=int, default=1)
    return parser.parse_args()


def read_raw_matrix(
    xml_path: Path, host_node_id_pattern: re.Pattern | None = None
) -> tuple[list[str], np.ndarray]:
    root = ET.parse(xml_path).getroot()
    nodes = root.findall(".//n:networkStructure/n:nodes/n:node", NS)
    all_node_ids = [node.attrib["id"] for node in nodes]
    if not all_node_ids:
        raise ValueError(f"no nodes in {xml_path}")
    all_node_id_set = set(all_node_ids)
    node_ids = (
        [node_id for node_id in all_node_ids if host_node_id_pattern.fullmatch(node_id)]
        if host_node_id_pattern is not None
        else all_node_ids
    )
    if not node_ids:
        raise ValueError(f"no host nodes in {xml_path}")
    node_ids = sorted(node_ids, key=node_id_sort_key)
    node_index = {node_id: index for index, node_id in enumerate(node_ids)}
    matrix = np.zeros((len(node_ids), len(node_ids)), dtype=float)
    for demand in root.findall(".//n:demands/n:demand", NS):
        source = demand.findtext("n:source", namespaces=NS)
        target = demand.findtext("n:target", namespaces=NS)
        value = demand.findtext("n:demandValue", namespaces=NS)
        if source is None or target is None or value is None:
            raise ValueError(f"malformed demand in {xml_path}")
        if source not in all_node_id_set or target not in all_node_id_set:
            raise ValueError(f"unknown demand endpoint in {xml_path}")
        if source in node_index and target in node_index and source != target:
            matrix[node_index[source], node_index[target]] += float(value)
    return node_ids, matrix


def node_id_sort_key(node_id: str) -> list[tuple[int, int | str]]:
    return [
        (0, int(part)) if part.isdigit() else (1, part)
        for part in re.split(r"(\d+)", node_id)
    ]


def read_expanded_port_map(path: Path) -> dict[str, list[tuple[int, float]]]:
    with path.open(newline="", encoding="ascii") as handle:
        reader = csv.DictReader(handle)
        required = {"logical_port", "host_id", "weight"}
        if not required.issubset(reader.fieldnames or set()):
            raise ValueError(f"invalid expanded port map {path}")
        mapping: dict[str, list[tuple[int, float]]] = {}
        for row in reader:
            host_id = row["host_id"]
            logical_port = int(row["logical_port"])
            weight = float(row["weight"])
            if logical_port < 0 or weight < 0.0:
                raise ValueError(f"invalid expanded port map entry in {path}")
            mapping.setdefault(host_id, []).append((logical_port, weight))
    if not mapping:
        raise ValueError(f"expanded port map is empty: {path}")
    for ports in mapping.values():
        ports.sort()
    return mapping


def read_aggregated_port_map(path: Path) -> dict[str, int]:
    with path.open(newline="", encoding="ascii") as handle:
        reader = csv.DictReader(handle)
        required = {"logical_port", "host_id"}
        if not required.issubset(reader.fieldnames or set()):
            raise ValueError(f"invalid aggregated port map {path}")
        mapping = {row["host_id"]: int(row["logical_port"]) for row in reader}
    if not mapping or min(mapping.values()) < 0:
        raise ValueError(f"invalid aggregated port map {path}")
    return mapping


def read_reduced_port_map(path: Path) -> dict[str, int]:
    with path.open(newline="", encoding="ascii") as handle:
        reader = csv.DictReader(handle)
        required = {"logical_port", "host_id", "retained"}
        if not required.issubset(reader.fieldnames or set()):
            raise ValueError(f"invalid reduced port map {path}")
        mapping: dict[str, int] = {}
        for row in reader:
            host_id = row["host_id"]
            logical_port = int(row["logical_port"])
            retained = int(row["retained"])
            if host_id in mapping or retained not in {0, 1}:
                raise ValueError(f"invalid reduced port map entry in {path}")
            if (logical_port >= 0) != (retained == 1):
                raise ValueError(f"invalid reduced port map entry in {path}")
            mapping[host_id] = logical_port
    retained_ports = [port for port in mapping.values() if port >= 0]
    if not mapping or not retained_ports:
        raise ValueError(f"reduced port map is empty: {path}")
    if len(set(retained_ports)) != len(retained_ports) or sorted(retained_ports) != list(
        range(len(retained_ports))
    ):
        raise ValueError(f"reduced port map has non-contiguous logical ports: {path}")
    return mapping


def reduce_raw_matrix(
    node_ids: list[str], matrix: np.ndarray, port_map: dict[str, int]
) -> np.ndarray:
    if set(node_ids) != set(port_map):
        missing = sorted(set(node_ids) - set(port_map))
        extra = sorted(set(port_map) - set(node_ids))
        raise ValueError(f"reduced port map node mismatch: missing={missing}, extra={extra}")
    retained_port_count = sum(port >= 0 for port in port_map.values())
    reduced = np.zeros((retained_port_count, retained_port_count), dtype=float)
    for src, row in enumerate(matrix):
        reduced_src = port_map[node_ids[src]]
        if reduced_src < 0:
            continue
        for dst, demand in enumerate(row):
            reduced_dst = port_map[node_ids[dst]]
            if demand != 0.0 and reduced_dst >= 0 and reduced_src != reduced_dst:
                reduced[reduced_src, reduced_dst] += demand
    return reduced


def aggregate_raw_matrix(
    node_ids: list[str], matrix: np.ndarray, port_map: dict[str, int]
) -> np.ndarray:
    if set(node_ids) != set(port_map):
        missing = sorted(set(node_ids) - set(port_map))
        extra = sorted(set(port_map) - set(node_ids))
        raise ValueError(f"aggregated port map node mismatch: missing={missing}, extra={extra}")
    target_port_count = 1 + max(port_map.values())
    aggregated = np.zeros((target_port_count, target_port_count), dtype=float)
    for src, row in enumerate(matrix):
        for dst, demand in enumerate(row):
            if demand == 0.0 or src == dst:
                continue
            reduced_src = port_map[node_ids[src]]
            reduced_dst = port_map[node_ids[dst]]
            if reduced_src != reduced_dst:
                aggregated[reduced_src, reduced_dst] += demand
    return aggregated


def expand_raw_matrix(
    node_ids: list[str], matrix: np.ndarray, port_map: dict[str, list[tuple[int, float]]]
) -> np.ndarray:
    if set(node_ids) != set(port_map):
        missing = sorted(set(node_ids) - set(port_map))
        extra = sorted(set(port_map) - set(node_ids))
        raise ValueError(f"expanded port map node mismatch: missing={missing}, extra={extra}")
    target_port_count = 1 + max(port for ports in port_map.values() for port, _ in ports)
    expanded = np.zeros((target_port_count, target_port_count), dtype=float)
    for src, row in enumerate(matrix):
        for dst, demand in enumerate(row):
            if demand == 0.0 or src == dst:
                continue
            pairs = [
                (src_port, dst_port, src_weight * dst_weight)
                for src_port, src_weight in port_map[node_ids[src]]
                for dst_port, dst_weight in port_map[node_ids[dst]]
                if src_port != dst_port
            ]
            weight_total = sum(weight for _, _, weight in pairs)
            if weight_total <= 0.0:
                raise ValueError(
                    f"cannot distribute raw demand from {node_ids[src]} to {node_ids[dst]}"
                )
            for src_port, dst_port, weight in pairs:
                expanded[src_port, dst_port] += demand * weight / weight_total
    return expanded


def read_converted_matrix(matrix_path: Path) -> np.ndarray:
    lines = [line.strip() for line in matrix_path.read_text(encoding="ascii").splitlines() if line.strip()]
    try:
        num_ports = int(next(line.split()[1] for line in lines if line.startswith("num_ports ")))
        epoch_start = lines.index("epoch 0") + 1
    except (StopIteration, ValueError) as error:
        raise ValueError(f"invalid converted matrix file {matrix_path}") from error
    rows = [[float(value) for value in lines[epoch_start + row].split()] for row in range(num_ports)]
    matrix = np.array(rows, dtype=float)
    if matrix.shape != (num_ports, num_ports):
        raise ValueError(f"unexpected matrix dimensions in {matrix_path}")
    return matrix


def matrix_share_percent(matrix: np.ndarray) -> np.ndarray:
    total = float(matrix.sum())
    if total <= 0.0:
        raise ValueError("traffic matrix has no non-self demand")
    return matrix * 100.0 / total


def plot_pair(
    raw: np.ndarray,
    converted: np.ndarray,
    output_path: Path,
    title: str,
    converted_label: str,
    raw_label: str = "Raw SNDlib demand",
) -> None:
    raw_share = matrix_share_percent(raw)
    converted_share = matrix_share_percent(converted)
    positive_values = np.concatenate([raw_share[raw_share > 0.0], converted_share[converted_share > 0.0]])
    if positive_values.size == 0:
        raise ValueError("traffic matrix has no positive OD demand")
    norm = PowerNorm(gamma=0.55, vmin=0.0, vmax=float(np.percentile(positive_values, 99.0)))
    figure, axes = plt.subplots(1, 2, figsize=(14, 6), constrained_layout=True)
    images = []
    for axis, matrix, label in zip(
        axes,
        (raw_share, converted_share),
        (raw_label, converted_label),
    ):
        image = axis.imshow(matrix, cmap="Reds", norm=norm, aspect="auto")
        images.append(image)
        axis.set_title(label)
        axis.set_xlabel("Destination port")
        axis.set_ylabel("Source port")
    figure.colorbar(
        images[-1],
        ax=axes,
        label="OD demand share (% of matrix total; P99-clipped color scale)",
    )
    figure.suptitle(title)
    figure.savefig(output_path, dpi=180)
    plt.close(figure)


def main() -> int:
    args = parse_args()
    if args.epochs_per_output != 1:
        raise SystemExit("heatmap plotting requires --epochs-per-output 1")
    if args.input_file_list is None:
        xml_files = sorted(args.input_dir.glob("*.xml"))
    else:
        entries = [
            line.strip()
            for line in args.input_file_list.read_text(encoding="utf-8").splitlines()
            if line.strip()
        ]
        xml_files = [
            Path(entry) if Path(entry).is_absolute() else Path.cwd() / entry
            for entry in entries
        ]
        if any(path.suffix != ".xml" for path in xml_files):
            raise SystemExit("input file list contains a non-XML path")
        if any(not path.is_file() for path in xml_files):
            raise SystemExit("input file list contains a missing XML file")
        xml_files = [path.resolve() for path in xml_files]
        if len(set(xml_files)) != len(xml_files):
            raise SystemExit("input file list contains a duplicate XML path")
    if not xml_files:
        raise SystemExit(f"no XML files found in {args.input_dir}")
    part_names = [line.strip() for line in args.selection_file.read_text(encoding="ascii").splitlines()]
    part_names = [name for name in part_names if name]
    if not part_names:
        raise SystemExit(f"no selected parts in {args.selection_file}")

    host_node_id_pattern = (
        re.compile(args.host_node_id_regex) if args.host_node_id_regex is not None else None
    )

    expanded_port_map_path = args.matrix_dir / "expanded-port-map.csv"
    expanded_port_map = (
        read_expanded_port_map(expanded_port_map_path)
        if expanded_port_map_path.is_file()
        else None
    )
    reduced_port_map_path = args.matrix_dir / "reduced-port-map.csv"
    reduced_port_map = (
        read_reduced_port_map(reduced_port_map_path)
        if reduced_port_map_path.is_file()
        else None
    )
    aggregated_port_map_path = args.matrix_dir / "aggregated-port-map.csv"
    aggregated_port_map = (
        read_aggregated_port_map(aggregated_port_map_path)
        if aggregated_port_map_path.is_file()
        else None
    )

    args.output_dir.mkdir(parents=True, exist_ok=True)
    for part_name in part_names:
        match = EPOCH_RE.fullmatch(part_name)
        if match is None:
            raise SystemExit(f"invalid epoch matrix name in selection file: {part_name}")
        epoch_index = int(match.group(1))
        if epoch_index >= len(xml_files):
            raise SystemExit(f"epoch matrix {part_name} has no matching XML epoch")
        if xml_files[epoch_index].stem != match.group(2):
            raise SystemExit(f"epoch matrix {part_name} does not match its source XML manifest entry")
        raw_node_ids, raw_matrix = read_raw_matrix(xml_files[epoch_index], host_node_id_pattern)
        raw_label = "Raw SNDlib demand"
        if expanded_port_map is not None:
            raw_matrix = expand_raw_matrix(raw_node_ids, raw_matrix, expanded_port_map)
            raw_label = "Raw SNDlib demand (expanded)"
        elif reduced_port_map is not None:
            raw_matrix = reduce_raw_matrix(raw_node_ids, raw_matrix, reduced_port_map)
            raw_label = "Raw SNDlib demand (cold nodes dropped)"
        elif aggregated_port_map is not None:
            raw_matrix = aggregate_raw_matrix(raw_node_ids, raw_matrix, aggregated_port_map)
            raw_label = "Raw SNDlib demand (aggregated)"
        converted_matrix = read_converted_matrix(args.matrix_dir / part_name)
        if raw_matrix.shape != converted_matrix.shape:
            raise SystemExit(f"matrix-size mismatch for {part_name}")
        plot_pair(
            raw_matrix,
            converted_matrix,
            args.output_dir / f"{Path(part_name).stem}-raw-vs-fitted.png",
            f"{args.mode}: {part_name} ({xml_files[epoch_index].name})",
            f"{args.mode} traffic matrix",
            raw_label,
        )
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
