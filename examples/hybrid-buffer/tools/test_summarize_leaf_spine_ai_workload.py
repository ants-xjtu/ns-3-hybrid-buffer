"""Tests for the standalone leaf-spine AI workload summary tool."""

from __future__ import annotations

import csv
import io
import tempfile
import unittest
from contextlib import redirect_stderr, redirect_stdout
from pathlib import Path

import summarize_leaf_spine_ai_workload as tool


TOPOLOGY = "1x1x4-1g"
SCENARIO = "alltoallv-leaf-balanced2-skew08-msg32mb"
FIELDS = (
    "topology",
    "scenario",
    "bm",
    "group_size",
    "message_size_mb",
    "job_count",
    "avg_jct_ns",
    "max_jct_ns",
    "avg_switch_loss_rate",
    "worst_switch_loss_rate",
    "status",
)
FLOWS = (
    "round,group_id,src_server_id,dst_server_id,size_bytes\n"
    "1,0,0,1,100\n1,0,1,0,100\n1,1,2,3,120\n1,1,3,2,120\n"
)
JCT = (
    "round,group_id,start_time_ns,completion_time_ns,jct_ns,workload_type\n"
    "1,0,0,100,100,AllToAllV\n1,1,10,310,300,AllToAllV\n"
)
SWITCHES = (
    "role,index,arrived_pkts,dropped_pkts\n"
    "spine,0,100,10\nleaf,0,200,40\n"
)


class CctNormalizationTest(unittest.TestCase):
    def test_reference_matches_both_group_and_message_size(self):
        values = [(2, 32, "bbm", 10), (2, 32, "themis", 15), (2, 64, "bbm", 20),
                  (2, 64, "themis", 10), (4, 32, "bbm", 40), (4, 32, "themis", 10)]
        ratios = tool.normalize_cct(values, "bbm")
        self.assertEqual(ratios[2, 32, "themis"], 1.5)
        self.assertEqual(ratios[2, 64, "themis"], 0.5)
        self.assertEqual(ratios[4, 32, "themis"], 0.25)
        self.assertEqual(tool.normalize_cct(values, "themis")[4, 32, "bbm"], 4)

    def test_invalid_duplicate_or_missing_reference(self):
        point = (2, 32, "bbm", 10)
        for extra in [point, (4, 32, "dt", 10), (2, 32, "dt", 0), (2, 32, "dt", float("nan"))]:
            with self.subTest(extra=extra), self.assertRaises(ValueError):
                tool.normalize_cct([point, extra], "bbm")


