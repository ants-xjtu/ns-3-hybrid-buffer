#!/usr/bin/env python3

import csv
import contextlib
import importlib.util
import io
import sys
import tempfile
import unittest
from pathlib import Path
from unittest import mock


REPO_ROOT = Path(__file__).resolve().parents[3]
SCRIPT = REPO_ROOT / "examples/hybrid-buffer/tools/batch_sample_single_node_backbone_segments.py"


def load_script_module():
    spec = importlib.util.spec_from_file_location("batch_sample_single_node_backbone_segments", SCRIPT)
    module = importlib.util.module_from_spec(spec)
    assert spec.loader is not None
    spec.loader.exec_module(module)
    return module


class BatchSampleSingleNodeBackboneSegmentsTest(unittest.TestCase):
    def test_destination_key_cli_has_exact_four_choices(self):
        module = load_script_module()
        self.assertEqual(
            module.DESTINATION_KEY_CHOICES,
            ("ip", "prefix", "pure-ecmp", "prefix-ecmp"),
        )
        for destination_key in module.DESTINATION_KEY_CHOICES:
            with self.subTest(destination_key=destination_key):
                argv = [
                    "batch_sample_single_node_backbone_segments.py",
                    "--destination-key",
                    destination_key,
                ]
                with mock.patch.object(module.sys, "argv", argv):
                    self.assertEqual(module.parse_args().destination_key, destination_key)

    def test_infer_input_path_from_packet_conversion_parameters(self):
        module = load_script_module()
        args = module.argparse.Namespace(
            input=None,
            packet_input=Path("/tmp/captures/trace.packet.csv"),
            input_bin_us=400,
            port_count=64,
            destination_key="prefix-ecmp",
            ecmp_width=8,
            hash_time_slice_us=100,
        )

        self.assertEqual(
            module.infer_input_path(args),
            Path(
                "/tmp/captures/"
                "trace.single-node-backbone-400us-64port-prefix-ecmp-8way-"
                "timeslice-100us.csv"
            ),
        )

    def test_explicit_input_overrides_inferred_path(self):
        module = load_script_module()
        explicit_input = Path("/tmp/custom.csv")
        args = module.argparse.Namespace(
            input=explicit_input,
            packet_input=Path("/tmp/captures/trace.packet.csv"),
            input_bin_us=400,
            port_count=64,
            destination_key="pure-ecmp",
            ecmp_width=8,
            hash_time_slice_us=100,
        )

        self.assertEqual(module.infer_input_path(args), explicit_input)

    def test_infer_input_path_uses_legacy_default_without_packet_input(self):
        module = load_script_module()
        args = module.argparse.Namespace(input=None, packet_input=None)

        self.assertEqual(module.infer_input_path(args), module.DEFAULT_INPUT)

    def test_empty_input_argument_is_treated_as_omitted(self):
        module = load_script_module()

        self.assertIsNone(module.optional_path(""))

    def test_build_output_dir_uses_results_root_bandwidth_and_total_duration(self):
        module = load_script_module()
        output_dir = module.build_output_dir(Path("/tmp/results"), 100.0, 50.0, 1000)
        self.assertEqual(output_dir, Path("/tmp/results/100G-10us-1ms/ip/50%"))
        output_dir = module.build_output_dir(Path("/tmp/results"), 100.0, 50.0, 1000, 10, 100)
        self.assertEqual(output_dir, Path("/tmp/results/100G-100us-10ms/ip/50%"))
        output_dir = module.build_output_dir(Path("/tmp/results"), 100.0, 50.0, 1000, 1, 1000)
        self.assertEqual(output_dir, Path("/tmp/results/100G-1000us-1ms/ip/50%"))

    def test_all_loads_share_destination_key_subdirectory(self):
        module = load_script_module()
        results_root = Path("/tmp/results")

        pure_ecmp = [
            module.build_output_dir(
                results_root,
                100.0,
                load,
                1000,
                destination_key="pure-ecmp",
            )
            for load in (20.0, 90.0)
        ]
        prefix_ecmp = module.build_output_dir(
            results_root,
            100.0,
            50.0,
            1000,
            destination_key="prefix-ecmp",
            ecmp_width=16,
        )

        self.assertTrue(all(path.parent == results_root / "100G-10us-1ms" / "pure-ecmp" for path in pure_ecmp))
        self.assertEqual(prefix_ecmp.parent, results_root / "100G-10us-1ms" / "prefix-ecmp-16way")

    def test_build_command_matches_scale_script_interface(self):
        module = load_script_module()
        with tempfile.TemporaryDirectory() as tmpdir:
            tmp_path = Path(tmpdir)
            input_csv = tmp_path / "input.csv"
            input_csv.write_text("time_us," + ",".join(f"port{i}_bytes" for i in range(32)) + "\n",
                                 encoding="ascii")

            args = module.argparse.Namespace(
                input=input_csv,
                results_root=tmp_path / "results",
                link_gbps=100.0,
                start_load_percent=20.0,
                end_load_percent=90.0,
                step_load_percent=10.0,
                start_gbps=None,
                end_gbps=None,
                step_gbps=None,
                num_segments=32,
                segments_per_trace=10,
                segment_us=1000,
                input_bin_us=10,
                scale_window_us=1000,
                min_total_bytes=1,
                seed=11,
                port_count=32,
                progress=True,
                dry_run=False,
            )

            cmd = module.build_command(args, module.LoadTarget(load_percent=60.0, target_gbps=60.0))

            self.assertEqual(cmd[0], module.sys.executable)
            self.assertEqual(cmd[1], str(module.SCALE_SCRIPT))
            self.assertIn("--sample-segments", cmd)
            self.assertIn("--progress", cmd)
            self.assertIn(str(tmp_path / "results/100G-10us-10ms/ip/60%"), cmd)
            self.assertIn("--segments-per-trace", cmd)
            self.assertIn("10", cmd)
            self.assertIn("--target-gbps", cmd)
            self.assertIn("60", cmd)


    def test_source_destination_mode_reuses_segments_and_scales_each_source(self):
        with tempfile.TemporaryDirectory() as tmpdir:
            tmp_path = Path(tmpdir)
            input_csv = tmp_path / "input.csv"
            packet_csv = tmp_path / "packets.csv"
            results_root = tmp_path / "results"
            input_csv.write_text(
                "time_us,port0_bytes,port1_bytes,port2_bytes,port3_bytes\n"
                + "".join(f"{time_us * 10},150,0,0,0\n" for time_us in range(4)),
                encoding="ascii",
            )

            module = load_script_module()
            packet_converter = module._load_packet_converter_module()

            def ip_for_port(port: int, start: int) -> str:
                candidate = start
                while True:
                    address = f"10.0.{candidate // 250}.{candidate % 250 + 1}"
                    if packet_converter.hash_to_port(address, 4, "ip") == port:
                        return address
                    candidate += 1

            source0 = ip_for_port(0, 1)
            destination1 = ip_for_port(1, 300)
            source2 = ip_for_port(2, 600)
            destination3 = ip_for_port(3, 900)
            packet_csv.write_text(
                "packet_size,time,sip,dip,sport,dport\n"
                + "".join(
                    f"100,1.0000{time_us * 10 + 1:02d},{source0},{destination1},1000,2000\n"
                    f"50,1.0000{time_us * 10 + 1:02d},{source2},{destination3},3000,4000\n"
                    for time_us in range(4)
                ),
                encoding="ascii",
            )
            args = module.argparse.Namespace(
                input=input_csv,
                packet_input=packet_csv,
                traffic_mode="source-destination",
                destination_key="ip",
                ecmp_width=8,
                results_root=results_root,
                link_gbps=0.008,
                num_segments=4,
                segments_per_trace=1,
                segment_us=20,
                input_bin_us=10,
                scale_window_us=20,
                seed=11,
                progress=False,
                port_count=4,
            )

            target = module.LoadTarget(load_percent=50.0, target_gbps=0.004)
            module.run_shared_extract_pipeline(args, [target])

            output_dir = module.build_output_dir(
                results_root,
                args.link_gbps,
                target.load_percent,
                args.segment_us,
                args.segments_per_trace,
                args.input_bin_us,
                args.traffic_mode,
                args.destination_key,
            )
            self.assertEqual(output_dir.parent.name, "ip")
            self.assertEqual(output_dir.name, "50%")
            traces = sorted(output_dir.glob("trace-*.csv"))
            self.assertEqual(len(traces), 4)

            totals = []
            time_axes = []
            for trace in traces:
                with trace.open(newline="", encoding="ascii") as handle:
                    rows = list(csv.DictReader(handle))
                time_axes.append([row["time_us"] for row in rows])
                totals.append(
                    sum(
                        int(row[f"port{port}_bytes"])
                        for row in rows
                        for port in range(4)
                    )
                )

            self.assertTrue(all(axis == ["0", "10"] for axis in time_axes))
            self.assertEqual(totals[0], 10)
            self.assertEqual(totals[2], 10)
            self.assertEqual(totals[1], 0)
            self.assertEqual(totals[3], 0)

    def test_terminal_load_progress_only_reports_done(self):
        module = load_script_module()
        terminal = io.StringIO()
        detail_log = io.StringIO()
        target = module.LoadTarget(load_percent=20.0, target_gbps=8.0)
        output_dir = Path("/tmp/results/20%")

        for status in ("start", "planned", "failed", "done"):
            module._emit_load_progress(
                terminal,
                detail_log,
                1,
                1,
                target,
                status,
                output_dir,
            )

        terminal_lines = terminal.getvalue().splitlines()
        self.assertEqual(len(terminal_lines), 1)
        self.assertIn("status=done", terminal_lines[0])
        self.assertNotIn("status=start", terminal.getvalue())
        for status in ("start", "planned", "failed", "done"):
            self.assertIn(f"status={status}", detail_log.getvalue())

    def test_main_keeps_terminal_concise_and_writes_detailed_log(self):
        module = load_script_module()
        with tempfile.TemporaryDirectory() as tmpdir:
            tmp_path = Path(tmpdir)
            input_csv = tmp_path / "input.csv"
            results_root = tmp_path / "results"
            input_csv.write_text(
                "time_us,port0_bytes,port1_bytes\n",
                encoding="ascii",
            )
            argv = [
                "batch_sample_single_node_backbone_segments.py",
                "--input",
                str(input_csv),
                "--results-root",
                str(results_root),
                "--destination-key",
                "prefix-ecmp",
                "--ecmp-width",
                "2",
                "--port-count",
                "2",
                "--num-segments",
                "2",
                "--start-load-percent",
                "20",
                "--end-load-percent",
                "30",
                "--step-load-percent",
                "10",
                "--dry-run",
            ]
            terminal_stdout = io.StringIO()
            terminal_stderr = io.StringIO()

            with (
                mock.patch.object(module.sys, "argv", argv),
                contextlib.redirect_stdout(terminal_stdout),
                contextlib.redirect_stderr(terminal_stderr),
            ):
                status = module.main()

            self.assertEqual(status, 0)
            self.assertEqual(terminal_stderr.getvalue(), "")
            terminal_lines = terminal_stdout.getvalue().splitlines()
            self.assertEqual(len(terminal_lines), 2)
            self.assertTrue(all(line.startswith("[io]") for line in terminal_lines))
            self.assertIn(f"[io] read={input_csv}", terminal_lines)
            self.assertNotIn("[load]", terminal_stdout.getvalue())
            self.assertNotIn("[command]", terminal_stdout.getvalue())
            self.assertNotIn(str(module.SCALE_SCRIPT), terminal_stdout.getvalue())

            detail_log = results_root / "100G-10us-1ms" / "prefix-ecmp-2way" / module.DETAIL_LOG_NAME
            self.assertTrue(detail_log.is_file())
            log_text = detail_log.read_text(encoding="utf-8")
            self.assertIn(f"[io] read={input_csv}", log_text)
            self.assertIn("[command]", log_text)
            self.assertIn(str(module.SCALE_SCRIPT), log_text)
            self.assertIn("status=planned load=20%", log_text)
            self.assertIn("status=planned load=30%", log_text)

    def test_time_slice_configuration_isolated_in_output_name(self):
        module = load_script_module()

        self.assertEqual(
            module.build_output_dir(
                Path("/tmp/results"),
                100.0,
                50.0,
                400,
                1,
                400,
                "source-destination",
                "ip",
                100,
            ),
            Path(
                "/tmp/results/100G-400us-400us/"
                "ip-timeslice-100us/50%"
            ),
        )


if __name__ == "__main__":
    unittest.main()
