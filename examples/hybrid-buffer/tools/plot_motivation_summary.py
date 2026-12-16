#!/usr/bin/env python3
"""Compare buffer and VOQ traces from one motivation scenario.

The input layout is the one produced by ``run-motivation.sh``::

    scenario-dir/<bm>/sram/sram-buffer-usage-<test-prefix>-<bm>.csv
    scenario-dir/<bm>/dram/dram-buffer-usage-<test-prefix>-<bm>.csv
    scenario-dir/<bm>/wbuffer/wcache-usage-<test-prefix>-<bm>.csv
    scenario-dir/<bm>/stats/voq-stats-<test-prefix>-<bm>.csv

The script reads one BM at a time and aggregates into time bins while reading;
it never keeps the raw trace rows in memory.  Occupancy bins use the last event
seen in a bin (including the last event at an equal timestamp).  Throughput
rows describe half-open ``start,end`` intervals.  Each bin contains the rate
weighted by interval coverage over the full bin width, so uncovered gaps are
zero.  Empty fields in the output CSV mean that the corresponding source was
not available; they are deliberately different from a measured zero.
"""

from __future__ import annotations

import argparse
import csv
import math
import sys
from collections import defaultdict
from dataclasses import dataclass
from pathlib import Path
from typing import Iterable

import matplotlib

matplotlib.use("Agg")
import matplotlib.pyplot as plt


BYTES_PER_KIB = 1024.0
BYTES_PER_MIB = 1024.0 * 1024.0
DEFAULT_BMS = "dt bbm"
DEVICES = ("sram", "dram", "wcache")
THROUGHPUT_FIELDS = ("read_gbps", "write_gbps", "total_gbps")


def positive_int(value: str) -> int:
    """argparse converter for strictly positive integer options."""

    try:
        number = int(value)
    except ValueError as exc:
        raise argparse.ArgumentTypeError("must be a positive integer") from exc
    if number <= 0:
        raise argparse.ArgumentTypeError("must be a positive integer")
    return number


def parse_bms(value: str | Iterable[str]) -> list[str]:
    """Parse the space/comma separated BM list while preserving its order."""

    parts: list[str] = []
    values = (value,) if isinstance(value, str) else value
    for item in values:
        parts.extend(str(item).replace(",", " ").split())
    result = list(dict.fromkeys(item.strip() for item in parts if item.strip()))
    if not result:
        raise ValueError("--bms must contain at least one BM")
    if any("/" in item or item in {".", ".."} for item in result):
        raise ValueError("--bms contains an invalid directory name")
    return result


def seconds_to_us(value: str | float) -> float:
    """Convert simulator seconds to real microseconds without changing units."""

    seconds = float(value)
    if not math.isfinite(seconds) or seconds < 0:
        raise ValueError(f"invalid non-negative time value: {value!r}")
    return seconds * 1_000_000.0


def bin_start(time_us: float, bin_us: int) -> int:
    return int(math.floor(time_us / bin_us + 1e-12)) * bin_us


def bytes_to_kib(value: float) -> float:
    return value / BYTES_PER_KIB


def bytes_to_mib(value: float) -> float:
    return value / BYTES_PER_MIB


@dataclass
class Diagnostics:
    output_dir: Path
    warnings: list[str]

    def warning(self, message: str) -> None:
        self.warnings.append(message)
        print(f"WARNING: {message}", file=sys.stderr)

    def flush(self) -> None:
        if not self.warnings:
            return
        self.output_dir.mkdir(parents=True, exist_ok=True)
        with (self.output_dir / "warnings.log").open("w", encoding="utf-8") as handle:
            for message in self.warnings:
                handle.write(message + "\n")


