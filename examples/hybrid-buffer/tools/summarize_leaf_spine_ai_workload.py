#!/usr/bin/env python3
"""Summarize AllToAllV completion times and switch losses in one CSV per topology."""

from __future__ import annotations

import argparse
import csv
import math
import os
import re
import sys
from collections.abc import Iterable, Iterator
from concurrent.futures import ProcessPoolExecutor
from pathlib import Path
from statistics import mean
from typing import Any


SCENARIO_PATTERN = re.compile(
    r"alltoallv-(?:(?:leaf-balanced|contiguous)(?P<size>[1-9]\d*)|stride(?:16)?)"
    r"(?:-skew[0-9A-Za-z.]+)?-(?:msg|rx)(?P<mb>[1-9]\d*)mb"
)
TOPOLOGY_PATTERN = re.compile(r"([1-9]\d*)x([1-9]\d*)x[1-9]\d*-[1-9]\d*g")
WORKLOAD_SUMMARY = "ai-workload-summary.csv"
WORKLOAD_FIELDS = (
    "topology", "scenario", "bm", "group_size", "message_size_mb", "job_count",
    "avg_jct_ns", "max_jct_ns", "avg_switch_loss_rate", "worst_switch_loss_rate", "status",
)
PAPER_FIELDS = WORKLOAD_FIELDS + (
    "avg_jct_over_bbm", "max_jct_over_bbm", "max_jct_over_themis",
)


def normalize_cct(
    measurements: Iterable[tuple[int, int, str, float]], baseline: str,
) -> dict[tuple[int, int, str], float]:
    """Compare one CCT statistic with a reference BM at each group and message size.

    The baseline is chosen by the caller, so a single summary can support both
    the BBM comparison and the original-Themis parameter sweep.
    """
    values = {}
    for group, size, method, duration in measurements:
        key = group, size, method
        if key in values or not math.isfinite(duration) or duration <= 0:
            raise ValueError(f"duplicate or invalid CCT for {key}")
        values[key] = duration

    ratios = {}
    for (group, size, method), duration in values.items():
        reference = values.get((group, size, baseline))
        if reference is None:
            raise ValueError(f"missing {baseline} CCT for group {group}, message size {size}")
        ratios[group, size, method] = duration / reference
    return ratios


def parse_args(argv: list[str] | None = None) -> argparse.Namespace:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument(
        "results_dir", nargs="?", type=Path, default=Path("results/leaf-spine-ai-workload"),
        help="AI workload directory or its parent (default: %(default)s).",
    )
    parser.add_argument(
        "--output-dir", type=Path,
        help="Combine selected runs in this directory. By default each topology writes "
             "its own CSV under <AI workload root>/<topology>/summary/.",
    )
    parser.add_argument("--summary-csv", default=WORKLOAD_SUMMARY, help="Output CSV filename.")
    parser.add_argument(
        "--paper-summary", action="store_true",
        help="Add CCT ratios used by the paper to the output CSV.",
    )
    parser.add_argument("--name-filter", default="", help="Only include run paths containing TEXT.")
    parser.add_argument("--topology-regex", type=re.compile, help="Filter topology names.")
    parser.add_argument("--scenario-regex", type=re.compile, help="Filter scenario names.")
    parser.add_argument(
        "--workers", type=int, default=min(os.cpu_count() or 1, 8),
        help="Number of parallel run readers (default: %(default)s).",
    )
    args = parser.parse_args(argv)
    if args.workers < 1:
        parser.error("--workers must be positive")
    return args


