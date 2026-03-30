#!/usr/bin/env python3

import re
from typing import Any

PREFERRED_X_AXES = ["time", "end", "start"]


def guess_x_axis(columns: list[str]) -> str:
    for column in PREFERRED_X_AXES:
        if column in columns:
            return column
    return columns[0]


def build_plot_jobs(csv_name: str) -> list[dict[str, Any]]:
    jobs: list[dict[str, Any]] = []

    match = re.fullmatch(r"voq-stats-(.+)-port-(\d+)-priority-(\d+)\.csv", csv_name)
    if match:
        port, priority = match.group(2), match.group(3)
        base_out = f"port-{port}-priority-{priority}"
        jobs.extend(
            [
                {
                    "x_axis": "time",
                    "y_axes": [
                        "sram_buffered_pkts",
                        "dram_buffered_pkts",
                        "total_buffered_pkts",
                    ],
                    "output": f"voq-buffered-pkts-{base_out}.png",
                    "title": f"voq-buffered-pkts-{base_out}",
                },
                {
                    "x_axis": "time",
                    "y_axes": [
                        "sram_buffered_bytes",
                        "dram_buffered_bytes",
                        "total_buffered_bytes",
                    ],
                    "output": f"voq-buffered-bytes-{base_out}.png",
                    "title": f"voq-buffered-bytes-{base_out}",
                },
                {
                    "x_axis": "time",
                    "y_axes": ["total_dropped_bytes"],
                    "output": f"voq-drop-bytes-{base_out}.png",
                    "title": f"voq-drop-bytes-{base_out}",
                },
                {
                    "x_axis": "time",
                    "y_axes": ["total_dropped_pkts"],
                    "output": f"voq-drop-pkts-{base_out}.png",
                    "title": f"voq-drop-pkts-{base_out}",
                },
            ]
        )
        return jobs

    match = re.fullmatch(r"tm-stats-(.+)\.csv", csv_name)
    if match:
        jobs.extend(
            [
                {
                    "x_axis": "time",
                    "y_axes": [
                        "sram_buffered_bytes",
                        "dram_buffered_bytes",
                        "total_buffered_bytes",
                    ],
                    "output": "tm-buffer-bytes.png",
                    "title": "tm-buffer-bytes",
                },
                {
                    "x_axis": "time",
                    "y_axes": [
                        "sram_buffered_pkts",
                        "dram_buffered_pkts",
                        "total_buffered_pkts",
                    ],
                    "output": "tm-buffer-pkts.png",
                    "title": "tm-buffer-pkts",
                },
                {
                    "x_axis": "time",
                    "y_axes": ["total_dropped_bytes"],
                    "output": "tm-drop-bytes.png",
                    "title": "tm-drop-bytes",
                },
                {
                    "x_axis": "time",
                    "y_axes": ["total_dropped_pkts"],
                    "output": "tm-drop-pkts.png",
                    "title": "tm-drop-pkts",
                },
            ]
        )
        return jobs

    single_file_jobs = {
        r"sram-buffer-usage-(.+)\.csv": (
            "time",
            ["allocated_sram_bytes"],
            "sram-usage.png",
            "sram-usage",
        ),
        r"sram-throughput-(.+)\.csv": (
            "end",
            ["read_rate", "write_rate", "total_rate"],
            "sram-throughput.png",
            "sram-throughput",
        ),
        r"dram-buffer-usage-(.+)\.csv": (
            "time",
            ["allocated_dram_bytes"],
            "dram-usage.png",
            "dram-usage",
        ),
        r"dram-throughput-(.+)\.csv": (
            "end",
            ["read_rate", "write_rate", "total_rate"],
            "dram-throughput.png",
            "dram-throughput",
        ),
        r"wcache-usage-(.+)\.csv": (
            "time",
            ["allocated_wbuffer_bytes"],
            "wcache-usage.png",
            "wcache-usage",
        ),
        r"wcache-throughput-(.+)\.csv": (
            "end",
            ["read_rate", "write_rate", "total_rate"],
            "wcache-throughput.png",
            "wcache-throughput",
        ),
        r"dram-scheduler-stats-(.+)\.csv": (
            "time",
            [
                "recv_write_bytes",
                "recv_write_pkts",
                "issue_write_bytes",
                "issue_write_pkts",
                "cancel_write_bytes",
                "cancel_write_pkts",
                "recv_read_bytes",
                "recv_read_pkts",
                "issue_read_bytes",
                "issue_read_pkts",
                "forward_read_bytes",
                "forward_read_pkts",
            ],
            "dram_scheduler-stats.png",
            "dram_scheduler-stats",
        ),
    }
    for pattern, (x_axis, y_axes, output, title) in single_file_jobs.items():
        if re.fullmatch(pattern, csv_name):
            return [{"x_axis": x_axis, "y_axes": y_axes, "output": output, "title": title}]

    match = re.fullmatch(r"port-throughput-(.+)-port-(\d+)\.csv", csv_name)
    if match:
        port = match.group(2)
        return [
            {
                "x_axis": "end",
                "y_axes": ["send_rate"],
                "output": f"port-{port}-throughput.png",
                "title": f"port-{port}-throughput",
            }
        ]

    match = re.fullmatch(r"packet-read-latency-(.+)-port-(\d+)\.csv", csv_name)
    if match:
        port = match.group(2)
        return [
            {
                "x_axis": "time",
                "y_axes": ["delay", "queuing_delay", "memory_delay", "actual_delay"],
                "output": f"packet-read-latency-port-{port}.png",
                "title": f"packet-read-latency-port-{port}",
            }
        ]

    match = re.fullmatch(r"egress-buffer-usage-(.+)-port-(\d+)\.csv", csv_name)
    if match:
        port = match.group(2)
        return [
            {
                "x_axis": "time",
                "y_axes": ["egress_buffer_usage"],
                "output": f"egress-buffer-usage-port-{port}.png",
                "title": f"egress-buffer-usage-port-{port}",
            }
        ]

    return jobs
