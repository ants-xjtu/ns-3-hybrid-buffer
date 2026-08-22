#!/usr/bin/env python3

import contextlib
import csv
import importlib.util
import io
import tempfile
import sys
import unittest
import xml.etree.ElementTree as ET
from pathlib import Path


REPO_ROOT = Path(__file__).resolve().parents[3]
SCRIPT = REPO_ROOT / "examples/hybrid-buffer/tools/process_pcap_trace_summary_data.py"


def load_module():
    spec = importlib.util.spec_from_file_location("process_pcap_trace_summary_data", SCRIPT)
    module = importlib.util.module_from_spec(spec)
    sys.modules[spec.name] = module
    assert spec.loader is not None
    spec.loader.exec_module(module)
    return module


def write_flow_csv(path: Path, rows: list[tuple[int, int, int]]) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    with path.open("w", newline="", encoding="ascii") as handle:
        writer = csv.DictWriter(handle, fieldnames=("src_port", "dst_port", "flow_size_bytes"))
        writer.writeheader()
        for src, dst, size in rows:
            writer.writerow({"src_port": src, "dst_port": dst, "flow_size_bytes": size})


def write_flow_monitor(path: Path, tx_packets: int, rx_packets: int) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    root = ET.Element("FlowMonitor")
    stats = ET.SubElement(root, "FlowStats")
    ET.SubElement(
        stats,
        "Flow",
        flowId="1",
        txBytes=str(tx_packets * 100),
        rxBytes=str(rx_packets * 100),
        txPackets=str(tx_packets),
        rxPackets=str(rx_packets),
        lostPackets="0",
    )
    ET.ElementTree(root).write(path, encoding="ascii")


def write_tm_stats(path: Path, sram: list[int], dram: list[int], drop: int) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    fields = (
        "time",
        "sram_buffered_bytes",
        "sram_buffered_pkts",
        "dram_buffered_bytes",
        "dram_buffered_pkts",
        "total_buffered_bytes",
        "total_buffered_pkts",
        "total_dropped_bytes",
        "total_dropped_pkts",
        "sram_dropped_pkts",
        "sram_dropped_bytes",
        "dram_dropped_pkts",
        "dram_dropped_bytes",
        "aqm_dropped_pkts",
        "aqm_dropped_bytes",
    )
    with path.open("w", newline="", encoding="ascii") as handle:
        writer = csv.DictWriter(handle, fieldnames=fields)
        writer.writeheader()
        for index, (sram_value, dram_value) in enumerate(zip(sram, dram, strict=True)):
            writer.writerow(
                {
                    "time": f"0.{index + 1}",
                    "sram_buffered_bytes": sram_value,
                    "sram_buffered_pkts": 0,
                    "dram_buffered_bytes": dram_value,
                    "dram_buffered_pkts": 0,
                    "total_buffered_bytes": sram_value + dram_value,
                    "total_buffered_pkts": 0,
                    "total_dropped_bytes": drop,
                    "total_dropped_pkts": drop,
                    "sram_dropped_pkts": drop,
                    "sram_dropped_bytes": drop,
                    "dram_dropped_pkts": drop + 1,
                    "dram_dropped_bytes": drop + 1,
                    "aqm_dropped_pkts": 0,
                    "aqm_dropped_bytes": 0,
                }
            )


def write_wcache(path: Path, values: list[int]) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    fields = (
        "time",
        "free_wbuffer_buffers",
        "free_wbuffer_bytes",
        "allocated_wbuffer_buffers",
        "allocated_wbuffer_bytes",
    )
    with path.open("w", newline="", encoding="ascii") as handle:
        writer = csv.DictWriter(handle, fieldnames=fields)
        writer.writeheader()
        for index, value in enumerate(values):
            writer.writerow(
                {
                    "time": f"0.{index + 1}",
                    "free_wbuffer_buffers": 0,
                    "free_wbuffer_bytes": 0,
                    "allocated_wbuffer_buffers": 0,
                    "allocated_wbuffer_bytes": value,
                }
            )


def write_run(root: Path, bm: str, load: int, flow_sizes: list[int], offset: int) -> None:
    run = root / bm / f"{load}%"
    test_name = "star-sim-backbone-trace"
    write_flow_monitor(run / "flow-monitor" /
                       f"flow-monitor-{test_name}.xml", 10 + offset, 9 + offset)
    write_tm_stats(run / f"tm-stats-{test_name}.csv",
                   [100 + offset, 200 + offset], [1000, 1200], offset)
    write_wcache(run / "wbuffer" / f"wcache-usage-{test_name}.csv", [50 + offset, 60 + offset])
    (run / f"tm-congested-voq-{test_name}.csv").write_text(
        "time,congested_voq_count\n0.1,1\n0.1,3\n0.2,2\n",
        encoding="ascii",
    )
    write_flow_csv(
        run / "generated" / "generated-traffic-flows.csv",
        [(0, 1, flow_sizes[0]), (1, 2, flow_sizes[1])],
    )


