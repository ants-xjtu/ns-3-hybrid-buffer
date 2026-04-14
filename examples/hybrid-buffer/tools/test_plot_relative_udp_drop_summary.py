#!/usr/bin/env python3

import csv
import importlib.util
import tempfile
import unittest
from pathlib import Path


REPO_ROOT = Path(__file__).resolve().parents[3]
SCRIPT = REPO_ROOT / "examples/hybrid-buffer/tools/plot_relative_udp_drop_summary.py"


def load_script_module():
    spec = importlib.util.spec_from_file_location("plot_relative_udp_drop_summary", SCRIPT)
    module = importlib.util.module_from_spec(spec)
    assert spec.loader is not None
    spec.loader.exec_module(module)
    return module


class PlotRelativeUdpDropSummaryTest(unittest.TestCase):
    def test_collect_rows_reads_last_tm_stats_row(self):
        module = load_script_module()
        with tempfile.TemporaryDirectory() as tmpdir:
            root = Path(tmpdir)
            run_dir = root / "bbm" / "40g-1ms"
            run_dir.mkdir(parents=True)
            tm_stats = run_dir / f"tm-stats-{module.TEST_NAME}.csv"
            with tm_stats.open("w", newline="", encoding="ascii") as handle:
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
                    ],
                )
                writer.writeheader()
                writer.writerow(
                    {
                        "time": "1",
                        "sram_buffered_bytes": "0",
                        "sram_buffered_pkts": "0",
                        "dram_buffered_bytes": "0",
                        "dram_buffered_pkts": "0",
                        "total_buffered_bytes": "0",
                        "total_buffered_pkts": "0",
                        "total_dropped_bytes": "100",
                        "total_dropped_pkts": "2",
                    }
                )
                writer.writerow(
                    {
                        "time": "2",
                        "sram_buffered_bytes": "0",
                        "sram_buffered_pkts": "0",
                        "dram_buffered_bytes": "0",
                        "dram_buffered_pkts": "0",
                        "total_buffered_bytes": "0",
                        "total_buffered_pkts": "0",
                        "total_dropped_bytes": "300",
                        "total_dropped_pkts": "7",
                    }
                )

            rows = module.collect_rows(root, 1)
            self.assertEqual(
                rows,
                [
                    {
                        "bm": "bbm",
                        "gbps": 40,
                        "total_dropped_pkts": 7,
                        "total_dropped_bytes": 300,
                    }
                ],
            )


if __name__ == "__main__":
    unittest.main()