def _run_rows(
    run_dir: Path, pattern: str, counters: tuple[str, ...], label: str | None = None,
) -> Iterator[dict[str, Any]]:
    """Stream a single nonempty native CSV and check its integer counters."""
    files = list(run_dir.glob(pattern))
    if len(files) != 1:
        raise ValueError(f"expected one {pattern}, found {len(files)}")
    path = files[0]
    with path.open(newline="", encoding="ascii") as stream:
        reader = csv.DictReader(stream)
        fields = reader.fieldnames or []
        required = (*counters, label) if label else counters
        if len(fields) != len(set(fields)) or not set(required).issubset(fields):
            raise ValueError(f"{path.name}: missing or duplicate columns")
        count = 0
        for count, row in enumerate(reader, 1):
            if None in row or None in row.values():
                raise ValueError(f"{path.name}:{reader.line_num}: wrong number of columns")
            for field in counters:
                if not row[field].isdecimal():
                    raise ValueError(f"{path.name}:{reader.line_num}: invalid {field}")
                row[field] = int(row[field])
            yield row
        if not count:
            raise ValueError(f"{path.name}: no data rows")


def _collective_durations(run_dir: Path, group_size: int) -> list[int]:
    """Require one complete directed AllToAllV graph and one JCT per collective."""
    expected: dict[tuple[int, int], set[tuple[int, int]]] = {}
    fields = ("round", "group_id", "src_server_id", "dst_server_id", "size_bytes")
    for row in _run_rows(run_dir, "ai-flows-*.csv", fields):
        key = row["round"], row["group_id"]
        pair = row["src_server_id"], row["dst_server_id"]
        pairs = expected.setdefault(key, set())
        if pair in pairs or pair[0] == pair[1] or not row["size_bytes"]:
            raise ValueError(f"duplicate, self, or zero-size AllToAllV flow in {key}")
        pairs.add(pair)
    for key, pairs in expected.items():
        members = {node for pair in pairs for node in pair}
        if len(members) != group_size or len(pairs) != group_size * (group_size - 1):
            raise ValueError(f"incomplete AllToAllV flow manifest for {key}")

    durations = {}
    fields = ("round", "group_id", "start_time_ns", "completion_time_ns", "jct_ns")
    for row in _run_rows(run_dir, "ai-jct-*.csv", fields, "workload_type"):
        key = row["round"], row["group_id"]
        if key in durations or row["workload_type"] != "AllToAllV":
            raise ValueError(f"duplicate or non-AllToAllV completion for {key}")
        duration = row["jct_ns"]
        if not duration or row["completion_time_ns"] - row["start_time_ns"] != duration:
            raise ValueError(f"invalid JCT for {key}")
        durations[key] = duration
    if durations.keys() != expected.keys():
        raise ValueError("JCT and flow manifest cover different collectives")
    return list(durations.values())


def _switch_loss_rates(run_dir: Path, spines: int, leaves: int) -> list[float]:
    """Give each leaf and spine equal weight, irrespective of packet volume."""
    missing = {
        (role, index)
        for role, count in (("leaf", leaves), ("spine", spines))
        for index in range(count)
    }
    rates = []
    fields = ("index", "arrived_pkts", "dropped_pkts")
    for row in _run_rows(run_dir, "switch-summary-*.csv", fields, "role"):
        switch = row["role"], row["index"]
        if switch not in missing:
            raise ValueError(f"duplicate or unexpected switch {switch}")
        missing.remove(switch)
        arrived, dropped = row["arrived_pkts"], row["dropped_pkts"]
        if not arrived or dropped > arrived:
            raise ValueError(f"invalid counters for switch {switch}")
        rates.append(dropped / arrived)
    if missing:
        raise ValueError(f"missing switches: {sorted(missing)}")
    return rates


