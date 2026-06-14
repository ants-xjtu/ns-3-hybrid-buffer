#!/usr/bin/env python3

import csv
import importlib.util
import tempfile
import unittest
from pathlib import Path


REPO_ROOT = Path(__file__).resolve().parents[3]
SCRIPT = REPO_ROOT / "examples/hybrid-buffer/tools/plot_leaf_spine_p99_fct.py"


def load_script_module():
    spec = importlib.util.spec_from_file_location("plot_leaf_spine_p99_fct", SCRIPT)
    module = importlib.util.module_from_spec(spec)
    assert spec.loader is not None
    spec.loader.exec_module(module)
    return module


class PlotLeafSpineP99FctTest(unittest.TestCase):
    def test_percentile_lower_uses_floor_rank(self):
        module = load_script_module()

        self.assertEqual(module.percentile_lower([10, 20, 30, 40, 50], 0.99), 40)

    def write_fct_csv(self, path: Path, values: list[int]) -> None:
        path.parent.mkdir(parents=True, exist_ok=True)
        with path.open("w", newline="", encoding="ascii") as handle:
            writer = csv.DictWriter(
                handle,
                fieldnames=[
                    "completion_time_ns",
                    "start_time_ns",
                    "src_ip",
                    "dst_ip",
                    "src_port",
                    "dst_port",
                    "pg",
                    "size_bytes",
                    "fct_ns",
                ],
            )
            writer.writeheader()
            for index, fct_ns in enumerate(values):
                writer.writerow(
                    {
                        "completion_time_ns": str(1_000 + fct_ns + index),
                        "start_time_ns": str(1_000 + index),
                        "src_ip": "10.0.0.1",
                        "dst_ip": "10.0.0.2",
                        "src_port": str(1000 + index),
                        "dst_port": "2000",
                        "pg": "3",
                        "size_bytes": "4096",
                        "fct_ns": str(fct_ns),
                    }
                )

    def write_jct_csv(self, path: Path, values: list[int]) -> None:
        path.parent.mkdir(parents=True, exist_ok=True)
        with path.open("w", newline="", encoding="ascii") as handle:
            writer = csv.DictWriter(
                handle,
                fieldnames=[
                    "round",
                    "group_id",
                    "start_time_ns",
                    "completion_time_ns",
                    "jct_ns",
                    "workload_type",
                ],
            )
            writer.writeheader()
            for index, jct_ns in enumerate(values):
                writer.writerow(
                    {
                        "round": "1",
                        "group_id": str(index),
                        "start_time_ns": "0",
                        "completion_time_ns": str(jct_ns),
                        "jct_ns": str(jct_ns),
                        "workload_type": "AllToAllV",
                    }
                )

    def write_mmu_stats_csv(
        self,
        path: Path,
        rows: list[tuple[float, int, int, int, int, int, int]],
    ) -> None:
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
            for (
                time_value,
                sram_bytes,
                dram_bytes,
                total_bytes,
                total_drop_pkts,
                sram_drop_pkts,
                dram_drop_pkts,
            ) in rows:
                writer.writerow(
                    {
                        "time": str(time_value),
                        "sram_buffered_bytes": str(sram_bytes),
                        "sram_buffered_pkts": str(max(0, sram_bytes // 1000)),
                        "dram_buffered_bytes": str(dram_bytes),
                        "dram_buffered_pkts": str(max(0, dram_bytes // 1000)),
                        "total_buffered_bytes": str(total_bytes),
                        "total_buffered_pkts": str(max(0, total_bytes // 1000)),
                        "total_dropped_bytes": str(total_drop_pkts * 100),
                        "total_dropped_pkts": str(total_drop_pkts),
                        "sram_dropped_pkts": str(sram_drop_pkts),
                        "sram_dropped_bytes": str(sram_drop_pkts * 100),
                        "dram_dropped_pkts": str(dram_drop_pkts),
                        "dram_dropped_bytes": str(dram_drop_pkts * 100),
                        "aqm_dropped_pkts": "0",
                        "aqm_dropped_bytes": "0",
                    }
                )

    def write_run(
        self,
        root: Path,
        scenario: str,
        rx_size_mb: int,
        bm: str,
        fct_values: list[int],
        jct_values: list[int],
        prefix: Path | None = None,
    ) -> None:
        sim_name = f"{scenario}-rx{rx_size_mb}mb-{bm}"
        base_dir = root if prefix is None else root / prefix
        run_dir = base_dir / f"{scenario}-rx{rx_size_mb}mb" / bm
        self.write_jct_csv(run_dir / f"ai-jct-{sim_name}.csv", jct_values)
        self.write_fct_csv(run_dir / "rdma" / f"rdma-fct-{sim_name}.csv", fct_values)

    def write_switch_stats(
        self,
        root: Path,
        scenario: str,
        rx_size_mb: int,
        bm: str,
        role: str,
        index: int,
        rows: list[tuple[float, int, int, int, int, int, int]],
        prefix: Path | None = None,
    ) -> None:
        sim_name = f"{scenario}-rx{rx_size_mb}mb-{bm}"
        base_dir = root if prefix is None else root / prefix
        run_dir = base_dir / f"{scenario}-rx{rx_size_mb}mb" / bm
        self.write_mmu_stats_csv(
            run_dir / "mmu" / f"mmu-stats-{sim_name}-{role}-{index}.csv",
            rows,
        )

    def test_discover_sweep_traces_filters_rx_range(self):
        module = load_script_module()
        with tempfile.TemporaryDirectory() as tmpdir:
            root = Path(tmpdir)
            self.write_run(root, "alltoallv-g8-skew08", 4, "bbm", [10, 20], [100, 200])
            self.write_run(root, "alltoallv-g8-skew08", 128, "themis", [30, 40], [300, 400])

            traces = module.discover_sweep_traces(root, min_rx_mb=2, max_rx_mb=64)

            self.assertEqual(len(traces), 1)
            self.assertEqual(traces[0].scenario, "alltoallv-g8-skew08")
            self.assertEqual(traces[0].rx_size_mb, 4)
            self.assertEqual(traces[0].bm, "bbm")

    def test_summarize_sweep_traces_computes_all_metrics(self):
        module = load_script_module()
        with tempfile.TemporaryDirectory() as tmpdir:
            root = Path(tmpdir)
            self.write_run(
                root,
                "alltoallv-g8-skew08",
                8,
                "themis",
                [10, 20, 30],
                [100, 200, 300],
                prefix=Path("run-a"),
            )
            self.write_run(
                root,
                "alltoallv-g8-skew08",
                8,
                "themis",
                [40, 50],
                [400, 500],
                prefix=Path("run-b"),
            )

            traces = module.discover_sweep_traces(root, min_rx_mb=2, max_rx_mb=64)
            rows = module.summarize_sweep_traces(traces)

            self.assertEqual(
                rows,
                [
                    {
                        "scenario": "alltoallv-g8-skew08",
                        "message_size_mb": 8,
                        "rx_size_mb": 8,
                        "bm": "themis",
                        "trace_count": 2,
                        "flow_count": 5,
                        "job_count": 5,
                        "p99_fct_ns": 40,
                        "avg_fct_ns": 30.0,
                        "p99_jct_ns": 400,
                        "avg_jct_ns": 300.0,
                    }
                ],
            )

    def test_summarize_switch_traces_computes_per_node_metrics(self):
        module = load_script_module()
        with tempfile.TemporaryDirectory() as tmpdir:
            root = Path(tmpdir)
            self.write_run(root, "alltoallv-g8-skew08", 8, "bbm", [10, 20], [100, 200])
            self.write_run(root, "alltoallv-g8-skew08", 8, "themis", [30, 40], [300, 400])
            self.write_switch_stats(
                root,
                "alltoallv-g8-skew08",
                8,
                "bbm",
                "leaf",
                0,
                [(0.0, 100, 900, 1000, 10, 4, 6), (0.1, 300, 700, 1000, 10, 4, 6)],
            )
            self.write_switch_stats(
                root,
                "alltoallv-g8-skew08",
                8,
                "bbm",
                "spine",
                0,
                [(0.0, 200, 800, 1000, 30, 5, 25), (0.1, 400, 600, 1000, 30, 5, 25)],
            )
            self.write_switch_stats(
                root,
                "alltoallv-g8-skew08",
                8,
                "themis",
                "leaf",
                0,
                [(0.0, 500, 1500, 2000, 20, 8, 12), (0.1, 700, 1300, 2000, 20, 8, 12)],
            )
            self.write_switch_stats(
                root,
                "alltoallv-g8-skew08",
                8,
                "themis",
                "spine",
                0,
                [(0.0, 600, 1400, 2000, 20, 10, 10), (0.1, 800, 1200, 2000, 20, 10, 10)],
            )

            traces = module.discover_sweep_traces(root, min_rx_mb=2, max_rx_mb=64)
            rows = module.summarize_switch_traces(traces)

            self.assertEqual(
                rows,
                [
                    {
                        "scenario": "alltoallv-g8-skew08",
                        "message_size_mb": 8,
                        "rx_size_mb": 8,
                        "bm": "bbm",
                        "role": "leaf",
                        "index": 0,
                        "run_count": 1,
                        "total_dropped_pkts": 10,
                        "drop_rate": 0.25,
                        "sram_dropped_pkts": 4,
                        "dram_dropped_pkts": 6,
                        "avg_total_buffered_bytes": 1000,
                        "avg_sram_buffered_bytes": 200,
                        "avg_dram_buffered_bytes": 800,
                        "drop_rate_method": "share_of_run_drops",
                    },
                    {
                        "scenario": "alltoallv-g8-skew08",
                        "message_size_mb": 8,
                        "rx_size_mb": 8,
                        "bm": "bbm",
                        "role": "spine",
                        "index": 0,
                        "run_count": 1,
                        "total_dropped_pkts": 30,
                        "drop_rate": 0.75,
                        "sram_dropped_pkts": 5,
                        "dram_dropped_pkts": 25,
                        "avg_total_buffered_bytes": 1000,
                        "avg_sram_buffered_bytes": 300,
                        "avg_dram_buffered_bytes": 700,
                        "drop_rate_method": "share_of_run_drops",
                    },
                    {
                        "scenario": "alltoallv-g8-skew08",
                        "message_size_mb": 8,
                        "rx_size_mb": 8,
                        "bm": "themis",
                        "role": "leaf",
                        "index": 0,
                        "run_count": 1,
                        "total_dropped_pkts": 20,
                        "drop_rate": 0.5,
                        "sram_dropped_pkts": 8,
                        "dram_dropped_pkts": 12,
                        "avg_total_buffered_bytes": 2000,
                        "avg_sram_buffered_bytes": 600,
                        "avg_dram_buffered_bytes": 1400,
                        "drop_rate_method": "share_of_run_drops",
                    },
                    {
                        "scenario": "alltoallv-g8-skew08",
                        "message_size_mb": 8,
                        "rx_size_mb": 8,
                        "bm": "themis",
                        "role": "spine",
                        "index": 0,
                        "run_count": 1,
                        "total_dropped_pkts": 20,
                        "drop_rate": 0.5,
                        "sram_dropped_pkts": 10,
                        "dram_dropped_pkts": 10,
                        "avg_total_buffered_bytes": 2000,
                        "avg_sram_buffered_bytes": 700,
                        "avg_dram_buffered_bytes": 1300,
                        "drop_rate_method": "share_of_run_drops",
                    },
                ],
            )

    def test_main_writes_summary_csv_and_four_plot_outputs(self):
        module = load_script_module()
        with tempfile.TemporaryDirectory() as tmpdir:
            results_dir = Path(tmpdir) / "results"
            output_dir = Path(tmpdir) / "analysis"
            self.write_run(results_dir, "alltoallv-g8-skew08", 2, "bbm", [1_000, 2_000], [10_000, 20_000])
            self.write_switch_stats(
                results_dir,
                "alltoallv-g8-skew08",
                2,
                "bbm",
                "leaf",
                0,
                [(0.0, 100, 300, 400, 1, 1, 0), (0.1, 300, 100, 400, 1, 1, 0)],
            )
            self.write_switch_stats(
                results_dir,
                "alltoallv-g8-skew08",
                2,
                "bbm",
                "spine",
                0,
                [(0.0, 120, 280, 400, 3, 1, 2), (0.1, 280, 120, 400, 3, 1, 2)],
            )
            self.write_run(
                results_dir,
                "alltoallv-g8-skew08",
                4,
                "themis",
                [2_000, 4_000, 8_000],
                [30_000, 40_000, 50_000],
            )
            self.write_switch_stats(
                results_dir,
                "alltoallv-g8-skew08",
                4,
                "themis",
                "leaf",
                0,
                [(0.0, 200, 600, 800, 2, 1, 1), (0.1, 600, 200, 800, 2, 1, 1)],
            )
            self.write_switch_stats(
                results_dir,
                "alltoallv-g8-skew08",
                4,
                "themis",
                "spine",
                0,
                [(0.0, 400, 400, 800, 2, 0, 2), (0.1, 500, 300, 800, 2, 0, 2)],
            )
            self.write_run(
                results_dir,
                "alltoallv-g8-skew08",
                128,
                "pushout",
                [9_000],
                [60_000],
            )

            self.assertEqual(
                module.main(
                    [
                        str(results_dir),
                        "--output-dir",
                        str(output_dir),
                        "--time-unit",
                        "us",
                    ]
                ),
                0,
            )

            summary_csv = output_dir / "leaf-spine-message-size-sweep-summary.csv"
            self.assertTrue(summary_csv.is_file())
            self.assertTrue((output_dir / "leaf-spine-p99-fct-vs-msgsize.png").is_file())
            self.assertTrue((output_dir / "leaf-spine-p99-fct-vs-msgsize.pdf").is_file())
            self.assertTrue((output_dir / "leaf-spine-avg-fct-vs-msgsize.png").is_file())
            self.assertTrue((output_dir / "leaf-spine-p99-jct-vs-msgsize.png").is_file())
            self.assertTrue((output_dir / "leaf-spine-avg-jct-vs-msgsize.png").is_file())
            switch_summary_csv = output_dir / "leaf-spine-switch-summary.csv"
            self.assertTrue(switch_summary_csv.is_file())
            self.assertTrue(
                (
                    output_dir
                    / "switch-summary"
                    / "leaf-spine-switch-summary-alltoallv-g8-skew08-leaf-0.png"
                ).is_file()
            )
            self.assertTrue(
                (
                    output_dir
                    / "switch-summary"
                    / "leaf-spine-switch-summary-alltoallv-g8-skew08-spine-0.png"
                ).is_file()
            )

            with summary_csv.open(newline="", encoding="ascii") as handle:
                rows = list(csv.DictReader(handle))

            self.assertEqual(
                rows,
                [
                    {
                        "scenario": "alltoallv-g8-skew08",
                        "message_size_mb": "2",
                        "rx_size_mb": "2",
                        "bm": "bbm",
                        "trace_count": "1",
                        "flow_count": "2",
                        "job_count": "2",
                        "p99_fct_ns": "1000",
                        "avg_fct_ns": "1500.0",
                        "p99_jct_ns": "10000",
                        "avg_jct_ns": "15000.0",
                    },
                    {
                        "scenario": "alltoallv-g8-skew08",
                        "message_size_mb": "4",
                        "rx_size_mb": "4",
                        "bm": "themis",
                        "trace_count": "1",
                        "flow_count": "3",
                        "job_count": "3",
                        "p99_fct_ns": "4000",
                        "avg_fct_ns": "4666.666666666667",
                        "p99_jct_ns": "40000",
                        "avg_jct_ns": "40000.0",
                    },
                ],
            )

            with switch_summary_csv.open(newline="", encoding="ascii") as handle:
                switch_rows = list(csv.DictReader(handle))

            self.assertEqual(
                switch_rows,
                [
                    {
                        "scenario": "alltoallv-g8-skew08",
                        "message_size_mb": "2",
                        "rx_size_mb": "2",
                        "bm": "bbm",
                        "role": "leaf",
                        "index": "0",
                        "run_count": "1",
                        "total_dropped_pkts": "1",
                        "drop_rate": "0.25",
                        "sram_dropped_pkts": "1",
                        "dram_dropped_pkts": "0",
                        "avg_total_buffered_bytes": "400",
                        "avg_sram_buffered_bytes": "200",
                        "avg_dram_buffered_bytes": "200",
                        "drop_rate_method": "share_of_run_drops",
                    },
                    {
                        "scenario": "alltoallv-g8-skew08",
                        "message_size_mb": "2",
                        "rx_size_mb": "2",
                        "bm": "bbm",
                        "role": "spine",
                        "index": "0",
                        "run_count": "1",
                        "total_dropped_pkts": "3",
                        "drop_rate": "0.75",
                        "sram_dropped_pkts": "1",
                        "dram_dropped_pkts": "2",
                        "avg_total_buffered_bytes": "400",
                        "avg_sram_buffered_bytes": "200",
                        "avg_dram_buffered_bytes": "200",
                        "drop_rate_method": "share_of_run_drops",
                    },
                    {
                        "scenario": "alltoallv-g8-skew08",
                        "message_size_mb": "4",
                        "rx_size_mb": "4",
                        "bm": "themis",
                        "role": "leaf",
                        "index": "0",
                        "run_count": "1",
                        "total_dropped_pkts": "2",
                        "drop_rate": "0.5",
                        "sram_dropped_pkts": "1",
                        "dram_dropped_pkts": "1",
                        "avg_total_buffered_bytes": "800",
                        "avg_sram_buffered_bytes": "400",
                        "avg_dram_buffered_bytes": "400",
                        "drop_rate_method": "share_of_run_drops",
                    },
                    {
                        "scenario": "alltoallv-g8-skew08",
                        "message_size_mb": "4",
                        "rx_size_mb": "4",
                        "bm": "themis",
                        "role": "spine",
                        "index": "0",
                        "run_count": "1",
                        "total_dropped_pkts": "2",
                        "drop_rate": "0.5",
                        "sram_dropped_pkts": "0",
                        "dram_dropped_pkts": "2",
                        "avg_total_buffered_bytes": "800",
                        "avg_sram_buffered_bytes": "450",
                        "avg_dram_buffered_bytes": "350",
                        "drop_rate_method": "share_of_run_drops",
                    },
                ],
            )


if __name__ == "__main__":
    unittest.main()
