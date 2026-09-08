import csv
import math
from pathlib import Path
import tempfile
import unittest

from voq_hit_rate_summary import DRAM, SRAM, read_voq_hit_rates, summarize_hit_rates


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


if __name__ == "__main__":
    unittest.main()