def parse_args(argv: list[str] | None = None) -> argparse.Namespace:
    parser = argparse.ArgumentParser(
        description="Compare one motivation scenario across buffer-management policies."
    )
    parser.add_argument(
        "--scenario-dir",
        type=Path,
        required=True,
        help="Scenario result directory containing one directory per BM.",
    )
    parser.add_argument(
        "--test-prefix",
        required=True,
        help="Simulation test prefix; '<prefix>-<bm>' is used as the test name.",
    )
    parser.add_argument(
        "--bms",
        default=DEFAULT_BMS,
        help="Space-separated BM directory names (default: %(default)s).",
    )
    parser.add_argument(
        "--output-dir",
        type=Path,
        default=None,
        help="Output directory (default: SCENARIO_DIR/plots/summary).",
    )
    parser.add_argument(
        "--bin-us",
        type=positive_int,
        default=1,
        help="Positive aggregation-bin width in microseconds (default: %(default)s).",
    )
    parser.add_argument(
        "--paper-summary",
        action="store_true",
        help="Write only the two wide summary CSVs and skip plots and auxiliary outputs.",
    )
    return parser.parse_args(argv)


def apply_plot_style() -> None:
    style_path = Path(__file__).resolve().parent / "paper.mplstyle"
    if style_path.exists():
        plt.style.use(str(style_path))
    matplotlib.rcParams["text.usetex"] = False
    matplotlib.rcParams["font.family"] = "DejaVu Sans"
    matplotlib.rcParams["font.size"] = 9
    matplotlib.rcParams["axes.titlesize"] = 11
    matplotlib.rcParams["axes.labelsize"] = 10
    matplotlib.rcParams["legend.fontsize"] = 8
    matplotlib.rcParams["xtick.labelsize"] = 9
    matplotlib.rcParams["ytick.labelsize"] = 9
    matplotlib.rcParams["axes.linewidth"] = 0.8
    matplotlib.rcParams["grid.linewidth"] = 0.6
    matplotlib.rcParams["lines.linewidth"] = 1.5


def save_figure(fig, path: Path) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    fig.tight_layout()
    fig.savefig(path, dpi=160, bbox_inches="tight")
    fig.savefig(path.with_suffix(".pdf"), bbox_inches="tight")
    plt.close(fig)


def _read_csv(path: Path, diagnostics: Diagnostics):
    try:
        handle = path.open(newline="", encoding="utf-8-sig")
    except (OSError, UnicodeError) as exc:
        diagnostics.warning(f"cannot read {path}: {exc}")
        return None, None
    try:
        reader = csv.DictReader(handle)
        fields = reader.fieldnames or []
        if not fields:
            diagnostics.warning(f"{path} is empty or has no CSV header")
            handle.close()
            return None, None
        return handle, reader
    except (csv.Error, UnicodeError) as exc:
        diagnostics.warning(f"cannot parse CSV header {path}: {exc}")
        handle.close()
        return None, None


def _resolve_file(run_dir: Path, subdir: str, prefix: str, test_name: str) -> Path | None:
    directory = run_dir / subdir
    expected = directory / f"{prefix}-{test_name}.csv"
    if expected.is_file():
        return expected
    return None


def _parse_nonnegative_number(value: str | None) -> float:
    if value is None or value == "":
        raise ValueError("empty value")
    number = float(value)
    if not math.isfinite(number) or number < 0:
        raise ValueError(f"invalid non-negative value {value!r}")
    return number


def read_usage(
    path: Path,
    value_column: str,
    bin_us: int,
    diagnostics: Diagnostics,
) -> dict[int, float]:
    """Stream an allocation event trace into ``bin_start -> bytes``."""

    result: dict[int, float] = {}
    handle, reader = _read_csv(path, diagnostics)
    if reader is None:
        return result
    required = {"time", value_column}
    missing = sorted(required - set(reader.fieldnames or []))
    if missing:
        diagnostics.warning(f"{path} missing required columns: {', '.join(missing)}")
        handle.close()
        return result
    valid = 0
    try:
        for line_number, row in enumerate(reader, start=2):
            try:
                timestamp = seconds_to_us(row.get("time", ""))
                value = _parse_nonnegative_number(row.get(value_column))
            except (TypeError, ValueError, csv.Error) as exc:
                diagnostics.warning(f"{path}:{line_number}: invalid usage row ({exc})")
                continue
            # Assignment intentionally keeps the last event in a bin.  This
            # also preserves the last event when timestamps are identical.
            result[bin_start(timestamp, bin_us)] = value
            valid += 1
    except csv.Error as exc:
        diagnostics.warning(f"{path}: malformed CSV row ({exc})")
    finally:
        handle.close()
    if not valid:
        diagnostics.warning(f"{path} contains no valid usage rows")
    return result


