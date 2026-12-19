import json
import os
import shutil
import stat
import subprocess
import tempfile
import textwrap
import unittest
from pathlib import Path


REPO_ROOT = Path(__file__).resolve().parents[3]
RUNNER_8X16X8 = REPO_ROOT / "run-leaf-spine-ai-workload-8x16x8-400g.sh"
RUNNERS = (
    REPO_ROOT / "run-leaf-spine-ai-workload-16x8x16-400g.sh",
    RUNNER_8X16X8,
)
PROGRAM = "hybrid-buffer-test-leaf-spine-ai-workload"


COMMON_RUN_OPTIONS = (
    "--workloads",
    "alltoall",
    "--group-mode",
    "leaf-balanced8",
    "--message-size-mb",
    "1",
    "--max-parallel",
    "1",
)


FAKE_NS3 = """\
#!/usr/bin/env python3
import json
import os
import sys
from pathlib import Path

record_path = Path(os.environ["FAKE_COMMAND_LOG"])
record = {"kind": "ns3", "argv": sys.argv[1:]}
with record_path.open("a", encoding="utf-8") as stream:
    stream.write(json.dumps(record) + "\\n")
"""


FAKE_BINARY = """\
#!/usr/bin/env python3
import json
import os
import sys
from pathlib import Path

arguments = sys.argv[1:]
options = {}
for argument in arguments:
    if argument.startswith("--") and "=" in argument:
        key, value = argument[2:].split("=", 1)
        options[key] = value

record_path = Path(os.environ["FAKE_COMMAND_LOG"])
record = {"kind": "binary", "argv": arguments, "options": options}
with record_path.open("a", encoding="utf-8") as stream:
    stream.write(json.dumps(record) + "\\n")
if options["LeafBm"] == os.environ.get("FAKE_FAIL_BM"):
    print("simulated failure", file=sys.stderr)
    raise SystemExit(17)
"""


def _make_executable(path: Path, contents: str) -> None:
    path.write_text(textwrap.dedent(contents), encoding="utf-8")
    path.chmod(path.stat().st_mode | stat.S_IXUSR | stat.S_IXGRP | stat.S_IXOTH)


class FakeRunner:
    """Run one real AI runner against a minimal fake ns-3 checkout."""

    def __init__(self, source_runner: Path):
        self._temporary = tempfile.TemporaryDirectory()
        self.root = Path(self._temporary.name)
        self.runner = self.root / source_runner.name
        shutil.copy2(source_runner, self.runner)
        self.runner.chmod(self.runner.stat().st_mode | stat.S_IXUSR)
        tools = Path("examples/hybrid-buffer/tools")
        (self.root / tools).mkdir(parents=True)
        for filename in ("simulation_scheduler.sh", "simulation_scheduler.py"):
            shutil.copy2(REPO_ROOT / tools / filename, self.root / tools / filename)

        topology_dir = (
            self.root / "examples/hybrid-buffer/leaf-spine-ai-workload/scenarios"
        )
        topology_dir.mkdir(parents=True)
        for topology_name in (
            "topology400GLeafSpine16x8x16.yaml",
            "topology400GLeafSpine8x16x8.yaml",
        ):
            (topology_dir / topology_name).write_text(
                "topology: fake\\n", encoding="utf-8"
            )

        ns3 = self.root / "ns3"
        _make_executable(ns3, FAKE_NS3)
        binary = (
            self.root
            / "build/examples/hybrid-buffer"
            / f"ns3.37-{PROGRAM}-optimized"
        )
        binary.parent.mkdir(parents=True)
        _make_executable(binary, FAKE_BINARY)

        self.command_log = self.root / "commands.jsonl"

    def run(self, *arguments: str, environment: dict[str, str] | None = None):
        clean_environment = os.environ.copy()
        for key in (
            "BMS",
            "RUN_MODE",
            "LEAF_BMS",
            "SPINE_BMS",
            "WORKLOADS",
            "GROUP_MODE",
            "GROUP_MODE_LIST",
            "MESSAGE_SIZE_MB",
            "NUM_ROUNDS",
            "ALLTOALLV_SKEW",
            "MAX_PARALLEL",
            "BM_PROFILES",
            "RDMA_DATA_TC",
            "ENABLE_TRACING",
            "BM_PROFILE_LABELS",
            "FAKE_FAIL_BM",
        ):
            clean_environment.pop(key, None)
        clean_environment.update(
            {
                "FAKE_COMMAND_LOG": str(self.command_log),
                **(environment or {}),
            }
        )
        return subprocess.run(
            ["bash", str(self.runner), *arguments],
            cwd=self.root,
            env=clean_environment,
            capture_output=True,
            text=True,
            timeout=30,
            check=False,
        )

    def records(self) -> list[dict]:
        if not self.command_log.exists():
            return []
        return [
            json.loads(line)
            for line in self.command_log.read_text(encoding="utf-8").splitlines()
            if line
        ]

    def build_records(self) -> list[dict]:
        return [record for record in self.records() if record["kind"] == "ns3"]

    def binary_records(self) -> list[dict]:
        return [record for record in self.records() if record["kind"] == "binary"]

    def close(self) -> None:
        self._temporary.cleanup()

    def __enter__(self):
        return self

    def __exit__(self, *_exc):
        self.close()


