#!/usr/bin/env python3

import csv
import importlib.util
import subprocess
import tempfile
import unittest
from unittest import mock
from pathlib import Path


REPO_ROOT = Path(__file__).resolve().parents[3]
SCRIPT = REPO_ROOT / "examples/hybrid-buffer/tools/scale_single_node_backbone_csv.py"


def load_script_module():
    spec = importlib.util.spec_from_file_location("scale_single_node_backbone_csv", SCRIPT)
    module = importlib.util.module_from_spec(spec)
    assert spec.loader is not None
    spec.loader.exec_module(module)
    return module


def build_row(
    time_us: int,
    total_bytes: int,
    port_index: int = 0,
    port_count: int = 32,
) -> str:
    ports = ["0"] * (port_count)
    ports[port_index] = str(total_bytes)
    return ",".join([str(time_us)] + ports)


class ScaleSingleNodeBackboneCsvTest(unittest.TestCase):
    def test_count_data_rows_prefers_wc_line_count(self):
        module = load_script_module()

        completed = subprocess.CompletedProcess(
            args=["wc", "-l", "/tmp/input.csv"],
            returncode=0,
            stdout="11 /tmp/input.csv\n",
            stderr="",
        )

        with mock.patch.object(module.subprocess, "run", return_value=completed) as mocked_run:
            count = module.count_data_rows(Path("/tmp/input.csv"))

        self.assertEqual(count, 10)
        mocked_run.assert_called_once()

    def test_discover_fixed_bin_candidates_with_sliding_window(self):
        with tempfile.TemporaryDirectory() as tmpdir:
            tmp_path = Path(tmpdir)
            input_csv = tmp_path / "input.csv"
            input_csv.write_text(
                "time_us," + ",".join(f"port{i}_bytes" for i in range(32)) + "\n"
                + build_row(0, 10) + "\n"
                + build_row(10, 20) + "\n"
                + build_row(20, 30) + "\n"
                + build_row(30, 40) + "\n",
                encoding="ascii",
            )

            module = load_script_module()
            rows_per_segment = module.validate_fixed_bin_args(segment_us=20, input_bin_us=10)
            candidates = module.discover_fixed_bin_candidates(
                input_csv=input_csv,
                rows_per_segment=rows_per_segment,
                input_bin_us=10,
                min_total_bytes=45,
            )

            self.assertEqual(
                candidates,
                [
                    {"start_time_us": 10, "end_time_us": 30, "start_row_index": 1, "end_row_index": 3, "total_bytes": 50},
                    {"start_time_us": 20, "end_time_us": 40, "start_row_index": 2, "end_row_index": 4, "total_bytes": 70},
                ],
            )

    def test_rejects_non_divisible_segment_size_for_fixed_bin_mode(self):
        module = load_script_module()
        with self.assertRaisesRegex(ValueError, "segment_us must be divisible by input_bin_us"):
            module.validate_fixed_bin_args(segment_us=25, input_bin_us=10)

    def test_fixed_bin_candidate_discovery_ignores_sparse_input_times(self):
        with tempfile.TemporaryDirectory() as tmpdir:
            tmp_path = Path(tmpdir)
            input_csv = tmp_path / "input.csv"
            input_csv.write_text(
                "time_us," + ",".join(f"port{i}_bytes" for i in range(32)) + "\n"
                + build_row(0, 10) + "\n"
                + build_row(15, 20) + "\n",
                encoding="ascii",
            )

            module = load_script_module()
            rows_per_segment = module.validate_fixed_bin_args(segment_us=20, input_bin_us=10)
            candidates = module.discover_fixed_bin_candidates(
                input_csv=input_csv,
                rows_per_segment=rows_per_segment,
                input_bin_us=10,
                min_total_bytes=1,
            )
            self.assertEqual(
                candidates,
                [
                    {"start_time_us": 0, "end_time_us": 20, "start_row_index": 0, "end_row_index": 2, "total_bytes": 30}
                ],
            )

    def test_sample_fixed_bin_row_blocks_is_reproducible_and_non_overlapping(self):
        module = load_script_module()
        rows_per_segment = module.validate_fixed_bin_args(segment_us=20, input_bin_us=10)

        segments = module.sample_fixed_bin_row_blocks(
            total_rows=12,
            rows_per_segment=rows_per_segment,
            input_bin_us=10,
            num_segments=3,
            seed=7,
        )
        segments_again = module.sample_fixed_bin_row_blocks(
            total_rows=12,
            rows_per_segment=rows_per_segment,
            input_bin_us=10,
            num_segments=3,
            seed=7,
        )

        self.assertEqual(segments, segments_again)
        self.assertEqual(len(segments), 3)
        self.assertLessEqual(segments[0]["end_row_index"], segments[1]["start_row_index"])
        self.assertLessEqual(segments[1]["end_row_index"], segments[2]["start_row_index"])

    def test_group_segments_for_traces_balances_segments_per_trace(self):
        module = load_script_module()
        segments = [
            {"start_row_index": index * 2, "end_row_index": index * 2 + 2}
            for index in range(6)
        ]

        groups = module.group_segments_for_traces(
            segments,
            num_traces=2,
            segments_per_trace=3,
            seed=11,
        )
        groups_again = module.group_segments_for_traces(
            segments,
            num_traces=2,
            segments_per_trace=3,
            seed=11,
        )

        self.assertEqual(groups, groups_again)
        self.assertEqual([len(group) for group in groups], [3, 3])
        assigned = sorted(segment["start_row_index"] for group in groups for segment in group)
        self.assertEqual(assigned, [0, 2, 4, 6, 8, 10])

    def test_group_segments_for_traces_preserves_order_for_single_segment_per_trace(self):
        module = load_script_module()
        segments = [
            {"start_row_index": index * 2, "end_row_index": index * 2 + 2}
            for index in range(3)
        ]

        groups = module.group_segments_for_traces(
            segments,
            num_traces=3,
            segments_per_trace=1,
            seed=11,
        )

        self.assertEqual(groups, [[segment] for segment in segments])

    def test_collect_window_totals_for_selected_range(self):
        with tempfile.TemporaryDirectory() as tmpdir:
            tmp_path = Path(tmpdir)
            input_csv = tmp_path / "input.csv"
            input_csv.write_text(
                "time_us," + ",".join(f"port{i}_bytes" for i in range(32)) + "\n"
                + build_row(0, 100) + "\n"
                + build_row(1, 200) + "\n"
                + build_row(2, 300) + "\n",
                encoding="ascii",
            )

            module = load_script_module()
            totals, base_time_us = module.collect_window_totals(
                input_csv=input_csv,
                scale_window_us=2,
                range_start_us=0,
                range_end_us=2,
                zero_base_time=True,
            )

            self.assertEqual(totals, {0: 300})
            self.assertEqual(base_time_us, 0)

    def test_build_row_totals_index_supports_segment_queries(self):
        with tempfile.TemporaryDirectory() as tmpdir:
            tmp_path = Path(tmpdir)
            input_csv = tmp_path / "input.csv"
            input_csv.write_text(
                "time_us," + ",".join(f"port{i}_bytes" for i in range(32)) + "\n"
                + build_row(10, 5) + "\n"
                + build_row(11, 7) + "\n"
                + build_row(15, 11) + "\n",
                encoding="ascii",
            )

            module = load_script_module()
            index = module.build_row_totals_index(input_csv)

            self.assertEqual(index["times_us"], [10, 11, 15])
            self.assertEqual(index["prefix_total_bytes"], [0, 5, 12, 23])
            self.assertEqual(module.segment_total_bytes(index, 10, 12), 12)
            self.assertEqual(module.segment_total_bytes(index, 12, 16), 11)

    def test_sample_segments_is_reproducible_and_non_overlapping(self):
        with tempfile.TemporaryDirectory() as tmpdir:
            tmp_path = Path(tmpdir)
            input_csv = tmp_path / "input.csv"
            input_csv.write_text(
                "time_us," + ",".join(f"port{i}_bytes" for i in range(32)) + "\n"
                + "".join(build_row(time_us, 1000) + "\n" for time_us in range(20)),
                encoding="ascii",
            )

            module = load_script_module()
            index = module.build_row_totals_index(input_csv)
            segments = module.sample_segments(
                row_index=index,
                num_segments=3,
                segment_us=4,
                min_total_bytes=1,
                seed=7,
            )
            segments_again = module.sample_segments(
                row_index=index,
                num_segments=3,
                segment_us=4,
                min_total_bytes=1,
                seed=7,
            )

            self.assertEqual(segments, segments_again)
            self.assertLessEqual(segments[0]["end_us"], segments[1]["start_us"])
            self.assertLessEqual(segments[1]["end_us"], segments[2]["start_us"])

    def test_zero_bases_output_time_when_requested(self):
        with tempfile.TemporaryDirectory() as tmpdir:
            tmp_path = Path(tmpdir)
            input_csv = tmp_path / "input.csv"
            input_csv.write_text(
                "time_us," + ",".join(f"port{i}_bytes" for i in range(32)) + "\n"
                + build_row(10, 1250) + "\n"
                + build_row(11, 1250) + "\n",
                encoding="ascii",
            )

            module = load_script_module()
            rows = module.scale_rows(
                input_csv=input_csv,
                target_gbps=20.0,
                scale_window_us=2,
                range_start_us=None,
                range_end_us=None,
                zero_base_time=True,
            )

            self.assertEqual([row["time_us"] for row in rows], [0, 1])

    def test_scales_one_window_up_to_target_gbps(self):
        with tempfile.TemporaryDirectory() as tmpdir:
            tmp_path = Path(tmpdir)
            input_csv = tmp_path / "input.csv"
            input_csv.write_text(
                "time_us," + ",".join(f"port{i}_bytes" for i in range(32)) + "\n"
                + build_row(0, 1250) + "\n"
                + build_row(1, 1250) + "\n",
                encoding="ascii",
            )

            module = load_script_module()
            rows = module.scale_rows(
                input_csv=input_csv,
                target_gbps=20.0,
                scale_window_us=2,
                range_start_us=None,
                range_end_us=None,
            )

            self.assertEqual(rows[0]["port0_bytes"], 2500)
            self.assertEqual(rows[1]["port0_bytes"], 2500)

    def test_cli_writes_scaled_output(self):
        with tempfile.TemporaryDirectory() as tmpdir:
            tmp_path = Path(tmpdir)
            input_csv = tmp_path / "input.csv"
            output_csv = tmp_path / "output.csv"
            input_csv.write_text(
                "time_us," + ",".join(f"port{i}_bytes" for i in range(32)) + "\n"
                + build_row(10, 5000) + "\n",
                encoding="ascii",
            )

            subprocess.run(
                [
                    "python3",
                    str(SCRIPT),
                    "--input",
                    str(input_csv),
                    "--output",
                    str(output_csv),
                    "--target-gbps",
                    "80",
                    "--scale-window-us",
                    "1",
                    "--zero-base-time",
                ],
                check=True,
                capture_output=True,
                text=True,
            )

            with output_csv.open(newline="", encoding="ascii") as handle:
                rows = list(csv.DictReader(handle))

            self.assertEqual(rows[0]["time_us"], "0")
            self.assertEqual(rows[0]["port0_bytes"], "10000")

    def test_only_scales_rows_inside_selected_range(self):
        with tempfile.TemporaryDirectory() as tmpdir:
            tmp_path = Path(tmpdir)
            input_csv = tmp_path / "input.csv"
            input_csv.write_text(
                "time_us," + ",".join(f"port{i}_bytes" for i in range(32)) + "\n"
                + build_row(0, 1250) + "\n"
                + build_row(1, 1250) + "\n"
                + build_row(2, 1250) + "\n",
                encoding="ascii",
            )

            module = load_script_module()
            rows = module.scale_rows(
                input_csv=input_csv,
                target_gbps=20.0,
                scale_window_us=2,
                range_start_us=0,
                range_end_us=2,
            )

            self.assertEqual(rows[0]["port0_bytes"], 2500)
            self.assertEqual(rows[1]["port0_bytes"], 2500)
            self.assertEqual(rows[2]["port0_bytes"], 1250)

    def test_rejects_invalid_range(self):
        module = load_script_module()
        with self.assertRaisesRegex(ValueError, "range_end_us must be greater"):
            module.validate_args(
                target_gbps=30.0,
                scale_window_us=100,
                range_start_us=1000,
                range_end_us=1000,
            )

    def test_rejects_malformed_row(self):
        with tempfile.TemporaryDirectory() as tmpdir:
            tmp_path = Path(tmpdir)
            input_csv = tmp_path / "bad.csv"
            input_csv.write_text(
                "time_us," + ",".join(f"port{i}_bytes" for i in range(32)) + "\n"
                + build_row(0, 1250) + "\n"
                + "1,100,200\n",
                encoding="ascii",
            )

            module = load_script_module()

            with self.assertRaisesRegex(ValueError, "Malformed row"):
                module.load_rows(input_csv)

    def test_write_sampled_segments_creates_zero_based_files(self):
        with tempfile.TemporaryDirectory() as tmpdir:
            tmp_path = Path(tmpdir)
            input_csv = tmp_path / "input.csv"
            output_dir = tmp_path / "traces"
            input_csv.write_text(
                "time_us," + ",".join(f"port{i}_bytes" for i in range(32)) + "\n"
                + "".join(build_row(100 + time_us, 2000) + "\n" for time_us in range(12)),
                encoding="ascii",
            )

            module = load_script_module()
            segments = [{"start_us": 101, "end_us": 105}, {"start_us": 106, "end_us": 110}]

            paths = module.write_sampled_segments(
                input_csv=input_csv,
                segments=segments,
                output_dir=output_dir,
                target_gbps=16.0,
                scale_window_us=4,
                zero_base_time=True,
            )

            self.assertEqual(len(paths), 2)
            with paths[0].open(newline="", encoding="ascii") as handle:
                trace_rows = list(csv.DictReader(handle))
            self.assertEqual(trace_rows[0]["time_us"], "0")
            self.assertEqual(trace_rows[-1]["time_us"], "3")

    def test_sampled_trace_excludes_and_zeroes_self_traffic(self):
        with tempfile.TemporaryDirectory() as tmpdir:
            tmp_path = Path(tmpdir)
            input_csv = tmp_path / "input.csv"
            output_dir = tmp_path / "traces"
            input_csv.write_text(
                "time_us,port0_bytes,port1_bytes,port2_bytes,port3_bytes\n"
                "0,900,0,500,0\n",
                encoding="ascii",
            )

            module = load_script_module()
            paths = module.write_sampled_segments(
                input_csv=input_csv,
                segments=[{"start_us": 0, "end_us": 1}],
                output_dir=output_dir,
                target_gbps=8.0,
                scale_window_us=1,
                zero_base_time=True,
                port_count=4,
            )

            with paths[0].open(newline="", encoding="ascii") as handle:
                row = next(csv.DictReader(handle))
            self.assertEqual(row["port0_bytes"], "0")
            self.assertEqual(row["port2_bytes"], "1000")
            self.assertEqual(
                sum(int(row[f"port{port}_bytes"]) for port in range(4)),
                1000,
            )

    def test_cli_sample_segments_supports_configurable_port_count(self):
        with tempfile.TemporaryDirectory() as tmpdir:
            tmp_path = Path(tmpdir)
            input_csv = tmp_path / "input-48.csv"
            output_dir = tmp_path / "traces"
            input_csv.write_text(
                "time_us," + ",".join(f"port{i}_bytes" for i in range(48)) + "\n"
                + "".join(
                    build_row(time_us, 2000, port_count=48) + "\n" for time_us in range(12)
                ),
                encoding="ascii",
            )

            subprocess.run(
                [
                    "python3",
                    str(SCRIPT),
                    "--sample-segments",
                    "--input",
                    str(input_csv),
                    "--output-dir",
                    str(output_dir),
                    "--num-segments",
                    "2",
                    "--segment-us",
                    "4",
                    "--input-bin-us",
                    "1",
                    "--target-gbps",
                    "16",
                    "--port-count",
                    "48",
                    "--scale-window-us",
                    "4",
                    "--min-total-bytes",
                    "1",
                    "--seed",
                    "11",
                ],
                check=True,
                capture_output=True,
                text=True,
            )

            files = sorted(output_dir.glob("trace-*.csv"))
            self.assertEqual(len(files), 2)
            with files[0].open(newline="", encoding="ascii") as handle:
                reader = csv.DictReader(handle)
                rows = list(reader)
            self.assertEqual(len(reader.fieldnames), 49)
            self.assertEqual(reader.fieldnames[-1], "port47_bytes")
            self.assertEqual(rows[0]["time_us"], "0")

    def test_rejects_segments_below_min_total_bytes(self):
        with tempfile.TemporaryDirectory() as tmpdir:
            tmp_path = Path(tmpdir)
            input_csv = tmp_path / "input.csv"
            input_csv.write_text(
                "time_us," + ",".join(f"port{i}_bytes" for i in range(32)) + "\n"
                + "".join(build_row(time_us, 1) + "\n" for time_us in range(10)),
                encoding="ascii",
            )

            module = load_script_module()
            index = module.build_row_totals_index(input_csv)

            with self.assertRaisesRegex(ValueError, "Unable to sample"):
                module.sample_segments(
                    row_index=index,
                    num_segments=2,
                    segment_us=4,
                    min_total_bytes=10_000,
                    seed=3,
                )

    def test_cli_sample_segments_mode_writes_requested_number_of_files(self):
        with tempfile.TemporaryDirectory() as tmpdir:
            tmp_path = Path(tmpdir)
            input_csv = tmp_path / "input.csv"
            output_dir = tmp_path / "traces"
            input_csv.write_text(
                "time_us," + ",".join(f"port{i}_bytes" for i in range(32)) + "\n"
                + "".join(build_row(time_us, 2000) + "\n" for time_us in range(30)),
                encoding="ascii",
            )

            subprocess.run(
                [
                    "python3",
                    str(SCRIPT),
                    "--sample-segments",
                    "--input",
                    str(input_csv),
                    "--output-dir",
                    str(output_dir),
                    "--num-segments",
                    "4",
                    "--segment-us",
                    "4",
                    "--target-gbps",
                    "16",
                    "--scale-window-us",
                    "4",
                    "--min-total-bytes",
                    "1",
                    "--seed",
                    "11",
                ],
                check=True,
                capture_output=True,
                text=True,
            )

            files = sorted(path.name for path in output_dir.glob("trace-*.csv"))
            self.assertEqual(files, ["trace-00.csv", "trace-01.csv", "trace-02.csv", "trace-03.csv"])

    def test_cli_fixed_bin_fast_path_writes_requested_number_of_files(self):
        with tempfile.TemporaryDirectory() as tmpdir:
            tmp_path = Path(tmpdir)
            input_csv = tmp_path / "input.csv"
            output_dir = tmp_path / "traces-fast"
            input_csv.write_text(
                "time_us," + ",".join(f"port{i}_bytes" for i in range(32)) + "\n"
                + "".join(build_row(time_us * 10, 2000) + "\n" for time_us in range(30)),
                encoding="ascii",
            )

            subprocess.run(
                [
                    "python3",
                    str(SCRIPT),
                    "--sample-segments",
                    "--input",
                    str(input_csv),
                    "--output-dir",
                    str(output_dir),
                    "--num-segments",
                    "4",
                    "--segment-us",
                    "40",
                    "--input-bin-us",
                    "10",
                    "--target-gbps",
                    "16",
                    "--scale-window-us",
                    "40",
                    "--min-total-bytes",
                    "1",
                    "--seed",
                    "11",
                ],
                check=True,
                capture_output=True,
                text=True,
            )

            files = sorted(path.name for path in output_dir.glob("trace-*.csv"))
            self.assertEqual(files, ["trace-00.csv", "trace-01.csv", "trace-02.csv", "trace-03.csv"])

    def test_cli_fixed_bin_fast_path_concatenates_segments_per_trace(self):
        with tempfile.TemporaryDirectory() as tmpdir:
            tmp_path = Path(tmpdir)
            input_csv = tmp_path / "input.csv"
            output_dir = tmp_path / "traces-concat"
            input_csv.write_text(
                "time_us," + ",".join(f"port{i}_bytes" for i in range(32)) + "\n"
                + "".join(build_row(time_us * 10, 2000) + "\n" for time_us in range(12)),
                encoding="ascii",
            )

            subprocess.run(
                [
                    "python3",
                    str(SCRIPT),
                    "--sample-segments",
                    "--input",
                    str(input_csv),
                    "--output-dir",
                    str(output_dir),
                    "--num-segments",
                    "2",
                    "--segments-per-trace",
                    "3",
                    "--segment-us",
                    "20",
                    "--input-bin-us",
                    "10",
                    "--target-gbps",
                    "16",
                    "--scale-window-us",
                    "20",
                    "--min-total-bytes",
                    "1",
                    "--seed",
                    "11",
                ],
                check=True,
                capture_output=True,
                text=True,
            )

            files = sorted(output_dir.glob("trace-*.csv"))
            self.assertEqual([path.name for path in files], ["trace-00.csv", "trace-01.csv"])
            for path in files:
                with path.open(newline="", encoding="ascii") as handle:
                    rows = list(csv.DictReader(handle))
                self.assertEqual([row["time_us"] for row in rows], ["0", "10", "20", "30", "40", "50"])

    def test_cli_fixed_bin_fast_path_accepts_sparse_input_times(self):
        with tempfile.TemporaryDirectory() as tmpdir:
            tmp_path = Path(tmpdir)
            input_csv = tmp_path / "input.csv"
            output_dir = tmp_path / "traces-fast-sparse"
            input_csv.write_text(
                "time_us," + ",".join(f"port{i}_bytes" for i in range(32)) + "\n"
                + build_row(100, 2000) + "\n"
                + build_row(250, 2000) + "\n"
                + build_row(900, 2000) + "\n"
                + build_row(901, 2000) + "\n"
                + build_row(5000, 2000) + "\n"
                + build_row(9000, 2000) + "\n",
                encoding="ascii",
            )

            subprocess.run(
                [
                    "python3",
                    str(SCRIPT),
                    "--sample-segments",
                    "--input",
                    str(input_csv),
                    "--output-dir",
                    str(output_dir),
                    "--num-segments",
                    "2",
                    "--segment-us",
                    "20",
                    "--input-bin-us",
                    "10",
                    "--target-gbps",
                    "16",
                    "--scale-window-us",
                    "20",
                    "--min-total-bytes",
                    "1",
                    "--seed",
                    "11",
                ],
                check=True,
                capture_output=True,
                text=True,
            )

            files = sorted(path.name for path in output_dir.glob("trace-*.csv"))
            self.assertEqual(files, ["trace-00.csv", "trace-01.csv"])

    def test_cli_fixed_bin_fast_path_reports_progress(self):
        with tempfile.TemporaryDirectory() as tmpdir:
            tmp_path = Path(tmpdir)
            input_csv = tmp_path / "input.csv"
            output_dir = tmp_path / "traces-progress"
            input_csv.write_text(
                "time_us," + ",".join(f"port{i}_bytes" for i in range(32)) + "\n"
                + "".join(build_row(time_us * 10, 2000) + "\n" for time_us in range(12)),
                encoding="ascii",
            )

            result = subprocess.run(
                [
                    "python3",
                    str(SCRIPT),
                    "--sample-segments",
                    "--input",
                    str(input_csv),
                    "--output-dir",
                    str(output_dir),
                    "--num-segments",
                    "2",
                    "--segment-us",
                    "20",
                    "--input-bin-us",
                    "10",
                    "--target-gbps",
                    "16",
                    "--scale-window-us",
                    "20",
                    "--min-total-bytes",
                    "1",
                    "--seed",
                    "11",
                    "--progress",
                    "--progress-every-rows",
                    "2",
                ],
                check=True,
                capture_output=True,
                text=True,
            )

            self.assertIn("counting rows", result.stderr)
            self.assertIn("extracting segments", result.stderr)
            self.assertIn("stage progress", result.stderr)

    def test_extract_fixed_bin_segments_prefers_single_awk_pass(self):
        with tempfile.TemporaryDirectory() as tmpdir:
            tmp_path = Path(tmpdir)
            input_csv = tmp_path / "input.csv"
            output_dir = tmp_path / "segments"
            input_csv.write_text(
                "time_us," + ",".join(f"port{i}_bytes" for i in range(32)) + "\n"
                + "".join(build_row(time_us * 10, 1000) + "\n" for time_us in range(8)),
                encoding="ascii",
            )

            module = load_script_module()
            segments = [
                {"start_time_us": 0, "end_time_us": 20, "start_row_index": 0, "end_row_index": 2},
                {"start_time_us": 40, "end_time_us": 60, "start_row_index": 4, "end_row_index": 6},
            ]

            paths = module.extract_fixed_bin_segments_with_awk(
                input_csv=input_csv,
                segments=segments,
                output_dir=output_dir,
                input_bin_us=10,
                progress=False,
                progress_every_rows=100,
            )

            self.assertEqual([path.name for path in paths], ["segment-00.csv", "segment-01.csv"])
            with paths[0].open(newline="", encoding="ascii") as handle:
                rows = list(csv.DictReader(handle))
            self.assertEqual([row["time_us"] for row in rows], ["0", "10"])


if __name__ == "__main__":
    unittest.main()