def _interval_contribution(
    result: dict[int, dict[str, float]],
    start_us: float,
    end_us: float,
    rates: dict[str, float],
    bin_us: int,
) -> tuple[int, int]:
    """Add one rate interval's covered, rate*time contribution to bins."""

    first = bin_start(start_us, bin_us)
    last = bin_start(max(start_us, end_us - 1e-12), bin_us)
    bucket = first
    while bucket <= last:
        overlap = max(0.0, min(end_us, bucket + bin_us) - max(start_us, bucket))
        if overlap:
            row = result.setdefault(bucket, {field: 0.0 for field in THROUGHPUT_FIELDS})
            for field, rate in rates.items():
                row[field] += rate * overlap / bin_us
        bucket += bin_us
    return first, last


def read_throughput(
    path: Path,
    bin_us: int,
    diagnostics: Diagnostics,
) -> dict[int, dict[str, float]]:
    """Stream start/end rate intervals into full-bin weighted Gbps values."""

    result: dict[int, dict[str, float]] = {}
    handle, reader = _read_csv(path, diagnostics)
    if reader is None:
        return result
    required = {"start", "end", "read_rate", "write_rate", "total_rate"}
    missing = sorted(required - set(reader.fieldnames or []))
    if missing:
        diagnostics.warning(f"{path} missing required columns: {', '.join(missing)}")
        handle.close()
        return result
    first_bin: int | None = None
    last_bin: int | None = None
    valid = 0
    try:
        for line_number, row in enumerate(reader, start=2):
            try:
                start_us = seconds_to_us(row.get("start", ""))
                end_us = seconds_to_us(row.get("end", ""))
                if end_us <= start_us:
                    raise ValueError("end must be greater than start")
                rates = {
                    f"{field.removesuffix('_rate')}_gbps": _parse_nonnegative_number(row.get(field)) / 1e9
                    for field in ("read_rate", "write_rate", "total_rate")
                }
            except (TypeError, ValueError, csv.Error) as exc:
                diagnostics.warning(f"{path}:{line_number}: invalid throughput row ({exc})")
                continue
            current_first, current_last = _interval_contribution(
                result, start_us, end_us, rates, bin_us
            )
            first_bin = current_first if first_bin is None else min(first_bin, current_first)
            last_bin = current_last if last_bin is None else max(last_bin, current_last)
            valid += 1
    except csv.Error as exc:
        diagnostics.warning(f"{path}: malformed CSV row ({exc})")
    finally:
        handle.close()
    if not valid:
        diagnostics.warning(f"{path} contains no valid throughput intervals")
        return result
    # Explicitly materialise uncovered bins between the first and last interval.
    # They are measured zero activity, unlike a missing source file (which is
    # represented by an absent series and blank CSV fields).
    assert first_bin is not None and last_bin is not None
    for timestamp in range(first_bin, last_bin + bin_us, bin_us):
        result.setdefault(timestamp, {field: 0.0 for field in THROUGHPUT_FIELDS})
    return result


def read_voq(
    path: Path,
    bin_us: int,
    diagnostics: Diagnostics,
) -> dict[tuple[int, int], dict[int, dict[str, float]]]:
    """Stream post-event VOQ state grouped by (port, traffic class)."""

    result: dict[tuple[int, int], dict[int, dict[str, float]]] = defaultdict(dict)
    handle, reader = _read_csv(path, diagnostics)
    if reader is None:
        return result
    required = {"time", "port", "priority", "total_buffered_bytes", "total_buffered_pkts"}
    missing = sorted(required - set(reader.fieldnames or []))
    if missing:
        diagnostics.warning(f"{path} missing required columns: {', '.join(missing)}")
        handle.close()
        return result
    valid = 0
    try:
        for line_number, row in enumerate(reader, start=2):
            try:
                timestamp = seconds_to_us(row.get("time", ""))
                port = int(float(row.get("port", "")))
                traffic_class = int(float(row.get("priority", "")))
                if port < 0 or traffic_class < 0:
                    raise ValueError("port and priority must be non-negative")
                total_bytes = _parse_nonnegative_number(row.get("total_buffered_bytes"))
                total_pkts = _parse_nonnegative_number(row.get("total_buffered_pkts"))
            except (TypeError, ValueError, csv.Error) as exc:
                diagnostics.warning(f"{path}:{line_number}: invalid VOQ row ({exc})")
                continue
            key = (port, traffic_class)
            # Same-bin assignment is a step sample; later rows win.  Simulator
            # traces are chronological, and this preserves equal-timestamp order.
            result[key][bin_start(timestamp, bin_us)] = {
                "bytes": total_bytes,
                "pkts": total_pkts,
            }
            valid += 1
    except csv.Error as exc:
        diagnostics.warning(f"{path}: malformed CSV row ({exc})")
    finally:
        handle.close()
    if not valid:
        diagnostics.warning(f"{path} contains no valid VOQ rows")
    return result


