"""Validate AI plots against the experiment-level summary CSV."""

from __future__ import annotations

import csv
from pathlib import Path
import sys
import tempfile
import unittest
from unittest import mock


REPO_ROOT = Path(__file__).resolve().parents[2]
with mock.patch.object(sys, "path", [str(REPO_ROOT), *sys.path]):
    from scripts.hybrid_buffer.exp.leaf_spine_ai.loss_data import (
        DataValidationError,
        load_loss_observation,
    )
    from scripts.hybrid_buffer.exp.ns3_ai import load_observation


TOPOLOGY = "1x1x2-1g"
GROUP_SIZE = 2
MESSAGE_SIZE_MB = 32
SCENARIO = f"alltoallv-leaf-balanced{GROUP_SIZE}-skew08-msg{MESSAGE_SIZE_MB}mb"
METHOD = "bbm"
SUMMARY_FIELDS = (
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


class AiSummaryTests(unittest.TestCase):
    def setUp(self) -> None:
        directory = tempfile.TemporaryDirectory()
        self.addCleanup(directory.cleanup)
        self.root = Path(directory.name)

    def _row(self, **overrides: object) -> dict[str, object]:
        row: dict[str, object] = {
            "topology": TOPOLOGY,
            "scenario": SCENARIO,
            "bm": METHOD,
            "group_size": GROUP_SIZE,
            "message_size_mb": MESSAGE_SIZE_MB,
            "job_count": 2,
            "avg_jct_ns": 1_500_000,
            "max_jct_ns": 2_000_000,
            "avg_switch_loss_rate": 0.125,
            "worst_switch_loss_rate": 0.25,
            "status": "OK",
        }
        row.update(overrides)
        return row

    def _write_summary(
        self,
        rows: list[dict[str, object]] | None = None,
        fields: tuple[str, ...] = SUMMARY_FIELDS,
        topology: str = TOPOLOGY,
    ) -> Path:
        path = self.root / "leaf-spine-ai-workload" / topology / "summary" / "ai-workload-summary.csv"
        path.parent.mkdir(parents=True, exist_ok=True)
        with path.open("w", newline="", encoding="utf-8") as stream:
            writer = csv.DictWriter(stream, fieldnames=fields)
            writer.writeheader()
            for row in rows if rows is not None else [self._row()]:
                writer.writerow({field: row.get(field, "") for field in fields})
        return path

    def _load_both(self):
        cct = load_observation(
            self.root, TOPOLOGY, GROUP_SIZE, MESSAGE_SIZE_MB, "comparison", METHOD
        )
        loss = load_loss_observation(
            self.root, TOPOLOGY, GROUP_SIZE, MESSAGE_SIZE_MB, "comparison", METHOD
        )
        return cct, loss

    def test_summary_is_sufficient_without_raw_run_files(self) -> None:
        path = self._write_summary()

        cct, loss = self._load_both()

        self.assertEqual(cct.method_key, "comparison")
        self.assertEqual(cct.collective_count, 2)
        self.assertAlmostEqual(cct.average_cct_ms, 1.5)
        self.assertAlmostEqual(cct.max_cct_ms, 2.0)
        self.assertEqual(loss.method_key, "comparison")
        self.assertAlmostEqual(loss.average_loss_percent, 12.5)
        self.assertAlmostEqual(loss.worst_loss_percent, 25.0)
        self.assertEqual(cct.source_summary, str(path.resolve()))
        self.assertEqual(loss.source_summary, cct.source_summary)
        self.assertEqual(cct.summary_row, 2)
        self.assertEqual(loss.summary_row, cct.summary_row)

    def test_source_method_selects_one_row_and_metadata_is_checked(self) -> None:
        self._write_summary(
            [
                self._row(bm="dt", status="INVALID"),
                self._row(topology="2x2x2-1g"),
                self._row(scenario=SCENARIO.replace("skew08", "skew12")),
                self._row(bm=METHOD),
            ]
        )
        cct, loss = self._load_both()
        self.assertAlmostEqual(cct.average_cct_ms, 1.5)
        self.assertAlmostEqual(loss.worst_loss_percent, 25.0)
        self.assertEqual(cct.summary_row, 5)

        for field, value in (("group_size", 4), ("message_size_mb", 64)):
            with self.subTest(field=field):
                self._write_summary([self._row(**{field: value})])
                with self.assertRaises(DataValidationError):
                    self._load_both()

    def test_requested_topology_selects_its_own_summary(self) -> None:
        self._write_summary()
        other = "2x2x2-1g"
        path = self._write_summary(
            [self._row(topology=other, max_jct_ns=3_000_000, worst_switch_loss_rate=0.4)],
            topology=other,
        )
        cct = load_observation(self.root, other, GROUP_SIZE, MESSAGE_SIZE_MB, METHOD, METHOD)
        loss = load_loss_observation(self.root, other, GROUP_SIZE, MESSAGE_SIZE_MB, METHOD, METHOD)
        self.assertEqual(cct.source_summary, str(path.resolve()))
        self.assertEqual(cct.max_cct_ms, 3.0)
        self.assertEqual(loss.worst_loss_percent, 40.0)
        self.assertEqual(self._load_both()[0].max_cct_ms, 2.0)

    def test_missing_summary_or_row_is_rejected(self) -> None:
        with self.assertRaises(DataValidationError):
            self._load_both()

        self._write_summary([self._row(bm="dt")])
        with self.assertRaises(DataValidationError):
            self._load_both()

    def test_duplicate_matching_rows_are_rejected(self) -> None:
        self._write_summary([self._row(), self._row()])
        with self.assertRaises(DataValidationError):
            self._load_both()

    def test_non_ok_status_is_rejected(self) -> None:
        self._write_summary([self._row(status="FAILED")])
        with self.assertRaises(DataValidationError):
            self._load_both()

    def test_missing_required_column_is_rejected(self) -> None:
        self._write_summary(fields=tuple(field for field in SUMMARY_FIELDS if field != "max_jct_ns"))
        with self.assertRaises(DataValidationError):
            load_observation(self.root, TOPOLOGY, GROUP_SIZE, MESSAGE_SIZE_MB, METHOD, METHOD)

        self._write_summary(
            fields=tuple(field for field in SUMMARY_FIELDS if field != "worst_switch_loss_rate")
        )
        with self.assertRaises(DataValidationError):
            load_loss_observation(self.root, TOPOLOGY, GROUP_SIZE, MESSAGE_SIZE_MB, METHOD, METHOD)

    def test_invalid_cct_values_are_rejected(self) -> None:
        for field, value in (("avg_jct_ns", "not-a-number"), ("max_jct_ns", -1),
                             ("max_jct_ns", "inf"), ("avg_jct_ns", 3_000_000), ("job_count", 0)):
            with self.subTest(field=field):
                self._write_summary([self._row(**{field: value})])
                with self.assertRaises(DataValidationError):
                    load_observation(self.root, TOPOLOGY, GROUP_SIZE, MESSAGE_SIZE_MB, METHOD, METHOD)

    def test_invalid_loss_values_are_rejected(self) -> None:
        for field, value in (
            ("avg_switch_loss_rate", 1.1),
            ("avg_switch_loss_rate", 0.9),
            ("avg_switch_loss_rate", "nan"),
            ("worst_switch_loss_rate", -0.1),
            ("worst_switch_loss_rate", "not-a-number"),
        ):
            with self.subTest(field=field):
                self._write_summary([self._row(**{field: value})])
                with self.assertRaises(DataValidationError):
                    load_loss_observation(self.root, TOPOLOGY, GROUP_SIZE, MESSAGE_SIZE_MB, METHOD, METHOD)


if __name__ == "__main__":
    unittest.main()
