"""Contracts for the summary-only AE hit-rate reader."""

from __future__ import annotations

import csv
import tempfile
import unittest
from pathlib import Path

from scripts.hybrid_buffer.exp.ns3_sram_hit import load_hit_rates


SUMMARY_FIELDS = (
    "bm", "load", "load_label", "status", "sram_unique_dequeue_pkts",
    "dram_unique_dequeue_pkts", "sram_hit_rate", "hit_rate_status",
    "observed_voq_count",
)
VOQ_FIELDS = (
    "bm", "epoch_label", "port", "priority", "voq_id",
    "sram_unique_dequeue_pkts", "dram_unique_dequeue_pkts",
    "sram_hit_rate", "hit_rate_status",
)


class SummaryHitReaderTests(unittest.TestCase):
    def setUp(self) -> None:
        directory = tempfile.TemporaryDirectory()
        self.addCleanup(directory.cleanup)
        self.root = Path(directory.name)

    def write_summary(self, *, overall: float = 0.8, status: str = "ok") -> None:
        across = self.root / "sndlib/data/summary/across-load"
        across.mkdir(parents=True)
        with (across / "bm-summary.csv").open("w", newline="", encoding="utf-8") as stream:
            writer = csv.DictWriter(stream, fieldnames=SUMMARY_FIELDS)
            writer.writeheader()
            writer.writerow({
                "bm": "themis", "load": "20", "load_label": "20%", "status": "OK",
                "sram_unique_dequeue_pkts": "8", "dram_unique_dequeue_pkts": "2",
                "sram_hit_rate": str(overall), "hit_rate_status": status,
                "observed_voq_count": "1",
            })
        by_load = across.parent / "by-load/20%"
        by_load.mkdir(parents=True)
        with (by_load / "voq-hit-rate-summary.csv").open(
            "w", newline="", encoding="utf-8"
        ) as stream:
            writer = csv.DictWriter(stream, fieldnames=VOQ_FIELDS)
            writer.writeheader()
            writer.writerow({
                "bm": "themis", "epoch_label": "sampled", "port": "3", "priority": "7",
                "voq_id": "7", "sram_unique_dequeue_pkts": "8",
                "dram_unique_dequeue_pkts": "2", "sram_hit_rate": "0.8",
                "hit_rate_status": "ok",
            })

    def test_reads_only_published_summary_values(self) -> None:
        self.write_summary(overall=0.7)
        points = load_hit_rates(
            self.root, workloads=("sndlib",), method_sources={"themis": "themis"}, loads=(20,)
        )
        self.assertEqual(len(points), 1)
        point = points[0]
        self.assertEqual(point.overall_hit_percent, 70.0)
        self.assertEqual(point.worst_port_hit_percent, 80.0)
        self.assertEqual(point.source_summary, str(
            self.root / "sndlib/data/summary/across-load/bm-summary.csv"
        ))
        self.assertEqual(point.source_voq_count, 1)
        self.assertEqual(point.ports[0].sram_hit_rate, 0.8)

    def test_rejects_non_ok_hit_summary(self) -> None:
        self.write_summary(status="incomplete")
        with self.assertRaisesRegex(ValueError, "hit_rate_status"):
            load_hit_rates(
                self.root,
                workloads=("sndlib",),
                method_sources={"themis": "themis"},
                loads=(20,),
            )

    def test_figures_read_summary_values_for_each_bm(self) -> None:
        from scripts.hybrid_buffer.exp.backbone import original_themis_hit, selected_themis_hit

        self.write_summary(overall=0.7)
        root = self.root / "sndlib/data/summary"
        for name in ("across-load/bm-summary.csv", "by-load/20%/voq-hit-rate-summary.csv"):
            path = root / name
            with path.open(newline="") as stream:
                row = next(csv.DictReader(stream))
            row.update(bm=selected_themis_hit.SELECTED_METHOD, sram_hit_rate="0.95")
            with path.open("a", newline="") as stream:
                csv.DictWriter(stream, fieldnames=list(row)).writerow(row)
        original, = original_themis_hit.load_data(self.root, ["sndlib"], loads=[20])
        self.assertEqual(original.average_hit_percent, 70)
        figures = selected_themis_hit.load_data(self.root, ["sndlib"], loads=[20])
        self.assertEqual([point.worst_port_hit_percent for point in figures], [80, 95])

    def test_rejects_partial_or_stale_port_summary(self) -> None:
        self.write_summary()
        table = self.root / "sndlib/data/summary/by-load/20%/voq-hit-rate-summary.csv"
        table.write_text(table.read_text().replace(",8,2,", ",9,2,"))
        with self.assertRaisesRegex(ValueError, "does not match"):
            load_hit_rates(
                self.root, workloads=["sndlib"], method_sources={"themis": "themis"}, loads=[20]
            )

    def test_rejects_missing_summary_instead_of_reading_raw_trace(self) -> None:
        with self.assertRaisesRegex(ValueError, "bm-summary"):
            load_hit_rates(
                self.root,
                workloads=("sndlib",),
                method_sources={"themis": "themis"},
                loads=(20,),
            )


if __name__ == "__main__":
    unittest.main()