def _align_series(series_by_bm: dict[str, dict[int, float]]) -> list[tuple[int, dict[str, float | None]]]:
    times = sorted({timestamp for series in series_by_bm.values() for timestamp in series})
    last: dict[str, float | None] = {bm: None for bm in series_by_bm}
    rows: list[tuple[int, dict[str, float | None]]] = []
    for timestamp in times:
        values: dict[str, float | None] = {}
        for bm, series in series_by_bm.items():
            if timestamp in series:
                last[bm] = series[timestamp]
            values[bm] = last[bm]
        rows.append((timestamp, values))
    return rows


def _format(value: float | None) -> str:
    return "" if value is None else f"{value:.9g}"


def _write_csv(
    path: Path, fieldnames: list[str], rows: Iterable[dict[str, object]], *, paper_summary: bool = False,
) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    with path.open("w", newline="", encoding="utf-8") as handle:
        writer = csv.DictWriter(
            handle, fieldnames=fieldnames, extrasaction="ignore",
            lineterminator="\n" if paper_summary else "\r\n",
        )
        writer.writeheader()
        writer.writerows(rows)


def _device_usage_columns(device: str, bm: str) -> tuple[str, str, str]:
    return (
        f"{bm}_{device}_allocated_bytes",
        f"{bm}_{device}_allocated_kib",
        f"{bm}_{device}_allocated_mib",
    )


def write_buffer_csv(
    output_dir: Path,
    bms: list[str],
    usage: dict[str, dict[str, dict[int, float]]],
    *,
    paper_summary: bool = False,
) -> bool:
    by_device: dict[str, dict[str, dict[int, float]]] = {
        device: {bm: usage.get(bm, {}).get(device, {}) for bm in bms} for device in DEVICES
    }
    all_series = [series for device in DEVICES for series in by_device[device].values() if series]
    if not all_series:
        return False
    rows: list[dict[str, object]] = []
    times = sorted({timestamp for series in all_series for timestamp in series})
    last: dict[tuple[str, str], float | None] = {
        (device, bm): None for device in DEVICES for bm in bms
    }
    for timestamp in times:
        row: dict[str, object] = {"time_us": timestamp}
        for device in DEVICES:
            for bm in bms:
                series = by_device[device][bm]
                if timestamp in series:
                    last[(device, bm)] = series[timestamp]
                value = last[(device, bm)]
                columns = _device_usage_columns(device, bm)
                row[columns[0]] = _format(value)
                row[columns[1]] = _format(None if value is None else bytes_to_kib(value))
                row[columns[2]] = _format(None if value is None else bytes_to_mib(value))
        rows.append(row)
    fields = ["time_us"] + [
        column
        for device in DEVICES
        for bm in bms
        for column in _device_usage_columns(device, bm)
    ]
    _write_csv(output_dir / "buffer-occupancy.csv", fields, rows, paper_summary=paper_summary)
    if paper_summary:
        return True

    long_rows: list[dict[str, object]] = []
    for row in rows:
        for device in DEVICES:
            for bm in bms:
                value = row[f"{bm}_{device}_allocated_bytes"]
                if value == "":
                    continue
                long_rows.append(
                    {
                        "time_us": row["time_us"],
                        "bm": bm,
                        "device": device,
                        "allocated_bytes": value,
                        "allocated_kib": row[f"{bm}_{device}_allocated_kib"],
                        "allocated_mib": row[f"{bm}_{device}_allocated_mib"],
                    }
                )
    _write_csv(
        output_dir / "buffer-occupancy-long.csv",
        ["time_us", "bm", "device", "allocated_bytes", "allocated_kib", "allocated_mib"],
        long_rows,
    )
    return True


