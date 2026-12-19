"""Check the motivation-02 Crosscheck tables without running the simulator."""

import csv
from pathlib import Path
import subprocess
import sys
from tempfile import TemporaryDirectory
import unittest
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parent))
import summarize_motivation_crosscheck as crosscheck


class CrosscheckSummaryTests(unittest.TestCase):
    def setUp(self):
        tmp = TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.source = Path(tmp.name) / "star-sim-motivation-02"
        self.output = Path(tmp.name) / "tables"
        self.output.mkdir()
        self.occupancy = self.output / "buffer-occupancy.csv"
        self.throughput = self.output / "memory-throughput.csv"
        for method in ("bbm", "dt"):
            root = self.source / method
            for memory in ("sram", "dram"):
                path = root / memory / f"{memory}-buffer-usage-star-sim-test-05-{method}.csv"
                path.parent.mkdir(parents=True)
                path.write_text(f"time,allocated_{memory}_bytes\n"
                                "2.25e-6,64\n2.25e-6,128\n9e-6,256\n305e-6,512\n")
            rate = root / "dram" / f"dram-throughput-star-sim-test-05-{method}.csv"
            rate.write_text("start,end,read_rate,write_rate\n" + (
                "4e-6,6e-6,1e10,2e10\n8e-6,1e-5,2e10,0\n298e-6,305e-6,3e10,4e10\n"
                if method == "bbm" else "12e-6,13e-6,2e10,4e10\n"))
        self.dt_rate = self.source / "dt/dram/dram-throughput-star-sim-test-05-dt.csv"
        self.dt_usage = self.source / "dt/dram/dram-buffer-usage-star-sim-test-05-dt.csv"

    def test_cli_preserves_events_and_integrates_partial_bins(self):
        (self.source / "bbm/run.log").write_text("Simulation Done at sim time: 1 ms\n")
        self.dt_usage.write_text("time,allocated_dram_bytes\n0,8\n300e-6,16\n")
        subprocess.run([sys.executable, "-B", crosscheck.__file__, self.source,
                        "--output-dir", self.output], cwd=self.output, check=True)
        self.assertEqual(set(self.output.iterdir()), {self.occupancy, self.throughput})
        with self.occupancy.open() as stream:
            rows = list(csv.reader(stream))
        self.assertEqual(rows[0], ["method", "memory", "time_us", "allocated_bytes"])
        events = (("0.0", "0"), ("2.25", "128"), ("9.0", "256"), ("300.0", "256"))
        expected = [[method, memory, t, n]
                    for method, memory in (("bbm", "sram"), ("bbm", "dram"), ("dt", "sram"))
                    for t, n in events]
        expected.extend([["dt", "dram", "0.0", "8"], ["dt", "dram", "300.0", "16"]])
        self.assertEqual(rows[1:], expected)
        with self.throughput.open() as stream:
            names, *bins = csv.reader(stream)
        self.assertEqual(names, ["time_us", "bbm_dram_read_gbps", "bbm_dram_write_gbps",
                                 "dt_dram_read_gbps", "dt_dram_write_gbps"])
        expected = {0: [2, 4, 0, 0], 5: [10, 4, 0, 0], 10: [0, 0, 4, 8], 295: [12, 16, 0, 0]}
        self.assertEqual([[int(v) for v in row] for row in bins],
                         [[t, *expected.get(t, [0] * 4)] for t in range(0, 300, 5)])

    def test_long_interval_crosses_multiple_complete_bins(self):
        self.dt_rate.write_text("start,end,read_rate,write_rate\n1e-6,20e-6,1e9,0\n")
        crosscheck.summarize(self.source, self.output)
        with self.throughput.open() as stream:
            reads = [row["dt_dram_read_gbps"] for row in csv.DictReader(stream)]
        self.assertEqual(reads[:5], ["0.8", "1", "1", "1", "0"])

    def test_read_run_tracks_method_inputs_and_optional_log(self):
        root = self.source / "dt"
        inputs = [root / "sram/sram-buffer-usage-star-sim-test-05-dt.csv",
                  self.dt_usage, self.dt_rate]
        (root / "unrelated.csv").write_text("ignored\n")
        self.assertCountEqual(crosscheck.read_run(root).files, inputs)
        log = root / "run.log"
        log.write_text("Simulation Done at sim time: 1 ms\n")
        self.assertCountEqual(crosscheck.read_run(root).files, [*inputs, log])

    def test_invalid_inputs_leave_both_tables_untouched(self):
        self.occupancy.write_text("old events")
        self.throughput.write_text("old rates")
        cases = (
            (self.dt_rate, None),
            (self.source / "dt/run.log", "Run Simulation.\n"),
            (self.dt_usage, "time,allocated_dram_bytes\n"),
            (self.dt_usage, "time,allocated_dram_bytes\n301e-6,8\n"),
            (self.dt_usage, "time,allocated_dram_bytes\n0,0.5\n"),
            (self.dt_usage, "time,allocated_dram_bytes\n2e-6,1\n1e-6,2\n"),
            (self.dt_usage, "time,allocated_sram_bytes\n0,1\n"),
            (self.dt_usage, "time,time,allocated_dram_bytes\n0,0,1\n"),
            (self.dt_rate, "start,end,read_rate,write_rate\n0,1e-6,0\n"),
            (self.dt_rate, "start,end,read_rate,write_rate\n0,1e-6,nan,0\n"),
            (self.dt_rate, "start,end,read_rate,write_rate\n0,1e-6,0,-1\n"),
            (self.dt_rate, "start,end,read_rate,write_rate\n0,1e-6,0,1\n0,2e-6,3,4\n"),
            (self.dt_rate, "start,end,read_rate,write_rate\n300e-6,301e-6,1,1\n"),
        )
        for path, content in cases:
            with self.subTest(file=path.name, content=content):
                original = path.read_text() if path.exists() else None
                if content is None:
                    path.unlink()
                else:
                    path.write_text(content)
                with self.assertRaises((FileNotFoundError, ValueError)):
                    crosscheck.summarize(self.source, self.output)
                self.assertEqual(self.occupancy.read_text(), "old events")
                self.assertEqual(self.throughput.read_text(), "old rates")
                self.assertEqual(set(self.output.iterdir()), {self.occupancy, self.throughput})
                if original is None:
                    path.unlink()
                else:
                    path.write_text(original)

    def test_second_publication_failure_rolls_back_first_table(self):
        replace = Path.replace

        def fail_second(source, destination):
            if destination == self.throughput:
                raise OSError("cannot replace rates")
            return replace(source, destination)

        for previous_pair in (False, True):
            with self.subTest(previous_pair=previous_pair):
                if previous_pair:
                    self.occupancy.write_text("old events")
                    self.throughput.write_text("old rates")
                with patch.object(Path, "replace", fail_second), self.assertRaisesRegex(OSError, "rates"):
                    crosscheck.summarize(self.source, self.output)
                if previous_pair:
                    self.assertEqual(self.occupancy.read_text(), "old events")
                    self.assertEqual(self.throughput.read_text(), "old rates")
                else:
                    self.assertEqual(list(self.output.iterdir()), [])

    def test_rejects_linked_table_before_replacing_either_file(self):
        self.occupancy.write_text("old events")
        self.throughput.symlink_to(self.dt_rate)
        with self.assertRaisesRegex(ValueError, "regular output file"):
            crosscheck.summarize(self.source, self.output)
        self.assertEqual(self.occupancy.read_text(), "old events")
        self.assertTrue(self.throughput.is_symlink())


if __name__ == "__main__":
    unittest.main()
