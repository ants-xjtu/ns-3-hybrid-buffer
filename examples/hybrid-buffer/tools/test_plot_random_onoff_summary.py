#!/usr/bin/env python3

import csv
import importlib.util
import tempfile
import unittest
import xml.etree.ElementTree as ET
from pathlib import Path


REPO_ROOT = Path(__file__).resolve().parents[3]
SCRIPT = REPO_ROOT / "examples/hybrid-buffer/tools/plot_random_onoff_summary.py"


def load_script_module():
    spec = importlib.util.spec_from_file_location("plot_random_onoff_summary", SCRIPT)
    module = importlib.util.module_from_spec(spec)
    assert spec.loader is not None
    spec.loader.exec_module(module)
    return module


class PlotRandomOnOffSummaryTest(unittest.TestCase):
    def write_usage_csv(self, path: Path, value_key: str, values: list[tuple[float, int]]) -> None:
        fieldnames = {
            "allocated_wbuffer_bytes": [
                "time",
                "free_wbuffer_buffers",
                "free_wbuffer_bytes",
                "allocated_wbuffer_buffers",
                "allocated_wbuffer_bytes",
            ],
        }[value_key]

        path.parent.mkdir(parents=True, exist_ok=True)
        with path.open("w", newline="", encoding="ascii") as handle:
            writer = csv.DictWriter(handle, fieldnames=fieldnames)
            writer.writeheader()
            for time_value, allocated_bytes in values:
                row = {name: "0" for name in fieldnames}
                row["time"] = str(time_value)
                row[value_key] = str(allocated_bytes)
                writer.writerow(row)

    def write_tm_stats_csv(
        self,
        path: Path,
        sram_buffered_bytes: list[tuple[float, int]],
        dram_buffered_bytes: list[tuple[float, int]],
        sram_dropped_pkts: list[int] | None = None,
        dram_dropped_pkts: list[int] | None = None,
    ) -> None:
        if sram_dropped_pkts is None:
            sram_dropped_pkts = [0] * len(sram_buffered_bytes)
        if dram_dropped_pkts is None:
            dram_dropped_pkts = [0] * len(dram_buffered_bytes)

        path.parent.mkdir(parents=True, exist_ok=True)
        with path.open("w", newline="", encoding="ascii") as handle:
            writer = csv.DictWriter(
                handle,
                fieldnames=[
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
                ],
            )
            writer.writeheader()
            for index, ((time_sram, sram_bytes), (time_dram, dram_bytes)) in enumerate(
                zip(sram_buffered_bytes, dram_buffered_bytes, strict=True)
            ):
                self.assertEqual(time_sram, time_dram)
                writer.writerow(
                    {
                        "time": str(time_sram),
                        "sram_buffered_bytes": str(sram_bytes),
                        "sram_buffered_pkts": str(max(0, sram_bytes // 100)),
                        "dram_buffered_bytes": str(dram_bytes),
                        "dram_buffered_pkts": str(max(0, dram_bytes // 1000)),
                        "total_buffered_bytes": str(sram_bytes + dram_bytes),
                        "total_buffered_pkts": str(max(0, sram_bytes // 100) + max(0, dram_bytes // 1000)),
                        "total_dropped_bytes": str(index),
                        "total_dropped_pkts": str(index),
                        "sram_dropped_pkts": str(sram_dropped_pkts[index]),
                        "sram_dropped_bytes": str(sram_dropped_pkts[index] * 100),
                        "dram_dropped_pkts": str(dram_dropped_pkts[index]),
                        "dram_dropped_bytes": str(dram_dropped_pkts[index] * 100),
                        "aqm_dropped_pkts": "0",
                        "aqm_dropped_bytes": "0",
                    }
                )

    def test_collect_rows_reads_kind_load_and_epoch_manifest(self):
        module = load_script_module()
        with tempfile.TemporaryDirectory() as tmpdir:
            root = Path(tmpdir)
            run_dir = root / "germany50" / "BBM" / "load-0.3"
            run_dir.mkdir(parents=True)
            (run_dir / "case.status").write_text("OK\n", encoding="ascii")
            (run_dir / "input-epochs.txt").write_text("part-001.txt\npart-002.txt\n", encoding="ascii")

            flow_monitor = run_dir / f"flow-monitor-{module.TEST_NAME}.xml"
            root_node = ET.Element("FlowMonitor")
            flow_stats = ET.SubElement(root_node, "FlowStats")
            ET.SubElement(
                flow_stats,
                "Flow",
                flowId="1",
                txBytes="1000",
                rxBytes="900",
                txPackets="10",
                rxPackets="9",
                lostPackets="0",
            )
            ET.SubElement(
                flow_stats,
                "Flow",
                flowId="2",
                txBytes="500",
                rxBytes="300",
                txPackets="5",
                rxPackets="3",
                lostPackets="0",
            )
            ET.ElementTree(root_node).write(flow_monitor, encoding="ascii")

            self.write_tm_stats_csv(
                run_dir / f"tm-stats-{module.TEST_NAME}.csv",
                [(0.1, 128), (0.2, 512)],
                [(0.1, 4096), (0.2, 2048)],
                sram_dropped_pkts=[1, 4],
                dram_dropped_pkts=[2, 3],
            )
            self.write_usage_csv(
                run_dir / f"wcache-usage-{module.TEST_NAME}.csv",
                "allocated_wbuffer_bytes",
                [(0.1, 64), (0.2, 256)],
            )

            rows, scenario_usage = module.collect_rows(root, module.TEST_NAME)
            self.assertEqual(
                rows,
                [
                    {
                        "kind": "germany50",
                        "bm": "bbm",
                        "load": 0.3,
                        "load_label": "0.3",
                        "sampled_epoch_count": 2,
                        "sampled_epochs": "part-001.txt part-002.txt",
                        "tx_packets": 15,
                        "rx_packets": 12,
                        "tx_bytes": 1500,
                        "rx_bytes": 1200,
                        "xml_lost_packets": 0,
                        "total_dropped_pkts": 3,
                        "sram_dropped_pkts": 4,
                        "dram_dropped_pkts": 3,
                        "total_dropped_bytes": 300,
                        "delivery_ratio": 12 / 15,
                        "drop_rate": 3 / 15,
                        "avg_sram_buffered_bytes": 320.0,
                        "avg_dram_buffered_bytes": 3072.0,
                        "avg_total_buffered_bytes": 3392.0,
                        "avg_wcache_usage_bytes": 160.0,
                        "peak_sram_buffered_bytes": 512,
                        "peak_dram_buffered_bytes": 4096,
                        "peak_wcache_bytes": 256,
                    }
                ],
            )
            self.assertEqual(
                scenario_usage,
                {
                    "germany50": {
                        "0.3": {
                            "sram": {"bbm": [(0.1, 128), (0.2, 512)]},
                            "dram": {"bbm": [(0.1, 4096), (0.2, 2048)]},
                            "wcache": {"bbm": [(0.1, 64), (0.2, 256)]},
                        }
                    }
                },
            )

    def test_write_kind_outputs_generates_csv_and_pdf(self):
        module = load_script_module()
        with tempfile.TemporaryDirectory() as tmpdir:
            output_dir = Path(tmpdir) / "summary" / "germany50"
            rows = [
                {
                    "bm": "bbm",
                    "load": 0.3,
                    "sampled_epoch_count": 10,
                    "sampled_epochs": "part-001.txt part-002.txt",
                    "tx_packets": 10,
                    "rx_packets": 9,
                    "total_dropped_pkts": 1,
                    "sram_dropped_pkts": 1,
                    "dram_dropped_pkts": 0,
                    "drop_rate": 0.1,
                    "delivery_ratio": 0.9,
                    "tx_bytes": 1000,
                    "rx_bytes": 900,
                    "total_dropped_bytes": 100,
                    "xml_lost_packets": 0,
                    "avg_sram_buffered_bytes": 128.0,
                    "avg_dram_buffered_bytes": 2048.0,
                    "avg_total_buffered_bytes": 2176.0,
                    "avg_wcache_usage_bytes": 64.0,
                    "peak_sram_buffered_bytes": 256,
                    "peak_dram_buffered_bytes": 4096,
                    "peak_wcache_bytes": 96,
                }
            ]
            scenario_usage = {
                "0.3": {
                    "sram": {"bbm": [(0.1, 128), (0.2, 256)]},
                    "dram": {"bbm": [(0.1, 2048), (0.2, 1024)]},
                    "wcache": {"bbm": [(0.1, 32), (0.2, 96)]},
                }
            }

            module.write_kind_outputs("germany50", rows, scenario_usage, output_dir)

            self.assertTrue((output_dir / "random-onoff-summary.csv").is_file())
            self.assertTrue((output_dir / "drop-pkts-vs-load.png").is_file())
            self.assertTrue((output_dir / "drop-pkts-vs-load.pdf").is_file())
            self.assertTrue(
                (output_dir / "scenario-usage" / "load-0.3-sram-buffered-bytes-by-bm.png").is_file()
            )
            self.assertTrue(
                (output_dir / "scenario-usage" / "load-0.3-sram-buffered-bytes-by-bm.pdf").is_file()
            )


if __name__ == "__main__":
    unittest.main()