def write_throughput_csv(
    output_dir: Path,
    bms: list[str],
    throughput: dict[str, dict[str, dict[int, dict[str, float]]]],
    *,
    paper_summary: bool = False,
) -> bool:
    all_series = [
        series
        for bm in bms
        for device in DEVICES
        for series in [throughput.get(bm, {}).get(device, {})]
        if series
    ]
    if not all_series:
        return False
    times = sorted({timestamp for series in all_series for timestamp in series})
    last: dict[tuple[str, str], dict[str, float] | None] = {
        (device, bm): None for device in DEVICES for bm in bms
    }
    rows: list[dict[str, object]] = []
    for timestamp in times:
        row: dict[str, object] = {"time_us": timestamp}
        for device in DEVICES:
            for bm in bms:
                series = throughput.get(bm, {}).get(device, {})
                if timestamp in series:
                    last[(device, bm)] = series[timestamp]
                values = last[(device, bm)]
                for field in THROUGHPUT_FIELDS:
                    row[f"{bm}_{device}_{field}"] = _format(
                        None if values is None else values[field]
                    )
        rows.append(row)
    fields = ["time_us"] + [
        f"{bm}_{device}_{field}"
        for device in DEVICES
        for bm in bms
        for field in THROUGHPUT_FIELDS
    ]
    _write_csv(output_dir / "memory-throughput.csv", fields, rows, paper_summary=paper_summary)
    if paper_summary:
        return True

    long_rows: list[dict[str, object]] = []
    for row in rows:
        for device in DEVICES:
            for bm in bms:
                if row[f"{bm}_{device}_read_gbps"] == "":
                    continue
                long_rows.append(
                    {
                        "time_us": row["time_us"],
                        "bm": bm,
                        "device": device,
                        "read_gbps": row[f"{bm}_{device}_read_gbps"],
                        "write_gbps": row[f"{bm}_{device}_write_gbps"],
                        "total_gbps": row[f"{bm}_{device}_total_gbps"],
                    }
                )
    _write_csv(
        output_dir / "memory-throughput-long.csv",
        ["time_us", "bm", "device", *THROUGHPUT_FIELDS],
        long_rows,
    )
    return True


def write_voq_csv(
    output_dir: Path,
    bms: list[str],
    voq: dict[str, dict[tuple[int, int], dict[int, dict[str, float]]]],
) -> list[tuple[int, int]]:
    keys = sorted({key for bm in bms for key in voq.get(bm, {})})
    rows: list[dict[str, object]] = []
    fields = ["time_us", "port", "traffic_class"]
    for bm in bms:
        fields.extend(
            [
                f"{bm}_total_buffered_bytes",
                f"{bm}_total_buffered_kib",
                f"{bm}_total_buffered_mib",
                f"{bm}_total_buffered_pkts",
            ]
        )
    for key in keys:
        series_by_bm = {bm: voq.get(bm, {}).get(key, {}) for bm in bms}
        times = sorted({timestamp for series in series_by_bm.values() for timestamp in series})
        last: dict[str, dict[str, float] | None] = {bm: None for bm in bms}
        port, traffic_class = key
        for timestamp in times:
            row: dict[str, object] = {
                "time_us": timestamp,
                "port": port,
                "traffic_class": traffic_class,
            }
            for bm in bms:
                if timestamp in series_by_bm[bm]:
                    last[bm] = series_by_bm[bm][timestamp]
                value = last[bm]
                row[f"{bm}_total_buffered_bytes"] = _format(
                    None if value is None else value["bytes"]
                )
                row[f"{bm}_total_buffered_kib"] = _format(
                    None if value is None else bytes_to_kib(value["bytes"])
                )
                row[f"{bm}_total_buffered_mib"] = _format(
                    None if value is None else bytes_to_mib(value["bytes"])
                )
                row[f"{bm}_total_buffered_pkts"] = _format(
                    None if value is None else value["pkts"]
                )
            rows.append(row)
    if not rows:
        return []
    _write_csv(output_dir / "voq-comparison.csv", fields, rows)
    long_rows: list[dict[str, object]] = []
    for row in rows:
        for bm in bms:
            if row[f"{bm}_total_buffered_bytes"] == "":
                continue
            long_rows.append(
                {
                    "time_us": row["time_us"],
                    "port": row["port"],
                    "traffic_class": row["traffic_class"],
                    "bm": bm,
                    "total_buffered_bytes": row[f"{bm}_total_buffered_bytes"],
                    "total_buffered_kib": row[f"{bm}_total_buffered_kib"],
                    "total_buffered_mib": row[f"{bm}_total_buffered_mib"],
                    "total_buffered_pkts": row[f"{bm}_total_buffered_pkts"],
                }
            )
    _write_csv(
        output_dir / "voq-comparison-long.csv",
        [
            "time_us",
            "port",
            "traffic_class",
            "bm",
            "total_buffered_bytes",
            "total_buffered_kib",
            "total_buffered_mib",
            "total_buffered_pkts",
        ],
        long_rows,
    )
    return keys


