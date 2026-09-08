import csv
import subprocess
import unittest
from io import StringIO
from pathlib import Path


REPO_ROOT = Path(__file__).resolve().parents[3]
RUNNERS = (
    REPO_ROOT / "run-leaf-spine-ai-workload-16x8x16-400g.sh",
    REPO_ROOT / "run-leaf-spine-ai-workload-8x16x8-400g.sh",
)
DEFAULT_CASES = (
    "themis-sbm-o8-i1",
    "themis-sbm-o8-i0p5",
    "themis-sbm-o8-i0p25",
    "themis-sbm-o8-i0p125",
    "themis-sbm-o4-i1",
    "themis-sbm-o4-i0p5",
    "themis-sbm-o4-i0p25",
    "themis-sbm-o4-i0p125",
    "themis-sbm-o2-i1",
    "themis-sbm-o2-i0p5",
    "themis-sbm-o2-i0p25",
    "themis-sbm-o2-i0p125",
)


def list_cases(runner: Path, *options: str) -> list[dict[str, str]]:
    result = subprocess.run(
        ["bash", str(runner), *options, "--list-themis-cases"],
        cwd=REPO_ROOT,
        check=True,
        capture_output=True,
        text=True,
    )
    return list(csv.DictReader(StringIO(result.stdout), delimiter="\t"))


class LeafSpineAiThemisSweepTest(unittest.TestCase):
    def test_default_case_list_uses_canonical_names(self):
        for runner in RUNNERS:
            with self.subTest(runner=runner.name):
                rows = list_cases(runner)
                self.assertEqual(
                    [row["case_id"] for row in rows],
                    [*DEFAULT_CASES, "themis"],
                )
                self.assertEqual(
                    [row["base_bm"] for row in rows],
                    [*DEFAULT_CASES, "themis"],
                )

    def test_legacy_case_can_be_disabled(self):
        for runner in RUNNERS:
            with self.subTest(runner=runner.name):
                rows = list_cases(runner, "--themis-include-legacy", "0")
                self.assertEqual([row["case_id"] for row in rows], list(DEFAULT_CASES))

    def test_custom_pairs_keep_canonical_case_generation(self):
        options = (
            "--themis-fixed-out-o8-cases",
            "8:0.75",
            "--themis-fixed-out-o4-cases",
            "4:0.25",
            "--themis-fixed-out-o2-cases",
            "2:0.125",
            "--themis-include-legacy",
            "0",
        )
        expected = (
            ("themis-sbm-o8-i0p75", "8", "0.75"),
            ("themis-sbm-o4-i0p25", "4", "0.25"),
            ("themis-sbm-o2-i0p125", "2", "0.125"),
        )
        for runner in RUNNERS:
            with self.subTest(runner=runner.name):
                rows = list_cases(runner, *options)
                self.assertEqual(
                    [
                        (row["case_id"], row["swap_out_alpha"], row["swap_in_alpha"])
                        for row in rows
                    ],
                    list(expected),
                )

    def test_small_decimal_pairs_keep_fixed_point_case_generation(self):
        options = (
            "--themis-fixed-out-o8-cases",
            "8:0.000001",
            "--themis-fixed-out-o4-cases",
            "4:0.5",
            "--themis-fixed-out-o2-cases",
            "2:0.25",
            "--themis-include-legacy",
            "0",
        )
        expected = (
            ("themis-sbm-o8-i0p000001", "8", "0.000001"),
            ("themis-sbm-o4-i0p5", "4", "0.5"),
            ("themis-sbm-o2-i0p25", "2", "0.25"),
        )
        for runner in RUNNERS:
            with self.subTest(runner=runner.name):
                rows = list_cases(runner, *options)
                self.assertEqual(
                    [
                        (row["case_id"], row["swap_out_alpha"], row["swap_in_alpha"])
                        for row in rows
                    ],
                    list(expected),
                )
                self.assertTrue(
                    all(
                        not any(
                            f"{digit}e{sign}" in row["case_id"]
                            for digit in "0123456789"
                            for sign in "+-"
                        )
                        for row in rows
                    )
                )

    def test_removed_bm_names_are_rejected_before_simulation(self):
        for runner in RUNNERS:
            for removed_name in ("themis-portwise", "pw-o8-i1"):
                with self.subTest(runner=runner.name, bm=removed_name):
                    result = subprocess.run(
                        [
                            "bash",
                            str(runner),
                            "--run-mode",
                            "themis-sweep",
                            "--bms",
                            removed_name,
                        ],
                        cwd=REPO_ROOT,
                        check=False,
                        capture_output=True,
                        text=True,
                    )
                    self.assertNotEqual(result.returncode, 0)
                    self.assertIn("Unsupported --bms entry for themis-sweep", result.stderr)


if __name__ == "__main__":
    unittest.main()
