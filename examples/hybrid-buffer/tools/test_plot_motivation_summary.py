"""Numerical and rendering regressions for motivation BM comparisons."""

import csv
from pathlib import Path
import sys
import tempfile
import unittest
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parent))
import plot_motivation_summary as plotter


class MotivationSummaryTest(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.addCleanup(self.tmp.cleanup)
        self.root = Path(self.tmp.name)
        self.diagnostics = plotter.Diagnostics(self.root / "plots", [])

    def write_csv(self, path, fields, rows):
        path.parent.mkdir(parents=True, exist_ok=True)
        with path.open("w", newline="") as handle:
            writer = csv.writer(handle)
            writer.writerow(fields)
            writer.writerows(rows)
        return path

    def test_usage_units_and_last_equal_timestamp(self):
        path = self.write_csv(self.root / "usage.csv", ["time", "allocated_sram_bytes"],
                              [(0, 1024), (0, 2048), (1e-6, 4096)])
        values = plotter.read_usage(path, "allocated_sram_bytes", 1, self.diagnostics)
        self.assertEqual(values, {0: 2048, 1: 4096})
        self.assertEqual(plotter.seconds_to_us("0.001"), 1000)
        self.assertEqual(plotter.bytes_to_kib(2048), 2)
        self.assertEqual(plotter.bytes_to_mib(1048576), 1)

    def test_throughput_coverage_and_idle_gaps(self):
        path = self.write_csv(
            self.root / "throughput.csv",
            ["start", "end", "read_rate", "write_rate", "total_rate"],
            [(0.5e-6, 1.5e-6, 2e9, 4e9, 6e9), (3e-6, 4e-6, 4e9, 8e9, 12e9),
             (5e-6, 5e-6, 1e9, 1e9, 2e9)],
        )
        values = plotter.read_throughput(path, 1, self.diagnostics)
        for t, expected in ((0, 1), (1, 1), (2, 0), (3, 4)):
            self.assertAlmostEqual(values[t]["read_gbps"], expected)
        self.assertAlmostEqual(sum(row["read_gbps"] for row in values.values()), 6)
        self.assertTrue(self.diagnostics.warnings)

    def test_asynchronous_voqs_are_aligned_without_zeroing_missing_bm(self):
        path = self.write_csv(
            self.root / "voq.csv",
            ["time", "port", "priority", "total_buffered_bytes", "total_buffered_pkts"],
            [(0, 0, 7, 4096, 4), (0, 0, 7, 2048, 2),
             (1e-6, 1, 7, 1024, 1), (2e-6, 0, 7, 3072, 3)],
        )
        dt = dict(plotter.read_voq(path, 1, self.diagnostics))
        bbm = {(0, 7): {1: {"bytes": 1024, "pkts": 1}}}
        keys = plotter.write_voq_csv(self.root, ["dt", "bbm"], {"dt": dt, "bbm": bbm})
        self.assertEqual(keys, [(0, 7), (1, 7)])
        with (self.root / "voq-comparison.csv").open() as handle:
            rows = [r for r in csv.DictReader(handle) if r["port"] == "0"]
        self.assertEqual(rows[0]["dt_total_buffered_bytes"], "2048")
        self.assertEqual(rows[0]["bbm_total_buffered_bytes"], "")
        self.assertEqual(rows[1]["dt_total_buffered_bytes"], "2048")
        self.assertEqual(rows[2]["bbm_total_buffered_bytes"], "1024")

    def test_rate_plot_sorts_gap_bins_and_uses_separate_step_panels(self):
        rates = {0: {f: 2 for f in plotter.THROUGHPUT_FIELDS},
                 3: {f: 4 for f in plotter.THROUGHPUT_FIELDS},
                 1: {f: 0 for f in plotter.THROUGHPUT_FIELDS},
                 2: {f: 0 for f in plotter.THROUGHPUT_FIELDS}}
        with patch.object(plotter, "save_figure") as save:
            plotter._plot_throughput(self.root, ["dt"], {"dt": {"sram": rates}})
        figure = save.call_args.args[0]
        try:
            self.assertEqual(len(figure.axes), 9)
            for axis in figure.axes[:3]:
                self.assertEqual(list(axis.lines[0].get_xdata()), [0, 1, 2, 3])
                self.assertEqual(axis.lines[0].get_drawstyle(), "steps-post")
        finally:
            plotter.plt.close(figure)

    def test_missing_input_fails_and_preserves_previous_figures(self):
        output = self.root / "plots" / "summary"
        output.mkdir(parents=True)
        previous = output / "buffer-occupancy.png"
        previous.write_bytes(b"previous render")
        code = plotter.main(["--scenario-dir", str(self.root), "--test-prefix", "test",
                             "--bms", "dt bbm"])
        self.assertNotEqual(code, 0)
        self.assertEqual(previous.read_bytes(), b"previous render")

    def test_resolve_does_not_substitute_other_simulation(self):
        path = self.root / "sram" / "sram-buffer-usage-old.csv"
        path.parent.mkdir()
        path.write_text("time,allocated_sram_bytes\n0,1024\n")
        self.assertIsNone(plotter._resolve_file(self.root, "sram", "sram-buffer-usage", "test-dt"))

    def test_two_bm_render_writes_figures_and_cleans_owned_stale_outputs(self):
        for bm, value in (("dt", 1024), ("bbm", 2048)):
            self.write_csv(
                self.root / bm / "sram" / f"sram-buffer-usage-test-{bm}.csv",
                ["time", "allocated_sram_bytes"], [(0, 0), (1e-6, value), (2e-6, 0)],
            )
        output = self.root / "plots" / "summary"
        output.mkdir(parents=True)
        (output / "voq-bytes.png").write_bytes(b"stale")
        (output / "notes.txt").write_text("keep")
        self.assertEqual(plotter.main(["--scenario-dir", str(self.root),
                                        "--test-prefix", "test", "--bms", "dt bbm"]), 0)
        self.assertFalse((output / "voq-bytes.png").exists())
        self.assertEqual((output / "notes.txt").read_text(), "keep")
        for suffix in ("png", "pdf", "csv"):
            self.assertGreater((output / f"buffer-occupancy.{suffix}").stat().st_size, 0)
        with (output / "buffer-occupancy.csv").open() as handle:
            rows = list(csv.DictReader(handle))
        self.assertEqual(rows[1]["dt_sram_allocated_kib"], "1")
        self.assertEqual(rows[1]["bbm_sram_allocated_kib"], "2")


if __name__ == "__main__":
    unittest.main()