def _plot_buffer_occupancy(
    output_dir: Path,
    bms: list[str],
    usage: dict[str, dict[str, dict[int, float]]],
) -> None:
    fig, axes = plt.subplots(len(DEVICES), 1, figsize=(11, 8.5), sharex=True)
    axes = list(axes)
    colors = {bm: plt.get_cmap("tab20")(index % 20) for index, bm in enumerate(bms)}
    for axis, device in zip(axes, DEVICES):
        plotted = False
        device_series = {
            bm: usage.get(bm, {}).get(device, {})
            for bm in bms
            if usage.get(bm, {}).get(device, {})
        }
        maximum = max(
            (max(series.values()) for series in device_series.values()),
            default=0.0,
        )
        unit_transform = bytes_to_mib if maximum >= BYTES_PER_MIB else bytes_to_kib
        for bm in bms:
            series = device_series.get(bm, {})
            if not series:
                continue
            plotted = True
            axis.plot(
                sorted(series),
                [unit_transform(series[t]) for t in sorted(series)],
                label=bm,
                color=colors[bm],
                drawstyle="steps-post",
            )
        unit = "MiB" if maximum >= BYTES_PER_MIB else "KiB"
        axis.set_ylabel(f"allocated ({unit})")
        axis.set_title(device.upper())
        axis.grid(True, alpha=0.25)
        if plotted:
            axis.legend(loc="best", frameon=False)
    axes[-1].set_xlabel("time (us)")
    fig.suptitle("Motivation scenario: allocated buffer occupancy")
    save_figure(fig, output_dir / "buffer-occupancy.png")


def _plot_throughput(
    output_dir: Path,
    bms: list[str],
    throughput: dict[str, dict[str, dict[int, dict[str, float]]]],
) -> None:
    fig, axes = plt.subplots(3, 3, figsize=(14, 9), sharex=True, squeeze=False)
    colors = {bm: plt.get_cmap("tab20")(index % 20) for index, bm in enumerate(bms)}
    for device_index, device in enumerate(DEVICES):
        for field_index, field in enumerate(THROUGHPUT_FIELDS):
            axis = axes[device_index][field_index]
            plotted = False
            for bm in bms:
                series = throughput.get(bm, {}).get(device, {})
                if not series:
                    continue
                plotted = True
                # Missing bins are appended during parsing, so insertion order
                # is not chronological. Sort before drawing the step function.
                times = sorted(series)
                axis.plot(
                    times,
                    [series[t][field] for t in times],
                    label=bm,
                    color=colors[bm],
                    drawstyle="steps-post",
                )
            axis.set_ylabel("Gbps")
            axis.set_title(f"{device.upper()} {field.removesuffix('_gbps')}")
            axis.grid(True, alpha=0.25)
            if device_index == 2:
                axis.set_xlabel("time (us)")
            if plotted:
                axis.legend(loc="best", frameon=False, ncol=2 if len(bms) > 5 else 1)
    fig.suptitle("Motivation scenario: memory read/write throughput")
    save_figure(fig, output_dir / "memory-throughput.png")


