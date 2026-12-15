"""Regression tests using only CSV tables published by the backbone tools."""

from __future__ import annotations

import csv
from pathlib import Path
import tempfile
import unittest

from scripts.hybrid_buffer.exp.backbone import config, summary, themis_sweep


TABLE = Path("data/summary/across-load/bm-summary.csv")


class BackboneSummaryTests(unittest.TestCase):
    def setUp(self):
        directory = tempfile.TemporaryDirectory()
        self.addCleanup(directory.cleanup)
        self.root = Path(directory.name)
        self.path = self.root / "sndlib" / TABLE

    def write(self, rows, path=None):
        path = path or self.path
        path.parent.mkdir(parents=True, exist_ok=True)
        with path.open("w", newline="") as stream:
            writer = csv.DictWriter(stream, fieldnames=list(rows[0]))
            writer.writeheader()
            writer.writerows(rows)
        return path

    def row(self, bm="dt", load=20, **overrides):
        # The mean of epoch drop rates need not equal the ratio of mean counts.
        return dict({
            "bm": bm, "load_percent": load, "load_label": f"50G-{load}%", "status": "OK",
            "drop_rate": 0.125, "tx_packets": 100, "total_dropped_pkts": 10,
            "peak_sram_buffered_bytes": 2_000_000, "peak_dram_buffered_bytes": 3_000_000,
            "peak_wcache_bytes": 500_000,
        }, **overrides)

    def test_uses_native_layout_and_existing_rate(self):
        for workload, names in (("sndlib", ("sndlib-traffic-matrix", "traffic-matrix")),
                                ("mawi-trace", ("mawi-trace", "pcap-trace"))):
            for name in names:
                with self.subTest(workload=workload, name=name):
                    base = self.root / name
                    path = self.write([self.row()], base / "star-sim-backbone" / name / "a/b" / TABLE)
                    row = summary.load_summary(base, workload, ["dt"])["dt", 20]
                    self.assertEqual(row.source, path)
                    self.assertEqual(row.line, 2)
                    self.assertEqual(row.percent("drop_rate"), 12.5)
                    self.assertEqual(row.by_load_path("v.csv"),
                                     path.parent.parent / "by-load/50G-20%/v.csv")

    def test_ambiguous_scenario_requires_explicit_selection(self):
        base = self.root / "star-sim-backbone/sndlib-traffic-matrix/brain"
        for name in ("a", "b"):
            self.write([self.row()], base / name / TABLE)
        with self.assertRaisesRegex(summary.DataValidationError, "found 2"):
            summary.load_summary(self.root, "sndlib", ["dt"])
        self.write([self.row()])
        self.assertEqual(summary.summary_path(self.root, "sndlib"), self.path)

    def test_rejects_invalid_or_ambiguous_result(self):
        for rows in ([self.row(), self.row()], [self.row(status="FAILED")],
                     [self.row(load="nan")], [self.row(load=30)]):
            self.write(rows)
            with self.subTest(rows=rows), self.assertRaises(summary.DataValidationError):
                summary.load_summary(self.root, "sndlib", ["dt"], loads=[20])
        self.write([self.row(load_label="../runs")])
        with self.assertRaises(summary.DataValidationError):
            summary.load_summary(self.root, "sndlib", ["dt"])["dt", 20].by_load_path("v.csv")

    def test_no_counter_fallback_for_bad_or_missing_rate(self):
        for value in ("", "inf", "nan", -0.1, 1.01, None):
            row = self.row(drop_rate=value)
            if value is None:
                del row["drop_rate"]
            self.write([row])
            with self.subTest(value=value), self.assertRaises(summary.DataValidationError):
                rows = summary.load_summary(self.root, "sndlib", ["dt"], required=["drop_rate"])
                rows["dt", 20].percent("drop_rate")

    def test_backbone_figure_uses_drop_rate_and_peaks_without_traces(self):
        from scripts.hybrid_buffer.exp.backbone import plot

        methods = ["bbm", "dt", config.DEFAULT_THEMIS_KEY, "occamy", "pushout"]
        self.write([self.row(bm, load) for bm in methods for load in (20, 30)])
        data = plot.load_workload(self.root, "sndlib")
        self.assertEqual(len(data.observations), 10)
        point = data.by_method("themis")[0]
        self.assertEqual(point.packet_loss_percent, 12.5)
        self.assertEqual((point.peak_sram_mb, point.peak_dram_mb, point.peak_wcache_mb), (2, 3, 0.5))

    def test_sweep_requires_complete_selected_series_including_extras(self):
        extras = ((16, 0.25),)
        methods = themis_sweep._expected_series_with_extras(extras)
        rows = [self.row(bm, load) for bm in methods if bm != "themis" for load in (20, 30)]
        self.write(rows)
        data = themis_sweep.load_sweep_details(self.root, ["sndlib"], extra_variants=extras)[0]
        self.assertEqual(data.missing_series, ("themis",))
        self.assertTrue(all(p.packet_loss_percent == 12.5 for p in data.observations))
        with self.assertRaises(summary.DataValidationError):
            themis_sweep.load_sweep(self.root, ["sndlib"], require_original=True)
        self.write(rows[:-1])
        with self.assertRaisesRegex(summary.DataValidationError, "themis-sbm-o16-i0p25"):
            themis_sweep.load_sweep(self.root, ["sndlib"], extra_variants=extras)


if __name__ == "__main__":
    unittest.main()
