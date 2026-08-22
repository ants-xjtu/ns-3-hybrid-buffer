#!/usr/bin/env python3

import argparse
import bisect
import csv
import os
import random
import shutil
import subprocess
import sys
import tempfile
from collections import deque
from pathlib import Path


DEFAULT_PORT_COUNT = 32


def validate_port_count(port_count: int) -> int:
    if port_count < 2:
        raise ValueError("port_count must be at least 2")
    return port_count


def port_columns_for(port_count: int) -> list[str]:
    return [f"port{i}_bytes" for i in range(validate_port_count(port_count))]


def fieldnames_for(port_count: int) -> list[str]:
    return ["time_us"] + port_columns_for(port_count)


def report_progress(
    enabled: bool,
    label: str,
    processed_rows: int,
    total_rows: int | None = None,
) -> None:
    if not enabled:
        return
    if total_rows is None:
        print(f"[progress] {label}: rows={processed_rows}", file=sys.stderr, flush=True)
        return
    print(
        f"[progress] {label}: rows={processed_rows}/{total_rows}",
        file=sys.stderr,
        flush=True,
    )


def report_stage_progress_note(enabled: bool) -> None:
    if not enabled:
        return
    print(
        "[progress] fixed-bin fast path uses stage progress; --progress-every-rows only affects Python row-scanning stages",
        file=sys.stderr,
        flush=True,
    )


def validate_args(
    target_gbps: float,
    scale_window_us: int,
    range_start_us: int | None,
    range_end_us: int | None,
) -> None:
    if target_gbps <= 0:
        raise ValueError("target_gbps must be positive")
    if scale_window_us <= 0:
        raise ValueError("scale_window_us must be positive")
    if range_start_us is not None and range_end_us is not None and range_end_us <= range_start_us:
        raise ValueError("range_end_us must be greater than range_start_us")


def validate_sampling_args(
    num_segments: int | None,
    segment_us: int | None,
    min_total_bytes: int,
    segments_per_trace: int = 1,
) -> None:
    if num_segments is None or num_segments <= 0:
        raise ValueError("sample-segments mode requires a positive --num-segments")
    if segment_us is None or segment_us <= 0:
        raise ValueError("sample-segments mode requires a positive --segment-us")
    if segments_per_trace <= 0:
        raise ValueError("segments_per_trace must be positive")
    if min_total_bytes < 0:
        raise ValueError("min_total_bytes must be non-negative")


def validate_fixed_bin_args(segment_us: int, input_bin_us: int) -> int:
    if input_bin_us <= 0:
        raise ValueError("input_bin_us must be positive")
    if segment_us % input_bin_us != 0:
        raise ValueError("segment_us must be divisible by input_bin_us")
    return segment_us // input_bin_us


def parse_row(
    row: dict[str, str],
    line_number: int,
    port_count: int = DEFAULT_PORT_COUNT,
) -> dict[str, int]:
    try:
        converted = {"time_us": int(row["time_us"])}
        for column in port_columns_for(port_count):
            value = row[column]
            if value is None:
                raise ValueError(f"missing {column}")
            converted[column] = int(value)
    except (KeyError, TypeError, ValueError) as exc:
        raise ValueError(f"Malformed row at line {line_number}: {exc}") from exc
    return converted


def iter_rows(input_csv: Path, port_count: int = DEFAULT_PORT_COUNT):
    with input_csv.open(newline="", encoding="ascii") as handle:
        reader = csv.DictReader(handle)
        for line_number, row in enumerate(reader, start=2):
            yield parse_row(row, line_number, port_count=port_count)


def load_rows(input_csv: Path, port_count: int = DEFAULT_PORT_COUNT) -> list[dict[str, int]]:
    return list(iter_rows(input_csv, port_count=port_count))


def row_total_bytes(
    row: dict[str, int],
    port_count: int = DEFAULT_PORT_COUNT,
    source_port: int | None = None,
) -> int:
    validate_source_port(source_port, port_count)
    return sum(
        row[column]
        for port, column in enumerate(port_columns_for(port_count))
        if port != source_port
    )


def validate_source_port(source_port: int | None, port_count: int) -> None:
    if source_port is not None and not 0 <= source_port < port_count:
        raise ValueError(f"source_port must be in [0, {port_count})")


def validate_trace_count(trace_count: int, port_count: int) -> None:
    validate_port_count(port_count)
    if trace_count > port_count:
        raise ValueError(
            f"trace count {trace_count} exceeds configured port count {port_count}"
        )