def _plot_voq(
    output_dir: Path,
    bms: list[str],
    voq: dict[str, dict[tuple[int, int], dict[int, dict[str, float]]]],
    keys: list[tuple[int, int]],
    field: str,
    title: str,
    ylabel: str,
    value_transform,
    filename: str,
) -> None:
    if not keys:
        return
    ncols = 2 if len(keys) > 1 else 1
    nrows = math.ceil(len(keys) / ncols)
    fig, axes = plt.subplots(nrows, ncols, figsize=(12, max(3.4, nrows * 3.1)), squeeze=False)
    axes_flat = list(axes.flat)
    colors = {bm: plt.get_cmap("tab20")(index % 20) for index, bm in enumerate(bms)}
    for axis, key in zip(axes_flat, keys):
        plotted = False
        for bm in bms:
            series = voq.get(bm, {}).get(key, {})
            if not series:
                continue
            plotted = True
            axis.plot(
                sorted(series),
                [value_transform(series[t][field]) for t in sorted(series)],
                label=bm,
                color=colors[bm],
                drawstyle="steps-post",
            )
        axis.set_title(f"port {key[0]}, tc {key[1]}")
        axis.set_ylabel(ylabel)
        axis.set_xlabel("time (us)")
        axis.grid(True, alpha=0.25)
        if plotted:
            axis.legend(loc="best", frameon=False)
    for axis in axes_flat[len(keys) :]:
        axis.set_visible(False)
    fig.suptitle(title)
    save_figure(fig, output_dir / filename)


def write_readme(output_dir: Path, bin_us: int) -> None:
    (output_dir / "README.txt").write_text(
        "Aggregation notes\n"
        f"- time_us is the start of a {bin_us} us bin.\n"
        "- Allocation traces are step sampled; the last event in each bin wins, including equal timestamps.\n"
        "- Throughput start/end intervals are weighted by covered duration over the full bin; uncovered gaps are zero.\n"
        "- allocated_* columns are device allocation occupancy. total_buffered_* columns are VOQ buffered bytes/packets.\n"
        "- Blank CSV fields mean the source was missing or had no sample; they are not measured zero.\n",
        encoding="utf-8",
    )


def clean_outputs(output_dir: Path) -> None:
    """Remove files owned by this renderer before writing a fresh comparison."""

    names = {
        "buffer-occupancy.csv",
        "buffer-occupancy-long.csv",
        "buffer-occupancy.png",
        "buffer-occupancy.pdf",
        "memory-throughput.csv",
        "memory-throughput-long.csv",
        "memory-throughput.png",
        "memory-throughput.pdf",
        "voq-comparison.csv",
        "voq-comparison-long.csv",
        "voq-bytes.png",
        "voq-bytes.pdf",
        "voq-pkts.png",
        "voq-pkts.pdf",
        "warnings.log",
    }
    for name in names:
        path = output_dir / name
        if path.exists():
            path.unlink()


