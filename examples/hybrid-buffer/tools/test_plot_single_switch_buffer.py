"""Focused tests for single-switch throughput interval handling."""

from __future__ import annotations

import csv
import sys
import unittest
from pathlib import Path
from tempfile import TemporaryDirectory


TOOLS_DIR = Path(__file__).resolve().parent
if str(TOOLS_DIR) not in sys.path:
    sys.path.insert(0, str(TOOLS_DIR))

import plot_single_switch_buffer as plotter  # noqa: E402


class PlotSingleSwitchBufferTest(unittest.TestCase):
    def write_throughput_csv(self, root: Path, rows: list[tuple[float, float, float]]) -> Path:
        path = root / "sram" / "sram-throughput-test.csv"
        path.parent.mkdir(parents=True, exist_ok=True)
        with path.open("w", newline="", encoding="ascii") as handle:
            writer = csv.writer(handle)
            writer.writerow(("start", "end", "read_rate", "write_rate", "total_rate"))
            for start, end, rate in rows:
                writer.writerow((start, end, rate, rate * 2, rate * 3))
        return path

    def load_rows(self, root: Path) -> tuple[list[dict], plotter.RunDiagnostics]:
        diagnostics = plotter.RunDiagnostics()
        rows = plotter.load_throughput_series(
            root,
            "sram",
            "sram-throughput",
            "test",
            diagnostics,
        )
        return rows, diagnostics

    def test_positive_intervals_insert_zero_for_gap_and_end(self) -> None:
        with TemporaryDirectory() as tmpdir:
            root = Path(tmpdir)
            self.write_throughput_csv(
                root,
                [
                    (0.0, 10e-6, 1e9),
                    (20e-6, 30e-6, 2e9),
                ],
            )

            rows, diagnostics = self.load_rows(root)

            self.assertEqual(diagnostics.warnings, [])
            self.assertEqual(
                [(row["time_us"], row["total_gbps"]) for row in rows],
                [(0, 3.0), (10, 0.0), (20, 6.0), (30, 0.0)],
            )
            self.assertEqual(
                set(rows[0]),
                {"time_us", "read_gbps", "write_gbps", "total_gbps"},
            )

    def test_contiguous_intervals_keep_step_at_shared_boundary(self) -> None:
        with TemporaryDirectory() as tmpdir:
            root = Path(tmpdir)
            self.write_throughput_csv(
                root,
                [
                    (0.0, 10e-6, 1e9),
                    (10e-6, 20e-6, 2e9),
                ],
            )

            rows, _ = self.load_rows(root)

            self.assertEqual(
                [(row["time_us"], row["total_gbps"]) for row in rows],
                [(0, 3.0), (10, 6.0), (20, 0.0)],
            )

    def test_non_positive_intervals_are_skipped(self) -> None:
        with TemporaryDirectory() as tmpdir:
            root = Path(tmpdir)
            self.write_throughput_csv(
                root,
                [
                    (10e-6, 10e-6, 1e9),
                    (20e-6, 10e-6, 2e9),
                    (30e-6, 40e-6, 3e9),
                ],
            )

            rows, diagnostics = self.load_rows(root)

            self.assertEqual([(row["time_us"], row["total_gbps"]) for row in rows], [(30, 9.0), (40, 0.0)])
            self.assertEqual(len(diagnostics.warnings), 2)

    def test_positive_sub_microsecond_interval_is_preserved(self) -> None:
        with TemporaryDirectory() as tmpdir:
            root = Path(tmpdir)
            self.write_throughput_csv(root, [(0.5e-6, 0.75e-6, 1e9)])

            rows, diagnostics = self.load_rows(root)

            self.assertEqual(diagnostics.warnings, [])
            self.assertEqual(
                [(row["time_us"], row["total_gbps"]) for row in rows],
                [(0.5, 3.0), (0.75, 0.0)],
            )

    def test_output_csv_does_not_forward_fill_bandwidth_across_idle_gap(self) -> None:
        with TemporaryDirectory() as tmpdir:
            root = Path(tmpdir)
            output_dir = root / "plots"
            output_dir.mkdir()
            self.write_throughput_csv(
                root,
                [
                    (0.0, 10e-6, 1e9),
                    (20e-6, 30e-6, 2e9),
                ],
            )
            throughput_rows, _ = self.load_rows(root)
            usage_rows = [
                {"time_us": time_us, "bytes": 100}
                for time_us in (0, 15, 20, 35)
            ]

            summary = {}
            plotter.plot_memory_device(
                output_dir,
                "sram",
                "SRAM",
                usage_rows,
                throughput_rows,
                summary,
                summary_only=True,
            )

            self.assertEqual(summary["avg_sram_total_gbps"], "3")
            with (output_dir / "sram-buffer.csv").open(newline="", encoding="ascii") as handle:
                rows = list(csv.DictReader(handle))
            by_time = {int(float(row["time_us"])): row for row in rows}
            self.assertEqual(float(by_time[15]["total_gbps"]), 0.0)
            self.assertEqual(float(by_time[20]["total_gbps"]), 6.0)
            self.assertEqual(float(by_time[35]["total_gbps"]), 0.0)


if __name__ == "__main__":
    unittest.main()