def in_time_range(time_us: int, range_start_us: int | None, range_end_us: int | None) -> bool:
    if range_start_us is not None and time_us < range_start_us:
        return False
    if range_end_us is not None and time_us >= range_end_us:
        return False
    return True


def window_start_for(time_us: int, scale_window_us: int) -> int:
    return (time_us // scale_window_us) * scale_window_us


def collect_window_totals(
    input_csv: Path,
    scale_window_us: int,
    range_start_us: int | None,
    range_end_us: int | None,
    zero_base_time: bool,
    port_count: int = DEFAULT_PORT_COUNT,
    source_port: int | None = None,
) -> tuple[dict[int, int], int | None]:
    validate_source_port(source_port, port_count)
    window_totals: dict[int, int] = {}
    base_time_us = None

    for row in iter_rows(input_csv, port_count=port_count):
        if zero_base_time and base_time_us is None:
            base_time_us = row["time_us"]
        if not in_time_range(row["time_us"], range_start_us, range_end_us):
            continue
        window_start = window_start_for(row["time_us"], scale_window_us)
        window_totals[window_start] = window_totals.get(window_start, 0) + row_total_bytes(
            row, port_count=port_count, source_port=source_port
        )

    return window_totals, base_time_us


def compute_window_scales(window_totals: dict[int, int], target_gbps: float, scale_window_us: int) -> dict[int, float]:
    window_seconds = scale_window_us / 1_000_000
    scales = {}
    for window_start, total_bytes in window_totals.items():
        current_gbps = (total_bytes * 8) / window_seconds / 1_000_000_000
        scales[window_start] = target_gbps / current_gbps if current_gbps > 0 else 1.0
    return scales


def scale_row_values(
    row: dict[str, int],
    scale: float,
    port_count: int = DEFAULT_PORT_COUNT,
    source_port: int | None = None,
) -> dict[str, int]:
    validate_source_port(source_port, port_count)
    scaled = {"time_us": row["time_us"]}
    for port, column in enumerate(port_columns_for(port_count)):
        scaled[column] = 0 if port == source_port else round(row[column] * scale)
    return scaled


def iter_scaled_rows(
    input_csv: Path,
    window_scales: dict[int, float],
    scale_window_us: int,
    range_start_us: int | None,
    range_end_us: int | None,
    zero_base_time: bool,
    base_time_us: int | None,
    port_count: int = DEFAULT_PORT_COUNT,
    source_port: int | None = None,
):
    validate_source_port(source_port, port_count)
    for row in iter_rows(input_csv, port_count=port_count):
        output_row = row
        if in_time_range(row["time_us"], range_start_us, range_end_us):
            scale = window_scales.get(window_start_for(row["time_us"], scale_window_us), 1.0)
            output_row = scale_row_values(
                row, scale, port_count=port_count, source_port=source_port
            )
        else:
            output_row = dict(row)
            if source_port is not None:
                output_row[f"port{source_port}_bytes"] = 0

        if zero_base_time and base_time_us is not None:
            output_row["time_us"] -= base_time_us
        yield output_row


def scale_rows(
    input_csv: Path,
    target_gbps: float,
    scale_window_us: int,
    range_start_us: int | None,
    range_end_us: int | None,
    zero_base_time: bool = False,
    port_count: int = DEFAULT_PORT_COUNT,
    source_port: int | None = None,
) -> list[dict[str, int]]:
    window_totals, base_time_us = collect_window_totals(
        input_csv=input_csv,
        scale_window_us=scale_window_us,
        range_start_us=range_start_us,
        range_end_us=range_end_us,
        zero_base_time=zero_base_time,
        port_count=port_count,
        source_port=source_port,
    )
    window_scales = compute_window_scales(window_totals, target_gbps, scale_window_us)
    return list(
        iter_scaled_rows(
            input_csv=input_csv,
            window_scales=window_scales,
            scale_window_us=scale_window_us,
            range_start_us=range_start_us,
            range_end_us=range_end_us,
            zero_base_time=zero_base_time,
            base_time_us=base_time_us,
            port_count=port_count,
            source_port=source_port,
        )
    )


def write_rows(
    rows,
    output_csv: Path,
    port_count: int = DEFAULT_PORT_COUNT,
) -> int:
    with output_csv.open("w", newline="", encoding="ascii") as handle:
        writer = csv.DictWriter(handle, fieldnames=fieldnames_for(port_count))
        writer.writeheader()
        count = 0
        for row in rows:
            writer.writerow(row)
            count += 1
    return count


def count_data_rows(
    input_csv: Path,
    progress: bool = False,
    progress_every_rows: int = 100_000,
    port_count: int = DEFAULT_PORT_COUNT,
) -> int:
    try:
        result = subprocess.run(
            ["wc", "-l", str(input_csv)],
            check=True,
            capture_output=True,
            text=True,
        )
        line_count = int(result.stdout.strip().split()[0])
        count = max(0, line_count - 1)
        report_progress(progress, "counting rows", count)
        return count
    except (subprocess.SubprocessError, OSError, ValueError, IndexError):
        pass

    count = 0
    with input_csv.open(newline="", encoding="ascii") as handle:
        reader = csv.DictReader(handle)
        for line_number, row in enumerate(reader, start=2):
            parse_row(row, line_number, port_count=port_count)
            count += 1
            if progress and count % progress_every_rows == 0:
                report_progress(True, "counting rows", count)
    report_progress(progress, "counting rows", count)
    return count


def build_row_totals_index(
    input_csv: Path,
    port_count: int = DEFAULT_PORT_COUNT,
) -> dict[str, list[int]]:
    times_us = []
    prefix_total_bytes = [0]

    for row in iter_rows(input_csv, port_count=port_count):
        times_us.append(row["time_us"])
        prefix_total_bytes.append(prefix_total_bytes[-1] + row_total_bytes(row, port_count=port_count))

    return {"times_us": times_us, "prefix_total_bytes": prefix_total_bytes}


def discover_fixed_bin_candidates(
    input_csv: Path,
    rows_per_segment: int,
    input_bin_us: int,
    min_total_bytes: int,
    port_count: int = DEFAULT_PORT_COUNT,
) -> list[dict[str, int]]:
    window = deque()
    rolling_total = 0
    candidates = []

    for row_index, row in enumerate(iter_rows(input_csv, port_count=port_count)):
        time_us = row["time_us"]
        total_bytes = row_total_bytes(row, port_count=port_count)
        window.append((row_index, time_us, total_bytes))
        rolling_total += total_bytes

        if len(window) > rows_per_segment:
            _, _, removed_total = window.popleft()
            rolling_total -= removed_total

        if len(window) == rows_per_segment and rolling_total >= min_total_bytes:
            start_row_index, _, _ = window[0]
            end_row_index, _, _ = window[-1]
            candidates.append(
                {
                    "start_time_us": start_row_index * input_bin_us,
                    "end_time_us": (end_row_index + 1) * input_bin_us,
                    "start_row_index": start_row_index,
                    "end_row_index": end_row_index + 1,
                    "total_bytes": rolling_total,
                }
            )

    return candidates


def segment_total_bytes(row_index: dict[str, list[int]], start_us: int, end_us: int) -> int:
    times_us = row_index["times_us"]
    prefix_total_bytes = row_index["prefix_total_bytes"]
    left = bisect.bisect_left(times_us, start_us)
    right = bisect.bisect_left(times_us, end_us)
    return prefix_total_bytes[right] - prefix_total_bytes[left]


def sample_segments(
    row_index: dict[str, list[int]],
    num_segments: int,
    segment_us: int,
    min_total_bytes: int,
    seed: int,
) -> list[dict[str, int]]:
    validate_sampling_args(num_segments, segment_us, min_total_bytes)
    times_us = row_index["times_us"]
    if not times_us:
        raise ValueError("Unable to sample the requested number of valid non-overlapping segments")

    min_time_us = times_us[0]
    max_start_us = times_us[-1] - segment_us + 1
    if max_start_us < min_time_us:
        raise ValueError("Unable to sample the requested number of valid non-overlapping segments")

    rng = random.Random(seed)
    segments = []
    seen_starts = set()
    max_attempts = max(10_000, num_segments * 2_000)

    for _ in range(max_attempts):
        start_us = rng.randint(min_time_us, max_start_us)
        if start_us in seen_starts:
            continue
        seen_starts.add(start_us)
        end_us = start_us + segment_us
        if any(not (end_us <= existing["start_us"] or start_us >= existing["end_us"]) for existing in segments):
            continue
        if segment_total_bytes(row_index, start_us, end_us) < min_total_bytes:
            continue
        segments.append({"start_us": start_us, "end_us": end_us})
        if len(segments) == num_segments:
            return sorted(segments, key=lambda segment: segment["start_us"])

    raise ValueError("Unable to sample the requested number of valid non-overlapping segments")


def sample_fixed_bin_segments(
    candidates: list[dict[str, int]],
    num_segments: int,
    seed: int,
) -> list[dict[str, int]]:
    if len(candidates) < num_segments:
        raise ValueError("Unable to sample the requested number of valid non-overlapping segments")

    rng = random.Random(seed)
    shuffled = list(candidates)
    rng.shuffle(shuffled)
    segments = []

    for candidate in shuffled:
        if any(
            not (
                candidate["end_row_index"] <= existing["start_row_index"]
                or candidate["start_row_index"] >= existing["end_row_index"]
            )
            for existing in segments
        ):
            continue
        segments.append(dict(candidate))
        if len(segments) == num_segments:
            return sorted(segments, key=lambda segment: segment["start_row_index"])

    raise ValueError("Unable to sample the requested number of valid non-overlapping segments")


def sample_fixed_bin_row_blocks(
    total_rows: int,
    rows_per_segment: int,
    input_bin_us: int,
    num_segments: int,
    seed: int,
) -> list[dict[str, int]]:
    if total_rows < rows_per_segment:
        raise ValueError("Unable to sample the requested number of valid non-overlapping segments")

    max_block_index = total_rows // rows_per_segment
    if max_block_index < num_segments:
        raise ValueError("Unable to sample the requested number of valid non-overlapping segments")

    rng = random.Random(seed)
    chosen_block_indexes = sorted(rng.sample(range(max_block_index), num_segments))
    segments = []
    for block_index in chosen_block_indexes:
        start_row_index = block_index * rows_per_segment
        end_row_index = start_row_index + rows_per_segment
        segments.append(
            {
                "start_time_us": start_row_index * input_bin_us,
                "end_time_us": end_row_index * input_bin_us,
                "start_row_index": start_row_index,
                "end_row_index": end_row_index,
            }
        )
    return segments


def group_segments_for_traces(
    segments: list[dict[str, int]],
    num_traces: int,
    segments_per_trace: int,
    seed: int,
) -> list[list[dict[str, int]]]:
    expected = num_traces * segments_per_trace
    if len(segments) != expected:
        raise ValueError(f"expected {expected} sampled segments, got {len(segments)}")

    if segments_per_trace == 1:
        return [[dict(segment)] for segment in segments]

    shuffled = [dict(segment) for segment in segments]
    rng = random.Random(seed)
    rng.shuffle(shuffled)

    groups: list[list[dict[str, int]]] = [[] for _ in range(num_traces)]
    for index, segment in enumerate(shuffled):
        groups[index % num_traces].append(segment)

    return groups


def iter_concatenated_segment_rows(
    temp_paths: list[Path],
    segment_us: int,
    port_count: int = DEFAULT_PORT_COUNT,
):
    for segment_index, temp_path in enumerate(temp_paths):
        base_time_us = None
        output_offset_us = segment_index * segment_us
        for row in iter_rows(temp_path, port_count=port_count):
            if base_time_us is None:
                base_time_us = row["time_us"]
            output_row = dict(row)
            output_row["time_us"] = output_offset_us + row["time_us"] - base_time_us
            yield output_row


def collect_concatenated_window_totals(
    temp_paths: list[Path],
    segment_us: int,
    scale_window_us: int,
    port_count: int = DEFAULT_PORT_COUNT,
    source_port: int | None = None,
) -> dict[int, int]:
    validate_source_port(source_port, port_count)
    window_totals: dict[int, int] = {}
    for row in iter_concatenated_segment_rows(temp_paths, segment_us, port_count=port_count):
        window_start = window_start_for(row["time_us"], scale_window_us)
        window_totals[window_start] = window_totals.get(window_start, 0) + row_total_bytes(
            row, port_count=port_count, source_port=source_port
        )
    return window_totals


def iter_scaled_concatenated_segment_rows(
    temp_paths: list[Path],
    window_scales: dict[int, float],
    segment_us: int,
    scale_window_us: int,
    port_count: int = DEFAULT_PORT_COUNT,
    source_port: int | None = None,
):
    validate_source_port(source_port, port_count)
    for row in iter_concatenated_segment_rows(temp_paths, segment_us, port_count=port_count):
        scale = window_scales.get(window_start_for(row["time_us"], scale_window_us), 1.0)
        yield scale_row_values(
            row, scale, port_count=port_count, source_port=source_port
        )


def collect_temp_window_totals(
    temp_path: Path,
    scale_window_us: int,
    port_count: int = DEFAULT_PORT_COUNT,
    source_port: int | None = None,
) -> tuple[dict[int, int], int | None]:
    validate_source_port(source_port, port_count)
    window_totals: dict[int, int] = {}
    base_time_us = None
    for row in iter_rows(temp_path, port_count=port_count):
        if base_time_us is None:
            base_time_us = row["time_us"]
        window_start = window_start_for(row["time_us"], scale_window_us)
        window_totals[window_start] = window_totals.get(window_start, 0) + row_total_bytes(
            row, port_count=port_count, source_port=source_port
        )
    return window_totals, base_time_us


def write_sampled_segments(
    input_csv: Path,
    segments: list[dict[str, int]],
    output_dir: Path,
    target_gbps: float,
    scale_window_us: int,
    zero_base_time: bool,
    port_count: int = DEFAULT_PORT_COUNT,
) -> list[Path]:
    validate_trace_count(len(segments), port_count)
    output_dir.mkdir(parents=True, exist_ok=True)
    paths = []

    with tempfile.TemporaryDirectory(dir=output_dir) as tmpdir:
        temp_dir = Path(tmpdir)
        temp_paths = [temp_dir / f"segment-{index:02d}.csv" for index in range(len(segments))]

        handles = []
        writers = []
        sorted_pairs = sorted(enumerate(segments), key=lambda pair: pair[1]["start_us"])
        try:
            for temp_path in temp_paths:
                handle = temp_path.open("w", newline="", encoding="ascii")
                writer = csv.DictWriter(handle, fieldnames=fieldnames_for(port_count))
                writer.writeheader()
                handles.append(handle)
                writers.append(writer)

            pair_index = 0
            for row in iter_rows(input_csv, port_count=port_count):
                time_us = row["time_us"]
                while pair_index < len(sorted_pairs) and time_us >= sorted_pairs[pair_index][1]["end_us"]:
                    pair_index += 1
                if pair_index >= len(sorted_pairs):
                    break
                original_index, segment = sorted_pairs[pair_index]
                if time_us < segment["start_us"]:
                    continue
                writers[original_index].writerow(row)
        finally:
            for handle in handles:
                handle.close()

        for index, temp_path in enumerate(temp_paths):
            window_totals, base_time_us = collect_temp_window_totals(
                temp_path,
                scale_window_us,
                port_count=port_count,
                source_port=index,
            )
            window_scales = compute_window_scales(window_totals, target_gbps, scale_window_us)
            output_path = output_dir / f"trace-{index:02d}.csv"
            count = write_rows(
                iter_scaled_rows(
                    input_csv=temp_path,
                    window_scales=window_scales,
                    scale_window_us=scale_window_us,
                    range_start_us=None,
                    range_end_us=None,
                    zero_base_time=zero_base_time,
                    base_time_us=base_time_us,
                    port_count=port_count,
                    source_port=index,
                ),
                output_path,
                port_count=port_count,
            )
            if count == 0:
                raise ValueError(f"Sampled segment {index} did not contain any rows")
            paths.append(output_path)

    return paths


def extract_fixed_bin_segments_with_awk(
    input_csv: Path,
    segments: list[dict[str, int]],
    output_dir: Path,
    input_bin_us: int,
    progress: bool = False,
    progress_every_rows: int = 100_000,
) -> list[Path]:
    del progress_every_rows
    output_dir.mkdir(parents=True, exist_ok=True)
    output_paths = [Path(segment.get("output_path", output_dir / f"segment-{index:02d}.csv")) for index, segment in enumerate(segments)]
    spec_path = output_dir / "segment-spec.tsv"

    spec_lines = []
    for index, segment in enumerate(segments):
        spec_lines.append(
            "\t".join(
                [
                    str(index),
                    str(segment["start_row_index"]),
                    str(segment["end_row_index"]),
                    str(output_paths[index]),
                ]
            )
        )
    spec_path.write_text("\n".join(spec_lines) + ("\n" if spec_lines else ""), encoding="ascii")

    # Performance notes:
    #   * FS="\1" prevents awk from splitting each of ~tens-of-millions of lines
    #     into 32 fields; the body never needs $1..$NF.
    #   * Segments are pre-sorted and non-overlapping, so we walk them with a
    #     cursor and `exit` once past the last one — no inner per-row loop.
    #   * sub(/^[^,]+/, ...) rewrites the leading time field in-place without
    #     a split+join pass.
    #   * cur_path is cached as a scalar so per-line work is just an int
    #     compare and a redirected print on the rare matching rows.
    awk_program = (
        'BEGIN { FS="\\1"; OFS="," }\n'
        'NR==FNR {\n'
        '  split($0, parts, "\\t");\n'
        '  idx=parts[1]+0; start[idx]=parts[2]+0; stop[idx]=parts[3]+0; path[idx]=parts[4]; count=idx+1;\n'
        '  next\n'
        '}\n'
        'FNR==1 {\n'
        '  for (i=0; i<count; i++) print $0 > path[i];\n'
        '  cur=0; cur_start=start[0]; cur_stop=stop[0]; cur_path=path[0];\n'
        '  next\n'
        '}\n'
        '{\n'
        '  row=FNR-2;\n'
        '  if (row >= cur_stop) {\n'
        '    cur++;\n'
        '    if (cur >= count) exit;\n'
        '    cur_start=start[cur]; cur_stop=stop[cur]; cur_path=path[cur];\n'
        '  }\n'
        '  if (row >= cur_start) {\n'
        '    sub(/^[^,]+/, row * BIN_US);\n'
        '    print > cur_path;\n'
        '  }\n'
        '}\n'
    )

    awk_binary = shutil.which("mawk") or "awk"
    env = {**os.environ, "LC_ALL": "C"}

    report_progress(progress, "extracting segments", 0)
    try:
        subprocess.run(
            [awk_binary, f"-vBIN_US={input_bin_us}", awk_program, str(spec_path), str(input_csv)],
            check=True,
            capture_output=True,
            text=True,
            env=env,
        )
    except subprocess.CalledProcessError as exc:
        raise RuntimeError(f"awk segment extraction failed: {exc.stderr}") from exc
    finally:
        spec_path.unlink(missing_ok=True)
    report_progress(progress, "extracting segments", max(segment["end_row_index"] for segment in segments) if segments else 0)
    return output_paths


def extract_fixed_bin_segment_groups_with_awk(
    input_csv: Path,
    segment_groups: list[list[dict[str, int]]],
    output_dir: Path,
    input_bin_us: int,
    progress: bool = False,
    progress_every_rows: int = 100_000,
) -> list[list[Path]]:
    flat_segments = []
    grouped_paths: list[list[Path]] = []
    for trace_index, group in enumerate(segment_groups):
        path_group = []
        for segment_index, segment in enumerate(group):
            path = output_dir / f"trace-{trace_index:02d}-segment-{segment_index:02d}.csv"
            path_group.append(path)
            flat_segments.append((segment, path))
        grouped_paths.append(path_group)

    flat_segments.sort(key=lambda item: item[0]["start_row_index"])
    sorted_segments = []
    for segment, path in flat_segments:
        sorted_segment = dict(segment)
        sorted_segment["output_path"] = str(path)
        sorted_segments.append(sorted_segment)

    extract_fixed_bin_segments_with_awk(
        input_csv=input_csv,
        segments=sorted_segments,
        output_dir=output_dir,
        input_bin_us=input_bin_us,
        progress=progress,
        progress_every_rows=progress_every_rows,
    )
    return grouped_paths


def scale_extracted_segment_groups(
    temp_path_groups: list[list[Path]],
    output_dir: Path,
    target_gbps: float,
    scale_window_us: int,
    segment_us: int,
    progress: bool = False,
    port_count: int = DEFAULT_PORT_COUNT,
) -> list[Path]:
    validate_trace_count(len(temp_path_groups), port_count)
    output_dir.mkdir(parents=True, exist_ok=True)
    paths: list[Path] = []
    for trace_index, temp_paths in enumerate(temp_path_groups):
        if progress:
            print(
                f"[progress] scaling trace {trace_index + 1}/{len(temp_path_groups)} "
                f"segments={len(temp_paths)} target={target_gbps}Gbps",
                file=sys.stderr,
                flush=True,
            )
        window_totals = collect_concatenated_window_totals(
            temp_paths,
            segment_us=segment_us,
            scale_window_us=scale_window_us,
            port_count=port_count,
            source_port=trace_index,
        )
        window_scales = compute_window_scales(window_totals, target_gbps, scale_window_us)
        output_path = output_dir / f"trace-{trace_index:02d}.csv"
        count = write_rows(
            iter_scaled_concatenated_segment_rows(
                temp_paths=temp_paths,
                window_scales=window_scales,
                segment_us=segment_us,
                scale_window_us=scale_window_us,
                port_count=port_count,
                source_port=trace_index,
            ),
            output_path,
            port_count=port_count,
        )
        if count == 0:
            raise ValueError(f"Sampled trace {trace_index} did not contain any rows")
        paths.append(output_path)
    return paths


def scale_extracted_segments(
    temp_paths: list[Path],
    output_dir: Path,
    target_gbps: float,
    scale_window_us: int,
    zero_base_time: bool,
    progress: bool = False,
    port_count: int = DEFAULT_PORT_COUNT,
    segment_us: int | None = None,
) -> list[Path]:
    """Apply per-target scaling to already-extracted raw segment files."""
    del zero_base_time
    inferred_segment_us = segment_us
    if inferred_segment_us is None:
        inferred_segment_us = scale_window_us
    return scale_extracted_segment_groups(
        temp_path_groups=[[path] for path in temp_paths],
        output_dir=output_dir,
        target_gbps=target_gbps,
        scale_window_us=scale_window_us,
        segment_us=inferred_segment_us,
        progress=progress,
        port_count=port_count,
    )


def write_fixed_bin_sampled_segments(
    input_csv: Path,
    segments: list[dict[str, int]],
    output_dir: Path,
    target_gbps: float,
    scale_window_us: int,
    input_bin_us: int,
    zero_base_time: bool,
    progress: bool = False,
    progress_every_rows: int = 100_000,
    port_count: int = DEFAULT_PORT_COUNT,
    segments_per_trace: int = 1,
    seed: int = 0,
    segment_us: int | None = None,
) -> list[Path]:
    output_dir.mkdir(parents=True, exist_ok=True)

    with tempfile.TemporaryDirectory(dir=output_dir) as tmpdir:
        temp_dir = Path(tmpdir)
        del zero_base_time
        if segment_us is None:
            raise ValueError("segment_us is required for fixed-bin sampled segments")
        trace_count = len(segments) // segments_per_trace
        segment_groups = group_segments_for_traces(
            segments,
            num_traces=trace_count,
            segments_per_trace=segments_per_trace,
            seed=seed,
        )
        temp_path_groups = extract_fixed_bin_segment_groups_with_awk(
            input_csv=input_csv,
            segment_groups=segment_groups,
            output_dir=temp_dir,
            input_bin_us=input_bin_us,
            progress=progress,
            progress_every_rows=progress_every_rows,
        )

        return scale_extracted_segment_groups(
            temp_path_groups=temp_path_groups,
            output_dir=output_dir,
            target_gbps=target_gbps,
            scale_window_us=scale_window_us,
            segment_us=segment_us,
            progress=progress,
            port_count=port_count,
        )


def parse_args() -> argparse.Namespace:
    parser = argparse.ArgumentParser(
        description="Scale a wide single-node backbone CSV to a target node send bandwidth."
    )
    parser.add_argument("--input", type=Path, required=True, help="Input wide CSV")
    parser.add_argument("--output", type=Path, help="Output scaled CSV")
    parser.add_argument("--output-dir", type=Path, help="Directory for sampled trace files")
    parser.add_argument("--target-gbps", type=float, required=True, help="Target node send bandwidth")
    parser.add_argument(
        "--port-count",
        type=int,
        default=DEFAULT_PORT_COUNT,
        help="Number of switch ports. Input/output has one absolute destination column per port.",
    )
    parser.add_argument(
        "--source-port",
        type=int,
        default=None,
        help="Source port for single-output mode; its destination column is forced to zero.",
    )
    parser.add_argument("--scale-window-us", type=int, required=True, help="Scaling window in microseconds")
    parser.add_argument("--range-start-us", type=int, default=None, help="Inclusive scaling start time")
    parser.add_argument("--range-end-us", type=int, default=None, help="Exclusive scaling end time")
    parser.add_argument(
        "--zero-base-time",
        action="store_true",
        help="Shift output time_us so the first row starts at 0.",
    )
    parser.add_argument(
        "--sample-segments",
        action="store_true",
        help="Write multiple randomly sampled non-overlapping segments.",
    )
    parser.add_argument("--num-segments", type=int, default=None, help="Number of trace files to emit.")
    parser.add_argument("--segments-per-trace", type=int, default=1, help="Number of sampled segments concatenated into each trace file.")
    parser.add_argument("--segment-us", type=int, default=None, help="Length of each sampled segment in microseconds.")
    parser.add_argument("--input-bin-us", type=int, default=None, help="Fixed input bin size for fast sampled-segment mode.")
    parser.add_argument("--min-total-bytes", type=int, default=0, help="Minimum total bytes required for a sampled segment.")
    parser.add_argument("--seed", type=int, default=0, help="Random seed for segment sampling.")
    parser.add_argument("--progress", action="store_true", help="Print progress updates to stderr.")
    parser.add_argument(
        "--progress-every-rows",
        type=int,
        default=100_000,
        help="When progress is enabled, print an update every N processed rows in Python scanning stages. Fixed-bin fast path mostly reports stage progress.",
    )
    return parser.parse_args()


def main() -> int:
    args = parse_args()
    validate_args(args.target_gbps, args.scale_window_us, args.range_start_us, args.range_end_us)
    validate_port_count(args.port_count)
    validate_source_port(args.source_port, args.port_count)

    if args.sample_segments:
        validate_sampling_args(args.num_segments, args.segment_us, args.min_total_bytes, args.segments_per_trace)
        if args.output_dir is None:
            raise ValueError("sample-segments mode requires --output-dir")
        if args.input_bin_us is not None:
            report_stage_progress_note(args.progress)
            rows_per_segment = validate_fixed_bin_args(args.segment_us, args.input_bin_us)
            total_rows = count_data_rows(
                args.input,
                progress=args.progress,
                progress_every_rows=args.progress_every_rows,
                port_count=args.port_count,
            )
            segments = sample_fixed_bin_row_blocks(
                total_rows=total_rows,
                rows_per_segment=rows_per_segment,
                input_bin_us=args.input_bin_us,
                num_segments=args.num_segments * args.segments_per_trace,
                seed=args.seed,
            )
            paths = write_fixed_bin_sampled_segments(
                input_csv=args.input,
                segments=segments,
                output_dir=args.output_dir,
                target_gbps=args.target_gbps,
                scale_window_us=args.scale_window_us,
                input_bin_us=args.input_bin_us,
                zero_base_time=True,
                progress=args.progress,
                progress_every_rows=args.progress_every_rows,
                port_count=args.port_count,
                segments_per_trace=args.segments_per_trace,
                seed=args.seed,
                segment_us=args.segment_us,
            )
            print(f"Wrote {len(paths)} traces to {args.output_dir}")
            return 0
        if args.segments_per_trace != 1:
            raise ValueError("segments-per-trace > 1 requires --input-bin-us fixed-bin mode")
        row_index = build_row_totals_index(args.input, port_count=args.port_count)
        segments = sample_segments(
            row_index=row_index,
            num_segments=args.num_segments,
            segment_us=args.segment_us,
            min_total_bytes=args.min_total_bytes,
            seed=args.seed,
        )
        paths = write_sampled_segments(
            input_csv=args.input,
            segments=segments,
            output_dir=args.output_dir,
            target_gbps=args.target_gbps,
            scale_window_us=args.scale_window_us,
            zero_base_time=True,
            port_count=args.port_count,
        )
        print(f"Wrote {len(paths)} traces to {args.output_dir}")
        return 0

    if args.output is None:
        raise ValueError("single-output mode requires --output")

    window_totals, base_time_us = collect_window_totals(
        input_csv=args.input,
        scale_window_us=args.scale_window_us,
        range_start_us=args.range_start_us,
        range_end_us=args.range_end_us,
        zero_base_time=args.zero_base_time,
        port_count=args.port_count,
        source_port=args.source_port,
    )
    window_scales = compute_window_scales(window_totals, args.target_gbps, args.scale_window_us)
    count = write_rows(
        iter_scaled_rows(
            input_csv=args.input,
            window_scales=window_scales,
            scale_window_us=args.scale_window_us,
            range_start_us=args.range_start_us,
            range_end_us=args.range_end_us,
            zero_base_time=args.zero_base_time,
            base_time_us=base_time_us,
            port_count=args.port_count,
            source_port=args.source_port,
        ),
        args.output,
        port_count=args.port_count,
    )
    print(f"Wrote {count} rows to {args.output}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