def analyze(args: argparse.Namespace) -> int:
    scenario_dir = args.scenario_dir
    output_dir = args.output_dir or scenario_dir / "plots" / "summary"
    diagnostics = Diagnostics(output_dir, [])
    try:
        bms = parse_bms(args.bms)
    except ValueError as exc:
        diagnostics.warning(str(exc))
        diagnostics.flush()
        return 2
    if not scenario_dir.is_dir():
        diagnostics.warning(f"scenario directory does not exist: {scenario_dir}")
        diagnostics.flush()
        return 1

    usage: dict[str, dict[str, dict[int, float]]] = {}
    throughput: dict[str, dict[str, dict[int, dict[str, float]]]] = {}
    voq: dict[str, dict[tuple[int, int], dict[int, dict[str, float]]]] = {}
    valid_bms = 0
    for bm in bms:
        run_dir = scenario_dir / bm
        test_name = f"{args.test_prefix}-{bm}"
        if not run_dir.is_dir():
            diagnostics.warning(f"selected BM directory missing; skipping {bm}: {run_dir}")
            continue
        bm_usage: dict[str, dict[int, float]] = {}
        bm_throughput: dict[str, dict[int, dict[str, float]]] = {}
        bm_voq: dict[tuple[int, int], dict[int, dict[str, float]]] = {}
        usage_specs = (
            ("sram", "sram", "sram-buffer-usage", "allocated_sram_bytes"),
            ("dram", "dram", "dram-buffer-usage", "allocated_dram_bytes"),
            ("wcache", "wbuffer", "wcache-usage", "allocated_wbuffer_bytes"),
        )
        throughput_specs = (
            ("sram", "sram", "sram-throughput"),
            ("dram", "dram", "dram-throughput"),
            ("wcache", "wbuffer", "wcache-throughput"),
        )
        for device, subdir, prefix, column in usage_specs:
            path = _resolve_file(run_dir, subdir, prefix, test_name)
            if path is None:
                diagnostics.warning(f"{bm}: {prefix} CSV missing under {run_dir / subdir}")
                continue
            values = read_usage(path, column, args.bin_us, diagnostics)
            if values:
                bm_usage[device] = values
        for device, subdir, prefix in throughput_specs:
            path = _resolve_file(run_dir, subdir, prefix, test_name)
            if path is None:
                diagnostics.warning(f"{bm}: {prefix} CSV missing under {run_dir / subdir}")
                continue
            values = read_throughput(path, args.bin_us, diagnostics)
            if values:
                bm_throughput[device] = values
        if not args.paper_summary:
            voq_path = _resolve_file(run_dir, "stats", "voq-stats", test_name)
            if voq_path is None:
                diagnostics.warning(f"{bm}: voq-stats CSV missing under {run_dir / 'stats'}")
            else:
                bm_voq = dict(read_voq(voq_path, args.bin_us, diagnostics))
        if bm_usage or bm_throughput or bm_voq:
            valid_bms += 1
            usage[bm] = bm_usage
            throughput[bm] = bm_throughput
            voq[bm] = bm_voq
        else:
            diagnostics.warning(f"{bm}: no valid motivation trace data; skipping")

    output_dir.mkdir(parents=True, exist_ok=True)
    # The CSVs and figures are overwritten only after at least one selected BM
    # has valid data.  This avoids destroying a previous successful result when
    # a later invocation points at an empty or still-running scenario.
    if not valid_bms:
        diagnostics.flush()
        print("No valid data found for the selected motivation BMs", file=sys.stderr)
        return 1
    if not args.paper_summary:
        clean_outputs(output_dir)
        write_readme(output_dir, args.bin_us)
    wrote_buffer = write_buffer_csv(output_dir, bms, usage, paper_summary=args.paper_summary)
    wrote_throughput = write_throughput_csv(output_dir, bms, throughput, paper_summary=args.paper_summary)
    if args.paper_summary:
        if not (wrote_buffer and wrote_throughput):
            print("Missing occupancy or throughput data for the paper summary", file=sys.stderr)
            return 1
        print(f"Wrote paper summary CSVs to {output_dir}")
        return 0
    keys = write_voq_csv(output_dir, bms, voq)
    apply_plot_style()
    if wrote_buffer:
        _plot_buffer_occupancy(output_dir, bms, usage)
    if wrote_throughput:
        _plot_throughput(output_dir, bms, throughput)
    _plot_voq(
        output_dir,
        bms,
        voq,
        keys,
        "bytes",
        "Motivation scenario: VOQ buffered bytes",
        "buffered (MiB)" if any(
            row.get("bytes", 0) >= BYTES_PER_MIB
            for bm in voq.values()
            for series in bm.values()
            for row in series.values()
        ) else "buffered (KiB)",
        bytes_to_mib
        if any(
            row.get("bytes", 0) >= BYTES_PER_MIB
            for bm in voq.values()
            for series in bm.values()
            for row in series.values()
        )
        else bytes_to_kib,
        "voq-bytes.png",
    )
    _plot_voq(
        output_dir,
        bms,
        voq,
        keys,
        "pkts",
        "Motivation scenario: VOQ buffered packets",
        "buffered packets",
        float,
        "voq-pkts.png",
    )
    diagnostics.flush()
    if valid_bms == 0 or not (wrote_buffer or wrote_throughput or keys):
        print("No valid data found for the selected motivation BMs", file=sys.stderr)
        return 1
    print(f"Wrote motivation summary plots and CSVs to {output_dir}")
    return 0


def main(argv: list[str] | None = None) -> int:
    try:
        args = parse_args(argv)
        return analyze(args)
    except (OSError, ValueError, csv.Error) as exc:
        print(f"ERROR: {exc}", file=sys.stderr)
        return 2


if __name__ == "__main__":
    raise SystemExit(main())