def summarize_workload_run(run_dir: Path) -> dict[str, Any]:
    topology, scenario = run_dir.parent.parent.name, run_dir.parent.name
    row = {"topology": topology, "scenario": scenario, "bm": run_dir.name}
    try:
        switches = TOPOLOGY_PATTERN.fullmatch(topology)
        workload = SCENARIO_PATTERN.fullmatch(scenario)
        if not switches or not workload:
            raise ValueError("unrecognized topology, group mode or message size")
        spines, leaves = map(int, switches.groups())
        # Stride groups contain one server from each leaf.
        group_size = int(workload["size"]) if workload["size"] else leaves
        row.update(group_size=group_size, message_size_mb=int(workload["mb"]))
        rates = _switch_loss_rates(run_dir, spines, leaves)
        durations = _collective_durations(run_dir, group_size)
        row.update(
            job_count=len(durations),
            avg_jct_ns=sum(durations) / len(durations),
            max_jct_ns=max(durations),
            avg_switch_loss_rate=mean(rates),
            worst_switch_loss_rate=max(rates),
            status="OK",
        )
    except (ValueError, OSError, csv.Error) as error:
        # DictWriter leaves missing metrics blank so a partial run cannot look lossless.
        row["status"] = "INVALID"
        print(f"{run_dir}: {error}", file=sys.stderr)
    return row


def _run_sort_key(run: Path) -> list[int | str]:
    return [int(s) if s.isdigit() else s.lower() for s in re.split(r"(\d+)", str(run))]


def _add_paper_metrics(records: list[dict[str, Any]]) -> None:
    """Add the paper's CCT ratios to each valid workload record."""
    by_topology: dict[str, list[dict[str, Any]]] = {}
    for row in records:
        if row["status"] == "OK":
            by_topology.setdefault(row["topology"], []).append(row)

    for runs in by_topology.values():
        cases = [(r["group_size"], r["message_size_mb"], r["bm"]) for r in runs]
        for field, baseline, output in (
            ("avg_jct_ns", "bbm", "avg_jct_over_bbm"),
            ("max_jct_ns", "bbm", "max_jct_over_bbm"),
            ("max_jct_ns", "themis", "max_jct_over_themis"),
        ):
            ratios = normalize_cct(
                ((*case, row[field]) for case, row in zip(cases, runs)),
                baseline,
            )
            for case, row in zip(cases, runs):
                row[output] = ratios[case]


def main(argv: list[str] | None = None) -> int:
    args = parse_args(argv)
    root = args.results_dir
    if (root / "leaf-spine-ai-workload").is_dir():
        root = root / "leaf-spine-ai-workload"

    runs = []
    for run in root.glob("*/alltoallv-*/*"):
        if not run.is_dir() or args.name_filter not in str(run):
            continue
        if args.topology_regex and not args.topology_regex.search(run.parent.parent.name):
            continue
        if args.scenario_regex and not args.scenario_regex.search(run.parent.name):
            continue
        runs.append(run)
    if not runs:
        raise SystemExit(f"No AllToAllV run directories found under {root}")

    runs.sort(key=_run_sort_key)
    if args.workers == 1 or len(runs) == 1:
        rows = [summarize_workload_run(run) for run in runs]
    else:
        with ProcessPoolExecutor(max_workers=args.workers) as executor:
            rows = list(executor.map(summarize_workload_run, runs))

    by_output: dict[Path, list[dict[str, Any]]] = {}
    for row in rows:
        directory = args.output_dir or root / row["topology"] / "summary"
        by_output.setdefault(directory / args.summary_csv, []).append(row)

    failed = False
    for output, records in by_output.items():
        if args.paper_summary:
            _add_paper_metrics(records)
        fields = PAPER_FIELDS if args.paper_summary else WORKLOAD_FIELDS
        output.parent.mkdir(parents=True, exist_ok=True)
        with output.open("w", newline="", encoding="utf-8") as stream:
            writer = csv.DictWriter(
                stream, fieldnames=fields,
                lineterminator="\n" if args.paper_summary else "\r\n",
            )
            writer.writeheader()
            writer.writerows(records)
        invalid = sum(row["status"] != "OK" for row in records)
        print(f"Wrote {len(records)} AllToAllV runs ({invalid} invalid): {output}")
        failed |= invalid > 0
    return int(failed)


if __name__ == "__main__":
    raise SystemExit(main())