class AiWorkloadSummaryTest(unittest.TestCase):
    def setUp(self) -> None:
        temporary = tempfile.TemporaryDirectory()
        self.addCleanup(temporary.cleanup)
        self.results = Path(temporary.name) / "results"
        self.root = self.results / "leaf-spine-ai-workload"

    def write_run(
        self,
        bm: str = "bbm",
        *,
        topology: str = TOPOLOGY,
        scenario: str = SCENARIO,
        flows: str | None = FLOWS,
        jct: str | None = JCT,
        switches: str | None = SWITCHES,
    ) -> Path:
        run = self.root / topology / scenario / bm
        run.mkdir(parents=True, exist_ok=True)
        for prefix, data in (
            ("ai-flows", flows),
            ("ai-jct", jct),
            ("switch-summary", switches),
        ):
            if data is not None:
                (run / f"{prefix}-run.csv").write_text(data, encoding="ascii")
        return run

    def invoke(
        self,
        *extra: str,
        root: Path | None = None,
        output: Path | None = None,
        expected: int = 0,
    ) -> list[dict[str, str]]:
        args = [str(root or self.root), "--workers", "2", *extra]
        if output is not None:
            args.extend(("--output-dir", str(output.parent), "--summary-csv", output.name))
        errors = io.StringIO()
        with redirect_stdout(io.StringIO()), redirect_stderr(errors):
            result = tool.main(args)
        self.assertEqual(result, expected, errors.getvalue())
        summary = output or self.root / TOPOLOGY / "summary" / "ai-workload-summary.csv"
        with summary.open(newline="", encoding="ascii") as stream:
            return list(csv.DictReader(stream))

    def test_complete_run_from_workload_root(self) -> None:
        self.write_run()

        rows = self.invoke()

        self.assertEqual(len(rows), 1)
        row = rows[0]
        self.assertEqual(FIELDS, tuple(row))
        self.assertEqual(
            (row["topology"], row["scenario"], row["bm"]),
            (TOPOLOGY, SCENARIO, "bbm"),
        )
        self.assertEqual((row["group_size"], row["message_size_mb"]), ("2", "32"))
        self.assertEqual(row["job_count"], "2")
        self.assertAlmostEqual(float(row["avg_jct_ns"]), 200)
        self.assertAlmostEqual(float(row["max_jct_ns"]), 300)
        self.assertAlmostEqual(float(row["avg_switch_loss_rate"]), 0.15)
        self.assertAlmostEqual(float(row["worst_switch_loss_rate"]), 0.2)
        self.assertEqual(row["status"], "OK")

    def test_parent_results_root_and_output_override(self) -> None:
        self.write_run()
        output = self.results / "ae-summary"

        rows = self.invoke(
            root=self.results,
            output=output / "custom.csv",
        )

        self.assertEqual(len(rows), 1)
        self.assertTrue((output / "custom.csv").is_file())

    def test_default_output_is_separate_for_each_topology(self) -> None:
        other = "1x1x4-2g"
        self.write_run(topology=TOPOLOGY)
        self.write_run(topology=other)

        rows = self.invoke()

        self.assertEqual(len(rows), 1)
        self.assertEqual(rows[0]["topology"], TOPOLOGY)
        with (self.root / other / "summary" / "ai-workload-summary.csv").open(
            newline="", encoding="ascii"
        ) as stream:
            other_rows = list(csv.DictReader(stream))
        self.assertEqual(len(other_rows), 1)
        self.assertEqual(other_rows[0]["topology"], other)
        self.assertFalse((self.root / "summary").exists())

    def test_explicit_output_merges_selected_topologies(self) -> None:
        other = "1x1x4-2g"
        self.write_run(topology=TOPOLOGY)
        self.write_run(topology=other)
        output = self.results / "merged" / "ai-workload-summary.csv"

        rows = self.invoke(root=self.results, output=output)

        self.assertEqual({row["topology"] for row in rows}, {TOPOLOGY, other})
        self.assertEqual(len(rows), 2)

    def test_topology_and_scenario_filters(self) -> None:
        self.write_run("bbm")
        self.write_run("dt", topology="1x1x4-2g")
        self.write_run("pushout", scenario="alltoallv-leaf-balanced2-skew08-msg64mb")

        rows = self.invoke("--topology-regex", "1g$", "--scenario-regex", "msg32mb$")

        self.assertEqual([(row["topology"], row["bm"]) for row in rows], [(TOPOLOGY, "bbm")])
        self.assertFalse((self.root / "1x1x4-2g" / "summary").exists())

    def test_bm_filter_matches_exact_names_before_reading_runs(self) -> None:
        self.write_run("bbm")
        self.write_run("themis")
        self.write_run("themis-sbm-o8-i0p25", jct=None)
        self.write_run("dt")
        output = self.results / "selected" / "ai-workload-summary.csv"

        rows = self.invoke("--bm", "themis", "bbm", output=output)

        self.assertEqual([row["bm"] for row in rows], ["bbm", "themis"])
        self.assertEqual(list(output.parent.iterdir()), [output])

    def test_invalid_run_is_retained_and_returns_failure(self) -> None:
        self.write_run()
        self.write_run("missing", jct=None)
        duplicate = self.write_run("ambiguous")
        (duplicate / "ai-jct-other.csv").write_text(JCT, encoding="ascii")
        self.write_run("flow-missing", flows=FLOWS.replace("1,0,1,0,100\n", ""))
        self.write_run("flow-self", flows=FLOWS.replace("0,1,100", "0,0,100"))
        self.write_run("flow-duplicate", flows=FLOWS + "1,0,0,1,100\n")
        self.write_run("job-duplicate", jct=JCT + "1,0,0,100,100,AllToAllV\n")
        self.write_run("job-missing", jct=JCT.replace("1,1,10,310,300,AllToAllV\n", ""))
        self.write_run("bad-time", jct=JCT.replace("310,300", "310,301"))
        self.write_run("missing-switch", switches=SWITCHES.replace("leaf,0,200,40\n", ""))
        self.write_run("duplicate-switch", switches=SWITCHES.replace("leaf", "spine"))
        self.write_run("bad-drop", switches=SWITCHES.replace("200,40", "200,201"))
        self.write_run("no-arrival", switches=SWITCHES.replace("200,40", "0,0"))

        rows = self.invoke(expected=1)

        runs = {run.name for run in (self.root / TOPOLOGY / SCENARIO).iterdir()}
        self.assertEqual({row["bm"] for row in rows}, runs)
        for row in rows:
            with self.subTest(bm=row["bm"]):
                if row["bm"] == "bbm":
                    self.assertEqual(row["status"], "OK")
                else:
                    self.assertEqual(row["status"], "INVALID")
                    for field in ("job_count", "avg_jct_ns", "max_jct_ns",
                                  "avg_switch_loss_rate", "worst_switch_loss_rate"):
                        self.assertEqual(row[field], "")


if __name__ == "__main__":
    unittest.main()
