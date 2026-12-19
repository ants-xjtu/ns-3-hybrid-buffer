"""Regression checks for motivation scenario files and batch-script configuration."""

import json
import os
from pathlib import Path
import shutil
import subprocess
import tempfile
import unittest

import yaml


ROOT = Path(__file__).resolve().parents[4]
SCENARIOS = ROOT / "examples/hybrid-buffer/star-sim-motivation-tests/scenarios"


class MotivationScenariosTest(unittest.TestCase):
    def test_hbm_paths_and_channel_layout(self):
        for number, hosts in enumerate((32, 22, 22, 32), 1):
            with self.subTest(scenario=number):
                config = yaml.safe_load(
                    (SCENARIOS / f"topologyMotivation{number:02d}.yaml").read_text()
                )
                self.assertEqual(config["Topology"], {"type": "star", "numHosts": hosts})
                tm = config["TrafficManager"]
                self.assertEqual(tm["dramConfigPath"], "hbmStar8Ch.yaml")
                hbm = yaml.safe_load((SCENARIOS / tm["dramConfigPath"]).read_text())
                dram = hbm["MemorySystem"]["DRAM"]
                timing = dram["timing"]
                self.assertEqual(timing["rate"], 1600)
                self.assertNotIn("nRTW", timing)
                self.assertNotIn("tRTW", timing)
                channels = dram["org"]["channel"]
                self.assertEqual(tm["dramChannelNum"], channels)
                self.assertEqual(tm["dramBufferSize"], channels * tm["wcacheChunkSize"])
                self.assertEqual(channels, 8)

    def install_runner(self, root):
        shutil.copy2(ROOT / "run-motivation.sh", root / "run-motivation.sh")
        tools = Path("examples/hybrid-buffer/tools")
        (root / tools).mkdir(parents=True)
        for filename in ("simulation_scheduler.sh", "simulation_scheduler.py"):
            shutil.copy2(ROOT / tools / filename, root / tools / filename)

    def run_batch(self, root, **overrides):
        self.install_runner(root)
        ns3 = root / "ns3"
        ns3.write_text("#!/usr/bin/env bash\nexit 0\n")
        ns3.chmod(0o755)
        binaries = root / "build/examples/hybrid-buffer"
        binaries.mkdir(parents=True)
        for number in range(1, 5):
            binary = binaries / f"ns3.37-star-sim-motivation-{number:02d}-optimized"
            binary.write_text(
                "#!/usr/bin/env python3\n"
                "import json, pathlib, sys\n"
                "args = dict(arg[2:].split('=', 1) for arg in sys.argv[1:])\n"
                "output = pathlib.Path(args['OutputDir']) / 'args.json'\n"
                "output.write_text(json.dumps(args))\n"
            )
            binary.chmod(0o755)
        env = os.environ.copy()
        for key in ("PROGRAMS", "BMS", "MAX_PARALLEL", "TOPOLOGY_YAML"):
            env.pop(key, None)
        env.update(BMS="dt", MAX_PARALLEL="2")
        env.update(overrides)
        subprocess.run(
            ["bash", str(root / "run-motivation.sh")],
            cwd=root, env=env, check=True, capture_output=True, text=True,
        )
        return sorted((root / "results").rglob("args.json"))

    def prepare_cli_repo(self, root):
        """Create a fake repository that records builds without running ns-3."""
        self.install_runner(root)
        calls = root / "ns3.calls"
        build_marker = root / "ns3.build"
        ns3 = root / "ns3"
        ns3.write_text(
            "#!/usr/bin/env bash\n"
            "printf '%s\\n' \"$*\" >> \"${MOTIVATION_TEST_NS3_CALLS}\"\n"
            "if [[ \"${1:-}\" == build ]]; then\n"
            "  touch \"${MOTIVATION_TEST_NS3_BUILD}\"\n"
            "fi\n"
            "exit 0\n"
        )
        ns3.chmod(0o755)

        binaries = root / "build/examples/hybrid-buffer"
        binaries.mkdir(parents=True)
        for number in range(1, 5):
            binary = binaries / f"ns3.37-star-sim-motivation-{number:02d}-optimized"
            binary.write_text(
                "#!/usr/bin/env python3\n"
                "import json, os, pathlib, sys\n"
                "args = dict(arg[2:].split('=', 1) for arg in sys.argv[1:])\n"
                "if os.environ.get('MOTIVATION_TEST_FAIL_SIM') == args['bm']:\n"
                "    raise SystemExit(17)\n"
                "output_dir = pathlib.Path(args['OutputDir'])\n"
                "output_dir.mkdir(parents=True, exist_ok=True)\n"
                "(output_dir / 'args.json').write_text(json.dumps(args))\n"
                "(output_dir / f\"tm-stats-{args['SimName']}.csv\").write_text('time\\n')\n"
            )
            binary.chmod(0o755)
        self.install_plot_stubs(root)
        return calls, build_marker

    def install_plot_stubs(self, root):
        """Install matplotlib-free plot command stubs in expected tool paths."""
        for tool_dir in (
            root / "tools",
            root / "examples/hybrid-buffer/tools",
        ):
            tool_dir.mkdir(parents=True, exist_ok=True)
            for filename, tool_name in (
                ("plot_motivation_summary.py", "summary"),
                ("plot_single_switch_buffer.py", "detail"),
            ):
                script = tool_dir / filename
                script.write_text(
                    "#!/usr/bin/env python3\n"
                    "import json, os, pathlib, sys\n"
                    "log = pathlib.Path(os.environ['MOTIVATION_TEST_PLOT_CALLS'])\n"
                    "log.parent.mkdir(parents=True, exist_ok=True)\n"
                    f"record = {{'tool': {tool_name!r}, 'argv': sys.argv[1:]}}\n"
                    "with log.open('a', encoding='utf-8') as stream:\n"
                    "    stream.write(json.dumps(record) + '\\n')\n"
                )
                script.chmod(0o755)

    def run_cli(self, root, args, setup_results=None, **overrides):
        calls, build_marker = self.prepare_cli_repo(root)
        env = os.environ.copy()
        for key in (
            "PROGRAMS",
            "BMS",
            "MAX_PARALLEL",
            "TOPOLOGY_YAML",
            "MOTIVATION_TEST_NS3_CALLS",
            "MOTIVATION_TEST_NS3_BUILD",
            "MOTIVATION_TEST_PLOT_CALLS",
            "MOTIVATION_TEST_FAIL_SIM",
        ):
            env.pop(key, None)
        env.update(
            MOTIVATION_TEST_NS3_CALLS=str(calls),
            MOTIVATION_TEST_NS3_BUILD=str(build_marker),
            MOTIVATION_TEST_PLOT_CALLS=str(root / "plot.calls"),
        )
        env.update(overrides)
        if setup_results is not None:
            setup_results(root)
        completed = subprocess.run(
            ["bash", str(root / "run-motivation.sh"), *args],
            cwd=root,
            env=env,
            capture_output=True,
            text=True,
        )
        outputs = sorted(root.rglob("args.json"))
        return completed, outputs, calls, build_marker

    def read_plot_calls(self, root):
        path = root / "plot.calls"
        if not path.exists():
            return []
        return [json.loads(line) for line in path.read_text().splitlines()]

    @staticmethod
    def plot_option(argv, option):
        for index, argument in enumerate(argv):
            if argument == option:
                return argv[index + 1]
            if argument.startswith(f"{option}="):
                return argument.split("=", 1)[1]
        raise AssertionError(f"missing {option} in {argv}")

    @staticmethod
    def make_result_fixture(root, results_root, program, bms):
        scenario_dir = results_root / program
        scenario_dir.mkdir(parents=True, exist_ok=True)
        prefix = "star-sim-test-04"
        for bm in bms:
            case_dir = scenario_dir / bm
            case_dir.mkdir(parents=True, exist_ok=True)
            (case_dir / f"tm-stats-{prefix}-{bm}.csv").write_text("time\n")

    def test_default_run_does_not_start_plotting(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            completed, outputs, _, _ = self.run_cli(
                root,
                ["--programs", "star-sim-motivation-01", "--bms", "dt"],
            )
            self.assertEqual(completed.returncode, 0, completed.stderr)
            self.assertEqual(len(outputs), 1)
            self.assertEqual(self.read_plot_calls(root), [])

    def test_summary_runs_once_for_selected_bms_and_results_root(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            results_root = root / "custom results"
            completed, outputs, _, _ = self.run_cli(
                root,
                [
                    "--programs",
                    "star-sim-motivation-01",
                    "--bms",
                    "dt bbm",
                    "--summary",
                    "--bin-us",
                    "7",
                    "--results-root",
                    str(results_root),
                ],
            )
            self.assertEqual(completed.returncode, 0, completed.stderr)
            self.assertEqual(len(outputs), 2)
            calls = self.read_plot_calls(root)
            self.assertEqual([call["tool"] for call in calls], ["summary"])
            argv = calls[0]["argv"]
            self.assertEqual(
                self.plot_option(argv, "--scenario-dir"),
                str(results_root / "star-sim-motivation-01"),
            )
            self.assertEqual(self.plot_option(argv, "--test-prefix"), "star-sim-test-04")
            self.assertEqual(self.plot_option(argv, "--bms"), "dt bbm")
            self.assertEqual(self.plot_option(argv, "--bin-us"), "7")
            self.assertTrue((results_root / "star-sim-motivation-01" / "summary.log").is_file())
            self.assertFalse(
                (results_root / "star-sim-motivation-01" / "dt" / "post-process.log").exists()
            )

    def test_post_process_and_post_progress_aliases_plot_each_bm(self):
        for option in ("--post-process", "--post-progress"):
            with self.subTest(option=option), tempfile.TemporaryDirectory() as tmp:
                root = Path(tmp)
                results_root = root / "detail-results"
                completed, outputs, _, _ = self.run_cli(
                    root,
                    [
                        "--programs",
                        "star-sim-motivation-01",
                        "--bms",
                        "dt bbm",
                        option,
                        "--bin-us=3",
                        "--results-root",
                        str(results_root),
                    ],
                )
                self.assertEqual(completed.returncode, 0, completed.stderr)
                self.assertEqual(len(outputs), 2)
                calls = self.read_plot_calls(root)
                self.assertEqual([call["tool"] for call in calls], ["detail", "detail"])
                self.assertEqual(
                    {
                        (
                            self.plot_option(call["argv"], "--run-dir"),
                            self.plot_option(call["argv"], "--test-name"),
                            self.plot_option(call["argv"], "--bin-us"),
                        )
                        for call in calls
                    },
                    {
                        (
                            str(results_root / "star-sim-motivation-01" / "dt"),
                            "star-sim-test-04-dt",
                            "3",
                        ),
                        (
                            str(results_root / "star-sim-motivation-01" / "bbm"),
                            "star-sim-test-04-bbm",
                            "3",
                        ),
                    },
                )
                for bm in ("dt", "bbm"):
                    self.assertTrue(
                        (
                            results_root / "star-sim-motivation-01" / bm / "post-process.log"
                        ).is_file()
                    )

    def test_summary_and_detail_can_run_together(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            results_root = root / "both-results"
            completed, _, _, _ = self.run_cli(
                root,
                [
                    "--programs",
                    "star-sim-motivation-01",
                    "--bms",
                    "dt bbm",
                    "--summary",
                    "--post-process",
                    "--results-root",
                    str(results_root),
                ],
            )
            self.assertEqual(completed.returncode, 0, completed.stderr)
            calls = self.read_plot_calls(root)
            self.assertEqual([call["tool"] for call in calls], ["summary", "detail", "detail"])
            self.assertEqual(self.plot_option(calls[0]["argv"], "--bin-us"), "1")

    def test_plot_only_skips_build_and_simulation(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            results_root = root / "plot-only-results"

            def setup_results(current_root):
                self.make_result_fixture(
                    current_root,
                    results_root,
                    "star-sim-motivation-01",
                    ("dt", "bbm"),
                )

            completed, outputs, calls_file, build_marker = self.run_cli(
                root,
                [
                    "--plot-only",
                    "--summary",
                    "--post-process",
                    "--programs",
                    "star-sim-motivation-01",
                    "--bms",
                    "dt bbm",
                    "--results-root",
                    str(results_root),
                ],
                setup_results=setup_results,
            )
            self.assertEqual(completed.returncode, 0, completed.stderr)
            self.assertEqual(outputs, [])
            self.assertFalse(build_marker.exists())
            self.assertFalse(calls_file.exists())
            self.assertEqual(len(self.read_plot_calls(root)), 3)

    def test_post_process_skips_missing_bm_but_fails_when_all_missing(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            results_root = root / "partial-results"

            def setup_partial(current_root):
                self.make_result_fixture(
                    current_root,
                    results_root,
                    "star-sim-motivation-01",
                    ("dt",),
                )

            completed, _, _, _ = self.run_cli(
                root,
                [
                    "--plot-only",
                    "--post-process",
                    "--programs",
                    "star-sim-motivation-01",
                    "--bms",
                    "dt bbm",
                    "--results-root",
                    str(results_root),
                ],
                setup_results=setup_partial,
            )
            self.assertEqual(completed.returncode, 0, completed.stderr)
            calls = self.read_plot_calls(root)
            self.assertEqual([call["tool"] for call in calls], ["detail"])
            self.assertIn("missing result directory", completed.stderr)

        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            results_root = root / "empty-results"

            def setup_empty(current_root):
                (results_root / "star-sim-motivation-01").mkdir(parents=True)

            completed, _, _, _ = self.run_cli(
                root,
                [
                    "--plot-only",
                    "--post-process",
                    "--programs",
                    "star-sim-motivation-01",
                    "--bms",
                    "dt bbm",
                    "--results-root",
                    str(results_root),
                ],
                setup_results=setup_empty,
            )
            self.assertNotEqual(completed.returncode, 0)
            self.assertIn("no results available", completed.stderr)
            self.assertEqual(self.read_plot_calls(root), [])

    def test_plot_flags_validate_values_and_plot_only_requires_selection(self):
        invalid_args = (
            ["--summary=value"],
            ["--post-process=value"],
            ["--post-progress=value"],
            ["--plot-only"],
            ["--summary", "--bin-us", "0"],
            ["--summary", "--bin-us", "-1"],
            ["--summary", "--bin-us", "abc"],
        )
        for args in invalid_args:
            with self.subTest(args=args), tempfile.TemporaryDirectory() as tmp:
                root = Path(tmp)
                completed, outputs, calls, build_marker = self.run_cli(root, args)
                self.assertNotEqual(completed.returncode, 0)
                self.assertFalse(outputs)
                self.assertFalse(build_marker.exists())
                self.assertFalse(calls.exists())
                self.assertEqual(self.read_plot_calls(root), [])

    def test_simulation_failure_prevents_post_processing(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            completed, outputs, _, build_marker = self.run_cli(
                root,
                [
                    "--programs",
                    "star-sim-motivation-01",
                    "--bms",
                    "dt bbm",
                    "--parallel=1",
                    "--summary",
                    "--post-process",
                ],
                MOTIVATION_TEST_FAIL_SIM="dt",
            )
            self.assertNotEqual(completed.returncode, 0)
            self.assertTrue(build_marker.exists())
            self.assertEqual([output.parent.name for output in outputs], ["bbm"])
            self.assertEqual(self.read_plot_calls(root), [])

    def test_cli_supports_both_value_syntaxes_and_space_paths(self):
        cases = (
            (
                "separate",
                [
                    "--programs",
                    "star-sim-motivation-02 star-sim-motivation-03",
                    "--bms",
                    "dt bbm",
                    "--max-parallel",
                    "1",
                    "--topology-yaml",
                    "custom scenario.yaml",
                ],
            ),
            (
                "equals",
                [
                    "--programs=star-sim-motivation-02 star-sim-motivation-03",
                    "--bms=dt bbm",
                    "--max-parallel=1",
                    "--topology-yaml=custom scenario.yaml",
                ],
            ),
        )
        for syntax, args in cases:
            with self.subTest(syntax=syntax), tempfile.TemporaryDirectory() as tmp:
                root = Path(tmp)
                completed, outputs, _, build_marker = self.run_cli(
                    root,
                    args,
                    PROGRAMS="star-sim-motivation-01",
                    BMS="dt",
                    MAX_PARALLEL="invalid-environment-value",
                    TOPOLOGY_YAML="environment scenario.yaml",
                )
                self.assertEqual(completed.returncode, 0, completed.stderr)
                self.assertTrue(build_marker.exists())
                self.assertEqual(len(outputs), 4)
                for output in outputs:
                    parsed = json.loads(output.read_text())
                    self.assertIn(
                        parsed["SimName"].split("-")[-1],
                        {"dt", "bbm"},
                    )
                    self.assertIn(
                        parsed["SimName"].split("-")[-2],
                        {"05", "06"},
                    )
                    self.assertEqual(parsed["TopologyYaml"], "custom scenario.yaml")

    def test_cli_help_does_not_build(self):
        for option in ("-h", "--help"):
            with self.subTest(option=option), tempfile.TemporaryDirectory() as tmp:
                root = Path(tmp)
                completed, outputs, calls, build_marker = self.run_cli(root, [option])
                self.assertEqual(completed.returncode, 0, completed.stderr)
                self.assertIn("--programs", completed.stdout)
                self.assertIn("Maximum concurrent simulations (default: 24)", completed.stdout)
                self.assertFalse(outputs)
                self.assertFalse(build_marker.exists())
                self.assertFalse(calls.exists())

    def test_cli_errors_do_not_build(self):
        invalid_args = (
            ["--unknown"],
            ["--programs="],
            ["--bms", "   "],
            ["--bms", "--max-parallel", "2"],
            ["--max-parallel", "abc"],
            ["--max-parallel=2147483648"],
            ["--programs"],
            ["--programs", ""],
            ["--bms"],
            ["--bms", ""],
            ["--max-parallel"],
            ["--max-parallel", ""],
            ["--max-parallel", "0"],
            ["--max-parallel", "-1"],
            ["--parallel", "0"],
            ["--topology-yaml"],
            ["--topology-yaml", ""],
        )
        for args in invalid_args:
            with self.subTest(args=args), tempfile.TemporaryDirectory() as tmp:
                root = Path(tmp)
                completed, outputs, calls, build_marker = self.run_cli(root, args)
                self.assertNotEqual(completed.returncode, 0)
                self.assertFalse(outputs)
                self.assertFalse(build_marker.exists())
                self.assertFalse(calls.exists())

    def test_cli_validates_all_programs_before_building(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            completed, outputs, calls, build_marker = self.run_cli(
                root,
                [
                    "--programs",
                    "star-sim-motivation-01 unsupported-program",
                    "--bms",
                    "dt",
                ],
            )
            self.assertNotEqual(completed.returncode, 0)
            self.assertIn("unsupported-program", completed.stderr)
            self.assertFalse(outputs)
            self.assertFalse(build_marker.exists())
            self.assertFalse(calls.exists())

    def test_batch_selects_each_default_config(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            outputs = self.run_batch(root)
            self.assertEqual(len(outputs), 4)
            for number, output in enumerate(outputs, 1):
                args = json.loads(output.read_text())
                expected = root / SCENARIOS.relative_to(ROOT) / f"topologyMotivation{number:02d}.yaml"
                self.assertEqual(args["TopologyYaml"], str(expected))
                self.assertEqual(args["bm"], "dt")
                self.assertEqual(args["SelfTest"], "0")
                self.assertEqual(args["SimName"], f"star-sim-test-{number + 3:02d}-dt")

    def test_batch_forwards_override_with_spaces(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            override = str(root / "custom scenario.yaml")
            outputs = self.run_batch(
                root, PROGRAMS="star-sim-motivation-03", TOPOLOGY_YAML=override
            )
            self.assertEqual(len(outputs), 1)
            args = json.loads(outputs[0].read_text())
            self.assertEqual(args["TopologyYaml"], override)


if __name__ == "__main__":
    unittest.main()