def _run_options(*extra: str) -> tuple[str, ...]:
    return (*COMMON_RUN_OPTIONS, *extra)


class LeafSpineAiBmRunnerTest(unittest.TestCase):
    def test_batch_reports_first_and_last_failures_and_runs_every_case(self):
        failures = (("dt", ("--parallel", "1")), ("bbm", ("--parallel=1",)))
        for runner in RUNNERS:
            for failing_bm, parallel in failures:
                with self.subTest(runner=runner.name, failing_bm=failing_bm), FakeRunner(
                    runner
                ) as fake:
                    result = fake.run(
                        *_run_options("--bms", "dt bbm", *parallel),
                        environment={"FAKE_FAIL_BM": failing_bm},
                    )
                    self.assertNotEqual(result.returncode, 0)
                    cases = [record["options"] for record in fake.binary_records()]
                    self.assertEqual([case["LeafBm"] for case in cases], ["dt", "bbm"])
                    failed_case = next(
                        case for case in cases if case["LeafBm"] == failing_bm
                    )
                    log = Path(failed_case["OutputDir"]) / "run.log"
                    self.assertIn(str(log), result.stderr)
                    self.assertIn("simulated failure", log.read_text(encoding="utf-8"))
                    self.assertNotIn("results root:", result.stdout)

    def test_invalid_parallel_values_are_rejected_before_build(self):
        cases = (
            (("--parallel", "0"), {}),
            (("--parallel=abc",), {}),
            (("--max-parallel", "-1"), {}),
            (("--max-parallel=",), {}),
            ((), {"MAX_PARALLEL": "0"}),
        )
        for runner in RUNNERS:
            for arguments, environment in cases:
                with self.subTest(
                    runner=runner.name, arguments=arguments, environment=environment
                ), FakeRunner(runner) as fake:
                    result = fake.run(*arguments, environment=environment)
                    self.assertNotEqual(result.returncode, 0)
                    self.assertEqual(fake.build_records(), [])

    def test_invalid_profile_prevents_case_execution(self):
        for runner in RUNNERS:
            with self.subTest(runner=runner.name), FakeRunner(runner) as fake:
                result = fake.run(
                    *_run_options("--bms", "dt bbm", "--bm-profiles", "bbm=invalid")
                )
                self.assertNotEqual(result.returncode, 0)
                self.assertIn("Unsupported BM threshold profile", result.stderr)
                self.assertEqual(fake.binary_records(), [])
                self.assertEqual(list(fake.root.rglob("reproducibility-config.txt")), [])

    def test_default_simulation_parallelism(self):
        for runner in RUNNERS:
            with self.subTest(runner=runner.name), FakeRunner(runner) as fake:
                help_result = fake.run("--help")
                self.assertRegex(help_result.stdout, r"--max-parallel .*Default: 24\b")

    def test_8x16x8_default_sweep(self):
        with FakeRunner(RUNNER_8X16X8) as fake:
            result = fake.run()
            self.assertEqual(result.returncode, 0, result.stderr)
            cases = [record["options"] for record in fake.binary_records()]
            self.assertCountEqual(
                [int(case["MessageSizeBytes"]) for case in cases],
                [size * 1024 * 1024 for size in (32, 64, 128, 256)],
            )
            for case in cases:
                self.assertEqual(case["Workload"], "alltoallv")
                self.assertEqual(case["GroupMode"], "leaf-balanced64")
                self.assertEqual(case["AllToAllVSkew"], "0.8")
                self.assertEqual(case["NumRounds"], "1")
                self.assertEqual(case["EnableTracing"], "0")
                self.assertEqual(case["LeafBm"], "dt-sram")
                self.assertEqual(case["SpineBm"], "dt-sram")
                self.assertEqual(Path(case["OutputDir"]).name, "dt-sram")

    def test_8x16x8_default_group_can_be_replaced_with_a_list(self):
        with FakeRunner(RUNNER_8X16X8) as fake:
            result = fake.run(
                "--group-mode-list",
                "leaf-balanced16 leaf-balanced32",
                environment={"MESSAGE_SIZE_MB": "1"},
            )
            self.assertEqual(result.returncode, 0, result.stderr)
            self.assertCountEqual(
                [call["options"]["GroupMode"] for call in fake.binary_records()],
                ["leaf-balanced16", "leaf-balanced32"],
            )

    def test_mixed_bms_and_custom_themis_are_forwarded_without_profile_suffix(self):
        requested = (
            "DT-SRAM",
            "bbm-reactive",
            "THEMIS",
            "THEMIS-SBM-O12P5-I0P0625",
            "DT-EVICT",
            "BBM-NO-BANDWIDTH",
        )
        expected = tuple(bm.lower() for bm in requested)
        options = _run_options("--bms", " ".join(requested))

        for runner in RUNNERS:
            with self.subTest(runner=runner.name), FakeRunner(runner) as fake:
                result = fake.run(*options)
                self.assertEqual(result.returncode, 0, result.stderr)
                builds = fake.build_records()
                self.assertEqual(len(builds), 1)
                self.assertEqual(builds[0]["argv"], ["build", PROGRAM])
                calls = fake.binary_records()
                self.assertEqual(len(calls), len(expected))
                self.assertEqual(
                    {call["options"]["LeafBm"] for call in calls},
                    set(expected),
                )
                self.assertEqual(
                    {
                        (call["options"]["LeafBm"], call["options"]["SpineBm"])
                        for call in calls
                    },
                    {(bm, bm) for bm in expected},
                )
                for call in calls:
                    output_dir = Path(call["options"]["OutputDir"])
                    self.assertEqual(output_dir.name, call["options"]["LeafBm"])
                    self.assertEqual(
                        Path(call["options"]["JctOutputFile"]).parent,
                        output_dir,
                    )
                    self.assertNotIn("dt-2", call["options"]["SimName"])
                    self.assertNotIn("dt-2", str(output_dir))
                    self.assertFalse(
                        any("ThemisPortwiseSwap" in argument for argument in call["argv"])
                    )

                custom_call = next(
                    call
                    for call in calls
                    if call["options"]["LeafBm"] == "themis-sbm-o12p5-i0p0625"
                )
                metadata = Path(custom_call["options"]["OutputDir"]) / (
                    "reproducibility-config.txt"
                )
                metadata_text = metadata.read_text(encoding="utf-8")
                self.assertIn("leaf_themis_swap_out_alpha=12.5", metadata_text)
                self.assertIn("leaf_themis_swap_in_alpha=0.0625", metadata_text)

    def test_default_bm_ignores_stale_run_mode_environment(self):
        for runner in RUNNERS:
            with self.subTest(runner=runner.name), FakeRunner(runner) as fake:
                result = fake.run(
                    *_run_options(),
                    environment={"RUN_MODE": "themis-sweep"},
                )
                self.assertEqual(result.returncode, 0, result.stderr)
                calls = fake.binary_records()
                self.assertEqual(len(calls), 1)
                self.assertEqual(calls[0]["options"]["LeafBm"], "dt-sram")
                self.assertEqual(calls[0]["options"]["SpineBm"], "dt-sram")
                self.assertEqual(len(fake.build_records()), 1)

    def test_cli_bms_override_environment(self):
        for runner in RUNNERS:
            with self.subTest(runner=runner.name), FakeRunner(runner) as fake:
                result = fake.run(
                    *_run_options("--bms=DT-SRAM"),
                    environment={"BMS": "bbm themis", "RUN_MODE": "ablation"},
                )
                self.assertEqual(result.returncode, 0, result.stderr)
                calls = fake.binary_records()
                self.assertEqual(len(calls), 1)
                self.assertEqual(calls[0]["options"]["LeafBm"], "dt-sram")
                self.assertEqual(calls[0]["options"]["SpineBm"], "dt-sram")

    def test_enable_tracing_defaults_and_respects_cli_environment_precedence(self):
        for runner in RUNNERS:
            default = "0" if runner == RUNNER_8X16X8 else "1"
            cases = (
                ("default", (), {}, default),
                ("space-separated", ("--enable-tracing", "0"), {}, "0"),
                ("equals", ("--enable-tracing=0",), {}, "0"),
                ("environment-off", (), {"ENABLE_TRACING": "0"}, "0"),
                ("environment-on", (), {"ENABLE_TRACING": "1"}, "1"),
                (
                    "cli-over-environment",
                    ("--enable-tracing", "1"),
                    {"ENABLE_TRACING": "0"},
                    "1",
                ),
            )
            for name, arguments, environment, expected in cases:
                with self.subTest(runner=runner.name, case=name), FakeRunner(
                    runner
                ) as fake:
                    result = fake.run(*_run_options(*arguments), environment=environment)
                    self.assertEqual(result.returncode, 0, result.stderr)
                    calls = fake.binary_records()
                    self.assertEqual(len(calls), 1)
                    self.assertEqual(calls[0]["options"]["EnableTracing"], expected)
                    metadata = Path(calls[0]["options"]["OutputDir"]) / (
                        "reproducibility-config.txt"
                    )
                    self.assertIn(
                        f"enable_tracing={expected}",
                        metadata.read_text(encoding="utf-8"),
                    )

    def test_invalid_enable_tracing_values_are_rejected_before_build(self):
        cases = (
            (("--enable-tracing", ""), {}),
            (("--enable-tracing=",), {}),
            (("--enable-tracing", "2"), {}),
            (("--enable-tracing", "true"), {}),
            ((), {"ENABLE_TRACING": ""}),
            ((), {"ENABLE_TRACING": "2"}),
        )
        for arguments, environment in cases:
            for runner in RUNNERS:
                with self.subTest(
                    runner=runner.name, arguments=arguments, environment=environment
                ), FakeRunner(runner) as fake:
                    result = fake.run(*arguments, environment=environment)
                    self.assertNotEqual(result.returncode, 0)
                    self.assertEqual(fake.build_records(), [])

    def test_layered_bms_use_cartesian_product(self):
        options = _run_options(
            "--bms",
            "dt-sram bbm",
            "--leaf-bms",
            "DT-EVICT OCCAMY",
            "--spine-bms",
            "THEMIS BBM-NO-BANDWIDTH",
        )
        expected = {
            (leaf, spine)
            for leaf in ("dt-evict", "occamy")
            for spine in ("themis", "bbm-no-bandwidth")
        }

        for runner in RUNNERS:
            with self.subTest(runner=runner.name), FakeRunner(runner) as fake:
                result = fake.run(*options)
                self.assertEqual(result.returncode, 0, result.stderr)
                calls = fake.binary_records()
                self.assertEqual(
                    {
                        (call["options"]["LeafBm"], call["options"]["SpineBm"])
                        for call in calls
                    },
                    expected,
                )
                self.assertEqual(len(calls), 4)

    def test_layered_bms_fall_back_to_base_bms_for_missing_layer(self):
        cases = (
            (
                ("--leaf-bms", "OCCAMY"),
                {("occamy", "dt-sram"), ("occamy", "bbm")},
            ),
            (
                ("--spine-bms", "THEMIS"),
                {("dt-sram", "themis"), ("bbm", "themis")},
            ),
        )
        for layer_option, expected in cases:
            for runner in RUNNERS:
                with self.subTest(runner=runner.name, layer=layer_option[0]), FakeRunner(
                    runner
                ) as fake:
                    result = fake.run(
                        *_run_options(
                            "--bms",
                            "DT-SRAM BBM",
                            *layer_option,
                        )
                    )
                    self.assertEqual(result.returncode, 0, result.stderr)
                    self.assertEqual(
                        {
                            (call["options"]["LeafBm"], call["options"]["SpineBm"])
                            for call in fake.binary_records()
                        },
                        expected,
                    )

    def test_list_bms_exposes_base_and_parameterized_names_without_building(self):
        for runner in RUNNERS:
            with self.subTest(runner=runner.name), FakeRunner(runner) as fake:
                result = fake.run("--list-bms")
                self.assertEqual(result.returncode, 0, result.stderr)
                for name in (
                    "dt-sram",
                    "dt",
                    "dt-evict",
                    "bbm",
                    "bbm-no-bandwidth",
                    "themis",
                ):
                    self.assertIn(name, result.stdout)
                self.assertRegex(result.stdout, r"themis-sbm-o.*-i.*")
                self.assertEqual(fake.records(), [])

    def test_help_removes_mode_and_sweep_specific_options(self):
        obsolete = (
            "--run-mode",
            "--themis-fixed-out-o8-cases",
            "--themis-fixed-out-o4-cases",
            "--themis-fixed-out-o2-cases",
            "--themis-include-legacy",
            "--list-ablation-bms",
            "--list-themis-cases",
        )
        for runner in RUNNERS:
            with self.subTest(runner=runner.name), FakeRunner(runner) as fake:
                result = fake.run("--help")
                self.assertEqual(result.returncode, 0, result.stderr)
                self.assertIn("--bms", result.stdout)
                self.assertIn("--list-bms", result.stdout)
                self.assertIn("--enable-tracing", result.stdout)
                self.assertIn("MMU statistics tracing", result.stdout)
                self.assertIn("FCT/JCT and drop diagnostics stay enabled", result.stdout)
                for option in obsolete:
                    self.assertNotIn(option, result.stdout)
                self.assertEqual(fake.records(), [])

    def test_obsolete_cli_flags_are_rejected_in_both_forms_before_build(self):
        obsolete = (
            ("--run-mode", "comparison"),
            ("--run-mode=comparison",),
            ("--themis-fixed-out-o8-cases", "8:1"),
            ("--themis-fixed-out-o8-cases=8:1",),
            ("--themis-fixed-out-o4-cases", "4:1"),
            ("--themis-fixed-out-o4-cases=4:1",),
            ("--themis-fixed-out-o2-cases", "2:1"),
            ("--themis-fixed-out-o2-cases=2:1",),
            ("--themis-include-legacy", "0"),
            ("--themis-include-legacy=0",),
            ("--list-ablation-bms",),
            ("--list-themis-cases",),
        )
        for obsolete_args in obsolete:
            for runner in RUNNERS:
                with self.subTest(runner=runner.name, args=obsolete_args), FakeRunner(
                    runner
                ) as fake:
                    result = fake.run(*obsolete_args)
                    self.assertNotEqual(result.returncode, 0)
                    self.assertEqual(fake.build_records(), [])

    def test_invalid_bm_lists_are_rejected_before_build(self):
        invalid_lists = (
            ("--bms=",),
            ("--bms", "   "),
            ("--bms", "unknown-bm"),
            ("--bms", "themis-portwise"),
            ("--bms", "pw-o8-i1"),
            ("--bms", "themis-sbm-o1-i1"),
            ("--bms", "themis-sbm-o1-i2"),
            ("--bms", "themis-sbm-o12.5-i0p0625"),
            ("--bms", "themis-sbm-o1e1-i0p1"),
            ("--bms", "themis-sbm-o" + "9" * 400 + "-i1"),
            ("--bms", "themis-sbm-o1p00000000000000001-i1"),
            ("--bms", "dt-sram dt-sram"),
            ("--bms", "DT-SRAM dt-sram"),
        )
        for invalid_args in invalid_lists:
            for runner in RUNNERS:
                with self.subTest(runner=runner.name, args=invalid_args), FakeRunner(
                    runner
                ) as fake:
                    result = fake.run(*invalid_args)
                    self.assertNotEqual(result.returncode, 0)
                    self.assertEqual(fake.build_records(), [])

    def test_invalid_layer_lists_are_rejected_before_build(self):
        invalid_lists = (
            ("--leaf-bms", "dt dt"),
            ("--spine-bms", "bbm bbm"),
            ("--leaf-bms", "   "),
            ("--spine-bms", "   "),
            ("--leaf-bms", "themis-portwise"),
            ("--spine-bms", "pw-o8-i1"),
        )
        for invalid_args in invalid_lists:
            for runner in RUNNERS:
                with self.subTest(runner=runner.name, args=invalid_args), FakeRunner(
                    runner
                ) as fake:
                    result = fake.run(
                        *_run_options("--bms", "dt-sram", *invalid_args)
                    )
                    self.assertNotEqual(result.returncode, 0)
                    self.assertEqual(fake.build_records(), [])


if __name__ == "__main__":
    unittest.main()
