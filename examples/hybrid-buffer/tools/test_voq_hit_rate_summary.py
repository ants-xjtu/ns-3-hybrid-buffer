import csv
import math
from pathlib import Path
import tempfile
import unittest

from voq_hit_rate_summary import (
    DRAM,
    SRAM,
    iter_voq_counter_events,
    read_port_hit_summary,
    read_voq_hit_rates,
    summarize_hit_rates,
    worst_port_sram_hit_rate,
)


class VoqHitRateSummaryTest(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.addCleanup(self.temp.cleanup)
        self.root = Path(self.temp.name)

    def write(self, rows, name="stats/voq-stats-test.csv", counters=True):
        path = self.root / name
        path.parent.mkdir(parents=True, exist_ok=True)
        fields = ["time", "port", "priority", "vod_id", "total_buffered_pkts"]
        if counters:
            fields += [SRAM, DRAM, "sram_unique_dequeue_prob"]
        with path.open("w", newline="") as stream:
            writer = csv.DictWriter(stream, fieldnames=fields)
            writer.writeheader()
            writer.writerows(rows)

    def row(self, sram, dram, port=0, time=1, buffered=0):
        return {"time": time, "port": port, "priority": 7, "vod_id": port * 8 + 7,
                "total_buffered_pkts": buffered, SRAM: sram, DRAM: dram,
                "sram_unique_dequeue_prob": 0.123}

    def write_port_summary(self, rows, name="summary/by-load/90%/voq-hit-rate-summary.csv"):
        path = self.root / name
        path.parent.mkdir(parents=True, exist_ok=True)
        fields = [
            "bm", "run_name", "epoch_label", "port", "priority", "voq_id", "last_time",
            SRAM, DRAM, "total_buffered_pkts", "sram_hit_rate", "hit_rate_status",
        ]
        with path.open("w", newline="") as stream:
            writer = csv.DictWriter(stream, fieldnames=fields)
            writer.writeheader()
            writer.writerows(rows)
        return path

    def summary_row(
        self, *, bm="themis", epoch="epoch-0", port=0, priority=7, voq_id=7,
        sram=100, dram=20, rate="0.8", status="ok",
    ):
        return {
            "bm": bm, "run_name": "run", "epoch_label": epoch, "port": str(port),
            "priority": str(priority), "voq_id": str(voq_id), "last_time": "1",
            SRAM: str(sram), DRAM: str(dram), "total_buffered_pkts": "0",
            "sram_hit_rate": str(rate), "hit_rate_status": status,
        }

    def test_latest_event_and_weighted_result_ignore_rounded_probability(self):
        self.write([self.row(20, 5), self.row(100, 20, time=3),
                    self.row(50, 10, time=2), self.row(10, 10, port=1)])
        rows = read_voq_hit_rates(self.root, "test", "themis")
        self.assertEqual(len(rows), 2)
        self.assertEqual(rows[0]["voq_id"], "7")
        self.assertAlmostEqual(rows[0]["sram_hit_rate"], 0.8)
        self.assertEqual(rows[1]["sram_hit_rate"], 0)
        total = summarize_hit_rates(rows, "themis")
        self.assertEqual(total[SRAM], 110)
        self.assertEqual(total[DRAM], 30)
        self.assertAlmostEqual(total["sram_hit_rate"], 80 / 110)
        self.assertEqual(total["hit_rate_status"], "ok")

    def test_same_timestamp_last_event_wins(self):
        self.write([self.row(10, 1), self.row(20, 1)])
        self.assertEqual(read_voq_hit_rates(self.root, None, "themis")[0][SRAM], 20)

    def test_worst_port_combines_priorities_and_epochs_and_omits_idle_ports(self):
        bm = "themis-sbm-o8-i0p25"
        self.write([self.row(100, 20), {**self.row(50, 25), "priority": 6},
                    self.row(0, 0, port=1), self.row(100, 10, port=2)])
        first = read_voq_hit_rates(self.root, "test", bm)
        self.write([self.row(25, 5)])
        second = read_voq_hit_rates(self.root, "test", bm)
        self.assertEqual(worst_port_sram_hit_rate(first + second, bm), 1 - 50 / 175)

    def test_worst_port_requires_complete_active_counters(self):
        for counters in ([self.row(0, 0)], [self.row(100, 20, buffered=1)],
                         [self.row(100, 0), self.row(1, 2, port=1)]):
            with self.subTest(counters=counters):
                self.write(counters)
                rows = read_voq_hit_rates(self.root, "test", "themis")
                self.assertTrue(math.isnan(worst_port_sram_hit_rate(rows, "themis")))

    def test_unsplit_preferred_over_split_and_split_only_fallback(self):
        self.write([self.row(100, 20)])
        self.write([self.row(10, 5)], "stats/voq-stats-test-port-0-priority-7.csv")
        self.assertEqual(read_voq_hit_rates(self.root, "test", "themis")[0][SRAM], 100)
        (self.root / "stats/voq-stats-test.csv").unlink()
        self.assertEqual(read_voq_hit_rates(self.root, None, "themis")[0][SRAM], 10)

    def test_no_samples_missing_files_and_legacy_columns(self):
        total = summarize_hit_rates(read_voq_hit_rates(self.root, None, "themis"), "themis")
        self.assertEqual(total["hit_rate_status"], "missing")
        self.assertEqual(total[SRAM], "")
        self.assertTrue(math.isnan(total["sram_hit_rate"]))
        self.write([{"time": 1, "port": 0, "priority": 7, "vod_id": 7,
                     "total_buffered_pkts": 0}], counters=False)
        rows = read_voq_hit_rates(self.root, "test", "themis")
        self.assertEqual(rows[0]["hit_rate_status"], "missing_columns")
        self.assertEqual(summarize_hit_rates(rows, "themis")["hit_rate_status"], "missing_columns")

    def test_inflight_invalid_not_hidden_by_other_voq(self):
        self.write([self.row(0, 1), self.row(100, 0, port=1)])
        rows = read_voq_hit_rates(self.root, "test", "themis")
        total = summarize_hit_rates(rows, "themis")
        self.assertEqual(total["hit_rate_status"], "invalid")
        self.assertTrue(math.isnan(total["sram_hit_rate"]))

    def test_undrained_and_zero_departures(self):
        self.write([self.row(100, 20, buffered=3), self.row(0, 0, port=1)])
        rows = read_voq_hit_rates(self.root, "test", "themis")
        self.assertEqual(rows[0]["hit_rate_status"], "incomplete")
        self.assertEqual(rows[1]["hit_rate_status"], "no_dequeues")
        total = summarize_hit_rates(rows, "themis")
        self.assertEqual(total["hit_rate_status"], "incomplete")
        self.assertEqual(total["total_buffered_pkts"], 3)
        self.assertAlmostEqual(total["sram_hit_rate"], 0.8)

    def test_non_themis_keeps_exclusive_counter_formula(self):
        self.write([self.row(80, 20)])
        rows = read_voq_hit_rates(self.root, "test", "bbm")
        self.assertAlmostEqual(rows[0]["sram_hit_rate"], 0.8)
        self.assertAlmostEqual(summarize_hit_rates(rows, "bbm")["sram_hit_rate"], 0.8)

    def test_variant_formula_and_large_exact_integer_counts(self):
        count = 2**60 + 1
        self.write([self.row(count, 3)])
        rows = read_voq_hit_rates(self.root, "test", "themis-sbm-o4-i1")
        self.assertEqual(rows[0][SRAM], count)
        self.assertEqual(summarize_hit_rates(rows, "themis-sbm-o4-i1")[SRAM], count)

    def test_negative_counts_rejected(self):
        self.write([self.row(-1, 0)])
        with self.assertRaisesRegex(ValueError, "negative"):
            read_voq_hit_rates(self.root, "test", "themis")

    def test_ambiguous_runs_rejected_without_test_name(self):
        self.write([self.row(10, 1)])
        self.write([self.row(10, 1)], "stats/voq-stats-another.csv")
        with self.assertRaisesRegex(ValueError, "ambiguous"):
            read_voq_hit_rates(self.root, None, "themis")

    def test_common_raw_reader_parses_identity_time_and_counters(self):
        path = self.root / "stats" / "voq-stats-test.csv"
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text(
            "time,port,priority,vod_id,sram_unique_dequeue_pkts,"
            "dram_unique_dequeue_pkts\n"
            "1,2,7,15,8,2\n",
            encoding="utf-8",
        )
        rows = list(iter_voq_counter_events(path))
        self.assertEqual(len(rows), 1)
        row_number, event = rows[0]
        self.assertEqual(row_number, 2)
        self.assertEqual((event["port"], event["priority"], event["vod_id"]), (2, 7, "15"))
        self.assertEqual((event[SRAM], event[DRAM]), (8, 2))

    def test_port_summary_uses_published_rate_and_omits_idle_port(self):
        path = self.write_port_summary([
            self.summary_row(port=0, voq_id=7, sram=100, dram=20, rate="0.81"),
            self.summary_row(port=1, voq_id=15, sram=0, dram=0, rate="nan", status="no_dequeues"),
        ])
        summary = read_port_hit_summary(path, "themis")
        self.assertEqual(summary.observed_voq_count, 2)
        self.assertEqual(summary.active_port_count, 1)
        self.assertEqual(summary.zero_dequeue_port_count, 1)
        self.assertEqual(summary.sram_unique_dequeue_pkts, 100)
        self.assertEqual(summary.dram_unique_dequeue_pkts, 20)
        self.assertEqual(summary.worst_port_hit_rate, 0.81)
        self.assertIsNone(summary.ports[1].sram_hit_rate)

    def test_port_summary_aggregates_multiple_queues_and_epochs(self):
        path = self.write_port_summary([
            self.summary_row(epoch="epoch-0", port=0, priority=7, voq_id=7,
                              sram=100, dram=20, rate="0.8"),
            self.summary_row(epoch="epoch-0", port=0, priority=6, voq_id=6,
                              sram=50, dram=25, rate="0.5"),
            self.summary_row(epoch="epoch-1", port=0, priority=7, voq_id=7,
                              sram=25, dram=5, rate="0.8"),
        ])
        summary = read_port_hit_summary(path, "themis")
        self.assertEqual(summary.observed_voq_count, 2)
        self.assertEqual(summary.ports[0].sram_unique_dequeue_pkts, 175)
        self.assertEqual(summary.ports[0].dram_unique_dequeue_pkts, 50)
        self.assertAlmostEqual(summary.worst_port_hit_rate, 1 - 50 / 175)

    def test_port_summary_rejects_invalid_active_rates_or_empty_ports(self):
        for value in ("nan", "inf", "-0.1", "1.1", ""):
            with self.subTest(value=value), self.assertRaises(ValueError):
                path = self.write_port_summary([self.summary_row(rate=value)])
                read_port_hit_summary(path, "themis")
        path = self.write_port_summary([
            self.summary_row(sram=0, dram=0, rate="nan", status="no_dequeues")
        ])
        with self.assertRaisesRegex(ValueError, "no port"):
            read_port_hit_summary(path, "themis")

    def test_port_summary_accepts_mawi_single_epoch_blank_fields(self):
        path = self.write_port_summary([
            self.summary_row(epoch="", port=0, priority=7, voq_id="", sram=90, dram=10,
                              rate="0.9"),
            self.summary_row(epoch="", port=1, priority=7, voq_id="", sram=0, dram=0,
                              rate="nan", status="no_dequeues"),
        ])
        summary = read_port_hit_summary(path, "themis")
        self.assertEqual(summary.observed_voq_count, 2)
        self.assertEqual(summary.active_port_count, 1)
        self.assertAlmostEqual(summary.worst_port_hit_rate, 0.9)

    def test_port_summary_rejects_duplicate_identity_within_epoch(self):
        row = self.summary_row()
        path = self.write_port_summary([row, row])
        with self.assertRaisesRegex(ValueError, "duplicate VOQ identity"):
            read_port_hit_summary(path, "themis")

    def test_port_summary_rejects_invalid_status_and_missing_bm(self):
        path = self.write_port_summary([self.summary_row(status="incomplete")])
        with self.assertRaisesRegex(ValueError, "invalid hit_rate_status"):
            read_port_hit_summary(path, "themis")
        path = self.write_port_summary([self.summary_row(bm="bbm")])
        with self.assertRaisesRegex(ValueError, "no rows for bm"):
            read_port_hit_summary(path, "themis")


if __name__ == "__main__":
    unittest.main()