class PcapTraceSummaryDataTest(unittest.TestCase):
    def test_processes_each_load_and_bm_and_writes_only_sorted_csv_data(self):
        module = load_module()
        with tempfile.TemporaryDirectory() as tmpdir:
            root = Path(tmpdir) / "results"
            output = Path(tmpdir) / "summary-data"
            for load in (20, 40):
                # bbm sorts before dt, so its flow CSV is the deterministic
                # representative even when its values differ from dt.
                write_run(root, "dt", load, [900 + load, 1000 + load], 2 + load)
                write_run(root, "bbm", load, [100 + load, 300 + load], load)

            stdout = io.StringIO()
            with contextlib.redirect_stdout(stdout):
                status = module.run_data_stage(
                    root,
                    output,
                    total_us=1000,
                    input_bin_us=10,
                    link_gbps=100.0,
                    bms=["dt", "bbm"],
                    test_name="star-sim-backbone-trace",
                    port_count=4,
                    parallel=2,
                )
            self.assertEqual(status, 0)
            self.assertIn("[data-task]", stdout.getvalue())
            self.assertIn("[data-summary] status=done", stdout.getvalue())

            for load in (20, 40):
                load_dir = output / f"{load}%"
                self.assertEqual(
                    {
                        path.name
                        for path in load_dir.iterdir()
                    },
                    {
                        "bm-summary.csv",
                        "buffer-usage-timeseries.csv",
                        "congested-voq-timeseries.csv",
                        "flow-size-cdf.csv",
                        "flow-size-summary.csv",
                        "traffic-demand-matrix.csv",
                        "hotspot-share-distribution.csv",
                    },
                )
                self.assertFalse(list(load_dir.rglob("*.png")))
                self.assertFalse(list(load_dir.rglob("*.pdf")))

                with (load_dir / "bm-summary.csv").open(newline="", encoding="ascii") as handle:
                    summary = list(csv.DictReader(handle))
                self.assertEqual([row["bm"] for row in summary], ["bbm", "dt"])
                self.assertEqual(summary[0]["total_dropped_pkts"], "1")
                self.assertEqual(summary[0]["peak_sram_buffered_bytes"], str(200 + load))

                with (load_dir / "buffer-usage-timeseries.csv").open(
                    newline="", encoding="ascii"
                ) as handle:
                    usage = list(csv.DictReader(handle))
                self.assertEqual(
                    [(row["bm"], row["usage_key"], row["time"], row["value"]) for row in usage[:3]],
                    [
                        ("bbm", "dram", "0.1", "1000"),
                        ("bbm", "dram", "0.2", "1200"),
                        ("bbm", "sram", "0.1", str(100 + load)),
                    ],
                )

                with (load_dir / "congested-voq-timeseries.csv").open(
                    newline="", encoding="ascii"
                ) as handle:
                    voq = list(csv.DictReader(handle))
                self.assertEqual(
                    [(row["bm"], row["time"], row["congested_voq_count"]) for row in voq[:3]],
                    [("bbm", "0.0", "0"), ("bbm", "0.1", "3"), ("bbm", "0.2", "2")],
                )

                with (load_dir / "flow-size-summary.csv").open(
                    newline="", encoding="ascii"
                ) as handle:
                    flow_summary = list(csv.DictReader(handle))
                self.assertEqual(flow_summary[0]["flow_count"], "2")
                self.assertEqual(flow_summary[0]["avg_flow_size_bytes"], f"{200 + load}.0")
                self.assertEqual(flow_summary[0]["p99_flow_size_bytes"], str(300 + load))

                with (load_dir / "flow-size-cdf.csv").open(newline="", encoding="ascii") as handle:
                    cdf = list(csv.DictReader(handle))
                self.assertEqual(
                    [(row["flow_size_bytes"], row["cdf_percent"]) for row in cdf],
                    [(str(100 + load), "50.0"), (str(300 + load), "100.0")],
                )

                with (load_dir / "traffic-demand-matrix.csv").open(
                    newline="", encoding="ascii"
                ) as handle:
                    matrix = list(csv.DictReader(handle))
                self.assertEqual(len(matrix), 16)
                self.assertEqual(
                    next(
                        row
                        for row in matrix
                        if row["src_port"] == "0" and row["dst_port"] == "1"
                    )["demand_bytes"],
                    str(100 + load),
                )

                with (load_dir / "hotspot-share-distribution.csv").open(
                    newline="", encoding="ascii"
                ) as handle:
                    hotspot = list(csv.DictReader(handle))
                self.assertEqual(hotspot[0]["port_index"], "2")
                self.assertEqual(hotspot[-1]["port_index"], "3")

            # A second run must produce byte-identical CSVs despite process
            # completion order being nondeterministic.
            first = {
                path.relative_to(output): path.read_bytes()
                for path in output.rglob("*.csv")
            }
            self.assertEqual(
                module.run_data_stage(
                    root,
                    output,
                    total_us=1000,
                    input_bin_us=10,
                    link_gbps=100.0,
                    bms=["bbm", "dt"],
                    test_name="star-sim-backbone-trace",
                    port_count=4,
                    parallel=2,
                ),
                0,
            )
            second = {
                path.relative_to(output): path.read_bytes()
                for path in output.rglob("*.csv")
            }
            self.assertEqual(first, second)

    def test_worker_failure_is_reported_with_nonzero_status(self):
        module = load_module()
        with tempfile.TemporaryDirectory() as tmpdir:
            root = Path(tmpdir) / "results"
            run = root / "bbm" / "20%"
            run.mkdir(parents=True)
            (run / "flow-monitor" / "flow-monitor-star-sim-backbone-trace.xml").parent.mkdir()
            (run / "flow-monitor" / "flow-monitor-star-sim-backbone-trace.xml").write_text(
                "<not-xml",
                encoding="ascii",
            )
            stdout = io.StringIO()
            with contextlib.redirect_stdout(stdout):
                status = module.run_data_stage(
                    root,
                    Path(tmpdir) / "output",
                    total_us=1000,
                    input_bin_us=10,
                    link_gbps=100.0,
                    bms=["bbm"],
                    test_name="star-sim-backbone-trace",
                    parallel=2,
                )
            self.assertEqual(status, 1)
            self.assertIn("status=failed", stdout.getvalue())
            self.assertIn("[data-summary] status=failed", stdout.getvalue())


if __name__ == "__main__":
    unittest.main()
