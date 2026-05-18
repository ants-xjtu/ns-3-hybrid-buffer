#!/usr/bin/env python3

import csv
import importlib.util
import tempfile
import unittest
from pathlib import Path


REPO_ROOT = Path(__file__).resolve().parents[3]
SCRIPT = REPO_ROOT / "examples/hybrid-buffer/tools/plot_leaf_spine_mmu_sram_usage.py"


def load_script_module():
    spec = importlib.util.spec_from_file_location("plot_leaf_spine_mmu_sram_usage", SCRIPT)
    module = importlib.util.module_from_spec(spec)
    assert spec.loader is not None
    spec.loader.exec_module(module)
    return module


class PlotLeafSpineMmuSramUsageTest(unittest.TestCase):
    def write_mmu_stats_csv(self, path: Path, rows: list[tuple[float, int]]) -> None:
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
            for time_value, buffered_bytes in rows:
                writer.writerow(
                    {
                        "time": str(time_value),
                        "sram_buffered_bytes": str(buffered_bytes),
                        "sram_buffered_pkts": str(max(0, buffered_bytes // 1000)),
                        "dram_buffered_bytes": "0",
                        "dram_buffered_pkts": "0",
                        "total_buffered_bytes": str(buffered_bytes),
                        "total_buffered_pkts": str(max(0, buffered_bytes // 1000)),
                        "total_dropped_bytes": "0",
                        "total_dropped_pkts": "0",
                        "sram_dropped_pkts": "0",
                        "sram_dropped_bytes": "0",
                        "dram_dropped_pkts": "0",
                        "dram_dropped_bytes": "0",
                        "aqm_dropped_pkts": "0",
                        "aqm_dropped_bytes": "0",
                    }
                )

    def write_usage_csv(self, path: Path, rows: list[tuple[float, int]]) -> None:
        path.parent.mkdir(parents=True, exist_ok=True)
        with path.open("w", newline="", encoding="ascii") as handle:
            writer = csv.DictWriter(
                handle,
                fieldnames=[
                    "time",
                    "free_sram_buffers",
                    "free_sram_bytes",
                    "allocated_sram_buffers",
                    "allocated_sram_bytes",
                ],
            )
            writer.writeheader()
            for time_value, allocated_bytes in rows:
                writer.writerow(
                    {
                        "time": str(time_value),
                        "free_sram_buffers": "0",
                        "free_sram_bytes": "0",
                        "allocated_sram_buffers": str(max(0, allocated_bytes // 256)),
                        "allocated_sram_bytes": str(allocated_bytes),
                    }
                )

    def test_discover_usage_traces_groups_leafs_and_spines(self):
        module = load_script_module()
        with tempfile.TemporaryDirectory() as tmpdir:
            root = Path(tmpdir)
            self.write_usage_csv(
                root / "sram-buffer-usage-leaf-spine-ai-workload-8x8x16-leaf-0.csv",
                [(0.0, 1024)],
            )
            self.write_usage_csv(
                root / "nested" / "sram-buffer-usage-leaf-spine-ai-workload-8x8x16-spine-3.csv",
                [(0.0, 2048)],
            )

            grouped = module.discover_usage_traces(root)
            self.assertEqual(list(grouped.keys()), ["leaf-spine-ai-workload-8x8x16"])
            self.assertEqual([trace.index for trace in grouped["leaf-spine-ai-workload-8x8x16"]["leaf"]], [0])
            self.assertEqual([trace.index for trace in grouped["leaf-spine-ai-workload-8x8x16"]["spine"]], [3])

    def test_main_reads_mmu_stats_csvs_when_sram_usage_csvs_are_absent(self):
        module = load_script_module()
        with tempfile.TemporaryDirectory() as tmpdir:
            results_dir = Path(tmpdir) / "results"
            output_dir = Path(tmpdir) / "analysis"
            sim_name = "leaf-spine-ai-workload-8x8x16"
            self.write_mmu_stats_csv(
                results_dir / "mmu" / f"mmu-stats-{sim_name}-leaf-0.csv",
                [(0.0, 1024), (0.001, 4096)],
            )
            self.write_mmu_stats_csv(
                results_dir / "mmu" / f"mmu-stats-{sim_name}-spine-0.csv",
                [(0.0, 512), (0.001, 1024)],
            )

            self.assertEqual(
                module.main(
                    [
                        "--results-dir",
                        str(results_dir),
                        "--output-dir",
                        str(output_dir),
                        "--sim-name",
                        sim_name,
                        "--workers",
                        "1",
                    ]
                ),
                0,
            )

            self.assertTrue((output_dir / f"mmu-sram-usage-{sim_name}-leaf.png").is_file())
            self.assertTrue((output_dir / f"mmu-sram-usage-{sim_name}-spine.png").is_file())

    def test_main_writes_leaf_and_spine_plots(self):
        module = load_script_module()
        with tempfile.TemporaryDirectory() as tmpdir:
            results_dir = Path(tmpdir) / "results"
            output_dir = Path(tmpdir) / "analysis"
            sim_name = "leaf-spine-ai-workload-8x8x16"
            self.write_usage_csv(
                results_dir / f"sram-buffer-usage-{sim_name}-leaf-0.csv",
                [(0.0, 1024), (0.001, 4096)],
            )
            self.write_usage_csv(
                results_dir / f"sram-buffer-usage-{sim_name}-leaf-1.csv",
                [(0.0, 2048), (0.001, 8192)],
            )
            self.write_usage_csv(
                results_dir / f"sram-buffer-usage-{sim_name}-spine-0.csv",
                [(0.0, 512), (0.001, 1024)],
            )

            self.assertEqual(
                module.main(
                    [
                        "--results-dir",
                        str(results_dir),
                        "--output-dir",
                        str(output_dir),
                        "--sim-name",
                        sim_name,
                        "--workers",
                        "1",
                    ]
                ),
                0,
            )

            self.assertTrue((output_dir / f"mmu-sram-usage-{sim_name}-leaf.png").is_file())
            self.assertTrue((output_dir / f"mmu-sram-usage-{sim_name}-leaf.pdf").is_file())
            self.assertTrue((output_dir / f"mmu-sram-usage-{sim_name}-spine.png").is_file())
            self.assertTrue((output_dir / f"mmu-sram-usage-{sim_name}-spine.pdf").is_file())

    def test_main_writes_plots_with_parallel_workers(self):
        module = load_script_module()
        with tempfile.TemporaryDirectory() as tmpdir:
            results_dir = Path(tmpdir) / "results"
            output_dir = Path(tmpdir) / "analysis"
            sim_names = [
                "leaf-spine-ai-workload-8x8x16-a",
                "leaf-spine-ai-workload-8x8x16-b",
            ]
            for sim_name in sim_names:
                self.write_usage_csv(
                    results_dir / f"sram-buffer-usage-{sim_name}-leaf-0.csv",
                    [(0.0, 1024), (0.001, 4096)],
                )
                self.write_usage_csv(
                    results_dir / f"sram-buffer-usage-{sim_name}-spine-0.csv",
                    [(0.0, 512), (0.001, 1024)],
                )

            self.assertEqual(
                module.main(
                    [
                        "--results-dir",
                        str(results_dir),
                        "--output-dir",
                        str(output_dir),
                        "--workers",
                        "2",
                    ]
                ),
                0,
            )

            for sim_name in sim_names:
                self.assertTrue((output_dir / f"mmu-sram-usage-{sim_name}-leaf.png").is_file())
                self.assertTrue((output_dir / f"mmu-sram-usage-{sim_name}-spine.png").is_file())


if __name__ == "__main__":
    unittest.main()
