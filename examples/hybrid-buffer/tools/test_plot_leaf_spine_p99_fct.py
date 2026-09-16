#!/usr/bin/env python3

import csv
import importlib.util
import tempfile
import unittest
from pathlib import Path


REPO_ROOT = Path(__file__).resolve().parents[3]
SCRIPT = REPO_ROOT / "examples/hybrid-buffer/tools/plot_leaf_spine_p99_fct.py"


def load_script_module():
    spec = importlib.util.spec_from_file_location("plot_leaf_spine_p99_fct", SCRIPT)
    module = importlib.util.module_from_spec(spec)
    assert spec.loader is not None
    spec.loader.exec_module(module)
    return module


class PlotLeafSpineP99FctTest(unittest.TestCase):
    def test_percentile_lower_uses_floor_rank(self):
        module = load_script_module()

        self.assertEqual(module.percentile_lower([10, 20, 30, 40, 50], 0.99), 40)

    def write_fct_csv(self, path: Path, values: list[int]) -> None:
        path.parent.mkdir(parents=True, exist_ok=True)
        with path.open("w", newline="", encoding="ascii") as handle:
            writer = csv.DictWriter(
                handle,
                fieldnames=[
                    "completion_time_ns",
                    "start_time_ns",
                    "src_ip",
                    "dst_ip",
                    "src_port",
                    "dst_port",
                    "pg",
                    "size_bytes",
                    "fct_ns",
                ],
            )
            writer.writeheader()
            for index, fct_ns in enumerate(values):
                writer.writerow(
                    {
                        "completion_time_ns": str(1_000 + fct_ns + index),
                        "start_time_ns": str(1_000 + index),
                        "src_ip": "10.0.0.1",
                        "dst_ip": "10.0.0.2",
                        "src_port": str(1000 + index),
                        "dst_port": "2000",
                        "pg": "3",
                        "size_bytes": "4096",
                        "fct_ns": str(fct_ns),
                    }
                )

    def write_legacy_cct_csv(self, path: Path, values: list[int]) -> None:
        path.parent.mkdir(parents=True, exist_ok=True)
        with path.open("w", newline="", encoding="ascii") as handle:
            writer = csv.DictWriter(
                handle,
                fieldnames=[
                    "round",
                    "group_id",
                    "start_time_ns",
                    "completion_time_ns",
                    "jct_ns",
                    "workload_type",
                ],
            )
            writer.writeheader()
            for index, cct_ns in enumerate(values):
                writer.writerow(
                    {
                        "round": "1",
                        "group_id": str(index),
                        "start_time_ns": "0",
                        "completion_time_ns": str(cct_ns),
                        "jct_ns": str(cct_ns),
                        "workload_type": "AllToAllV",
                    }
                )

    def write_cct_csv(self, path: Path, values: list[int]) -> None:
        path.parent.mkdir(parents=True, exist_ok=True)
        with path.open("w", newline="", encoding="ascii") as handle:
            writer = csv.DictWriter(
                handle,
                fieldnames=[
                    "round",
                    "group_id",
                    "start_time_ns",
                    "completion_time_ns",
                    "cct_ns",
                    "workload_type",
                ],
            )
            writer.writeheader()
            for index, cct_ns in enumerate(values):
                writer.writerow(
                    {
                        "round": "1",
                        "group_id": str(index),
                        "start_time_ns": "0",
                        "completion_time_ns": str(cct_ns),
                        "cct_ns": str(cct_ns),
                        "workload_type": "AllToAllV",
                    }
                )

    def write_run(
        self,
        root: Path,
        scenario: str,
        rx_size_mb: int,
        bm: str,
        fct_values: list[int],
        cct_values: list[int],
        prefix: Path | None = None,
    ) -> None:
        sim_name = f"{scenario}-rx{rx_size_mb}mb-{bm}"
        base_dir = root if prefix is None else root / prefix
        run_dir = base_dir / f"{scenario}-rx{rx_size_mb}mb" / bm
        self.write_legacy_cct_csv(run_dir / f"ai-jct-{sim_name}.csv", cct_values)
        self.write_fct_csv(run_dir / "rdma" / f"rdma-fct-{sim_name}.csv", fct_values)

    def test_discover_sweep_traces_filters_rx_range(self):
        module = load_script_module()
        with tempfile.TemporaryDirectory() as tmpdir:
            root = Path(tmpdir)
            self.write_run(root, "alltoallv-g8-skew08", 4, "bbm", [10, 20], [100, 200])
            self.write_run(root, "alltoallv-g8-skew08", 128, "themis", [30, 40], [300, 400])

            traces = module.discover_sweep_traces(root, min_rx_mb=2, max_rx_mb=64)

            self.assertEqual(len(traces), 1)
            self.assertEqual(traces[0].scenario, "alltoallv-g8-skew08")
            self.assertEqual(traces[0].rx_size_mb, 4)
            self.assertEqual(traces[0].bm, "bbm")

    def test_discover_sweep_traces_filters_bms(self):
        module = load_script_module()
        with tempfile.TemporaryDirectory() as tmpdir:
            root = Path(tmpdir)
            self.write_run(root, "alltoallv-g8-skew08", 8, "dt-sram-dt-2", [10], [100])
            self.write_run(root, "alltoallv-g8-skew08", 8, "bbm-dt-2", [20], [200])
            self.write_run(root, "alltoallv-g8-skew08", 8, "themis-dt-2", [30], [300])

            traces = module.discover_sweep_traces(
                root,
                min_rx_mb=2,
                max_rx_mb=64,
                bms=["dt-sram", "bbm"],
            )

            self.assertEqual([trace.bm for trace in traces], ["bbm-dt-2", "dt-sram-dt-2"])

    def test_bbm_is_first_in_plot_order(self):
        module = load_script_module()

        self.assertEqual(module.BM_ORDER[0], "bbm")
        self.assertEqual(
            sorted(["themis", "dt", "bbm", "occamy"], key=module.bm_sort_key),
            ["bbm", "dt", "occamy", "themis"],
        )

    def test_canonical_cct_trace_takes_precedence_over_legacy_trace(self):
        module = load_script_module()
        with tempfile.TemporaryDirectory() as tmpdir:
            root = Path(tmpdir)
            scenario = "alltoallv-g8-skew08"
            sim_name = f"{scenario}-rx8mb-bbm"
            run_dir = root / f"{scenario}-rx8mb" / "bbm"
            self.write_legacy_cct_csv(run_dir / f"ai-jct-{sim_name}.csv", [100])
            self.write_cct_csv(run_dir / f"ai-cct-{sim_name}.csv", [200])
            self.write_fct_csv(run_dir / "rdma" / f"rdma-fct-{sim_name}.csv", [10])

            traces = module.discover_sweep_traces(root, min_rx_mb=2, max_rx_mb=64)
            rows = module.summarize_sweep_traces(traces)

            self.assertEqual(len(traces), 1)
            self.assertEqual(traces[0].cct_path.name, f"ai-cct-{sim_name}.csv")
            self.assertEqual(rows[0]["avg_cct_ns"], 200.0)

    def test_parse_args_accepts_repeated_and_comma_separated_bms(self):
        module = load_script_module()

        args = module.parse_args([
            "results-dir",
            "--bm",
            "dt,bbm",
            "--bm",
            "OCCAMY",
        ])

        self.assertEqual(args.bm, ["dt", "bbm", "occamy"])

    def test_parse_args_accepts_exact_message_size_list(self):
        module = load_script_module()

        args = module.parse_args([
            "results-dir",
            "--message-size-mb",
            "512,128",
            "--message-size-mb",
            "256 128",
        ])

        self.assertEqual(args.message_size_mb, [128, 256, 512])

    def test_discover_sweep_traces_exact_sizes_override_range(self):
        module = load_script_module()
        with tempfile.TemporaryDirectory() as tmpdir:
            root = Path(tmpdir)
            for message_size_mb in (4, 128, 256, 512):
                self.write_run(
                    root,
                    "alltoallv-g8-skew08",
                    message_size_mb,
                    "bbm",
                    [message_size_mb],
                    [message_size_mb * 10],
                )

            traces = module.discover_sweep_traces(
                root,
                min_rx_mb=2,
                max_rx_mb=64,
                message_sizes_mb=[128, 512],
            )

            self.assertEqual([trace.rx_size_mb for trace in traces], [128, 512])

    def test_parse_args_enables_bar_chart(self):
        module = load_script_module()

        self.assertFalse(module.parse_args(["results-dir"]).bar_chart)
        self.assertTrue(module.parse_args(["results-dir", "--bar-chart"]).bar_chart)

    def test_themis_sweep_cases_and_fixed_out_groups_match_backbone(self):
        module = load_script_module()

        self.assertEqual(len(module.THEMIS_SWEEP_CASE_ORDER), 16)
        self.assertEqual(
            module.THEMIS_SWEEP_CASE_ORDER,
            (
                "themis-sbm-o16-i1",
                "themis-sbm-o16-i0p5",
                "themis-sbm-o16-i0p25",
                "themis-sbm-o16-i0p125",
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
            ),
        )
        self.assertEqual(
            module.THEMIS_SWEEP_GROUPS,
            {
                "fixed-out-o16": (
                    "themis-sbm-o16-i1",
                    "themis-sbm-o16-i0p5",
                    "themis-sbm-o16-i0p25",
                    "themis-sbm-o16-i0p125",
                ),
                "fixed-out-o8": (
                    "themis-sbm-o8-i1",
                    "themis-sbm-o8-i0p5",
                    "themis-sbm-o8-i0p25",
                    "themis-sbm-o8-i0p125",
                ),
                "fixed-out-o4": (
                    "themis-sbm-o4-i1",
                    "themis-sbm-o4-i0p5",
                    "themis-sbm-o4-i0p25",
                    "themis-sbm-o4-i0p125",
                ),
                "fixed-out-o2": (
                    "themis-sbm-o2-i1",
                    "themis-sbm-o2-i0p5",
                    "themis-sbm-o2-i0p25",
                    "themis-sbm-o2-i0p125",
                ),
            },
        )

    def test_themis_sweep_profile_suffixes_use_base_case_for_sort_and_filter(self):
        module = load_script_module()

        labels = [
            "themis-sbm-o4-i0p5-tc7",
            "themis-sbm-o8-i0p5-dt-2",
            "themis-sbm-o4-i0p5-dt-2",
            "themis-sbm-o8-i0p5-tc7",
            "themis-sbm-o8-i0p5",
        ]
        self.assertEqual(
            sorted(labels, key=module.bm_sort_key),
            [
                "themis-sbm-o8-i0p5",
                "themis-sbm-o8-i0p5-dt-2",
                "themis-sbm-o8-i0p5-tc7",
                "themis-sbm-o4-i0p5-dt-2",
                "themis-sbm-o4-i0p5-tc7",
            ],
        )
        self.assertEqual(
            module.bm_base_name("themis-sbm-o8-i0p5-dt-2"),
            "themis-sbm-o8-i0p5",
        )
        self.assertEqual(module.themis_sweep_profile("themis-sbm-o8-i0p5-tc7"), "tc7")
        self.assertEqual(
            module.themis_sweep_group_name("themis-sbm-o8-i0p5-dt-2"),
            "fixed-out-o8",
        )
        self.assertTrue(
            module.bm_matches_filter(
                "themis-sbm-o8-i0p5-dt-2", {"themis-sbm-o8-i0p5"}
            )
        )
        self.assertTrue(
            module.bm_matches_filter(
                "themis-sbm-o8-i0p5-tc7", {"themis-sbm-o8-i0p5"}
            )
        )
        self.assertFalse(
            module.bm_matches_filter(
                "themis-sbm-o4-i0p5-tc7", {"themis-sbm-o8-i0p5"}
            )
        )
        self.assertTrue(
            module.bm_matches_filter(
                "themis-sbm-o8-i0p5-dt-2", {"themis-sbm-o8-i0p5-dt-2"}
            )
        )
        self.assertEqual(
            sorted(
                ["themis-sbm-o4-i0p125", "themis-sbm-o8-i1"],
                key=module.bm_sort_key,
            ),
            ["themis-sbm-o8-i1", "themis-sbm-o4-i0p125"],
        )

    def test_themis_sweep_profile_labels_and_styles_are_distinct_and_stable(self):
        module = load_script_module()

        self.assertEqual(
            module.bm_label("themis-sbm-o8-i0p5"), "THEMIS themis-sbm-o8-i0p5"
        )
        self.assertEqual(
            module.bm_label("themis-sbm-o8-i0p5-dt-2"),
            "THEMIS themis-sbm-o8-i0p5 (dt-2)",
        )
        self.assertEqual(
            module.bm_label("themis-sbm-o8-i0p5-tc7"),
            "THEMIS themis-sbm-o8-i0p5 (tc7)",
        )
        self.assertEqual(
            module.bm_label("themis-sbm-o4-i0p125"),
            "THEMIS themis-sbm-o4-i0p125",
        )

        case_styles = [module.bm_style(case) for case in module.THEMIS_SWEEP_CASE_ORDER]
        self.assertEqual(
            len({style["color"] for style in case_styles}),
            len(module.THEMIS_SWEEP_CASE_ORDER),
        )
        self.assertEqual(
            module.bm_style("themis-sbm-o8-i0p5-dt-2"),
            module.bm_style("themis-sbm-o8-i0p5-dt-2"),
        )
        self.assertNotEqual(
            module.bm_style("themis-sbm-o8-i0p5-dt-2"),
            module.bm_style("themis-sbm-o8-i0p5-tc7"),
        )
        self.assertNotEqual(
            module.bm_bar_style("themis-sbm-o8-i0p5-dt-2"),
            module.bm_bar_style("themis-sbm-o8-i0p5-tc7"),
        )

    def test_custom_themis_cases_are_classified_and_styled(self):
        module = load_script_module()
        case = "themis-sbm-o8-i0p75"
        profiled_case = f"{case}-dt-2"

        self.assertEqual(module.themis_sweep_case_name(profiled_case), case)
        self.assertEqual(module.themis_sweep_profile(profiled_case), "dt-2")
        self.assertEqual(module.bm_base_name(profiled_case), case)
        self.assertIsNone(module.themis_sweep_group_name(profiled_case))
        self.assertTrue(module.bm_matches_filter(profiled_case, {case}))
        self.assertEqual(module.bm_label(case), f"THEMIS {case}")
        self.assertEqual(module.bm_style(profiled_case), module.bm_style(profiled_case))
        self.assertEqual(
            module.bm_bar_style(profiled_case), module.bm_bar_style(profiled_case)
        )

    def test_discover_sweep_traces_accepts_profile_suffixed_cases(self):
        module = load_script_module()
        with tempfile.TemporaryDirectory() as tmpdir:
            root = Path(tmpdir)
            scenario = "alltoallv-g8-skew08"
            self.write_run(root, scenario, 8, "themis-sbm-o8-i0p5-tc7", [20], [200])
            self.write_run(root, scenario, 8, "themis-sbm-o8-i0p5-dt-2", [10], [100])
            self.write_run(root, scenario, 8, "themis-sbm-o4-i0p5-tc7", [30], [300])

            all_traces = module.discover_sweep_traces(root, min_rx_mb=2, max_rx_mb=64)
            self.assertEqual(
                [trace.bm for trace in all_traces],
                [
                    "themis-sbm-o8-i0p5-dt-2",
                    "themis-sbm-o8-i0p5-tc7",
                    "themis-sbm-o4-i0p5-tc7",
                ],
            )

            base_filtered = module.discover_sweep_traces(
                root,
                min_rx_mb=2,
                max_rx_mb=64,
                bms=["themis-sbm-o8-i0p5"],
            )
            self.assertEqual(
                [trace.bm for trace in base_filtered],
                ["themis-sbm-o8-i0p5-dt-2", "themis-sbm-o8-i0p5-tc7"],
            )

    def test_removed_themis_aliases_are_rejected_by_bm_filter(self):
        module = load_script_module()

        for removed_name in ("themis-portwise", "pw-o8-i1"):
            with self.assertRaises(SystemExit):
                module.parse_args(["results-dir", "--bm", removed_name])

    def test_bm_label_omits_directory_suffix(self):
        module = load_script_module()

        self.assertEqual(module.bm_label("bbm-dt-2"), "bbm")
        self.assertEqual(module.bm_label("dt-dt-2"), "dt")
        self.assertEqual(module.bm_label("dt-spill-dt-2"), "dt-spill")

    def test_bbm_baseline_matching_excludes_other_bbm_variants(self):
        module = load_script_module()

        for bm in ("bbm", "bbm-dt-2", "leaf-bbm-spine-bbm-tc3"):
            self.assertTrue(module.is_bbm_baseline(bm))
        for bm in ("bbm-reactive", "bbm-pushout-dt-2", "bbm-bandwidth-agnostic", "bbm-unknown"):
            self.assertFalse(module.is_bbm_baseline(bm))

    def test_bar_styles_follow_reference_palette_and_hatches(self):
        module = load_script_module()

        self.assertEqual(
            module.bm_bar_style("dt"),
            {"facecolor": "white", "edgecolor": "#00a000", "hatch": "////", "linewidth": 1.0},
        )
        self.assertEqual(
            module.bm_bar_style("dt-sram"),
            {"facecolor": "#808080", "edgecolor": "#808080", "hatch": "", "linewidth": 1.0},
        )
        self.assertEqual(
            module.bm_bar_style("bbm"),
            {"facecolor": "#a00000", "edgecolor": "#a00000", "hatch": "", "linewidth": 1.0},
        )
        self.assertEqual(module.bm_style("bbm")["color"], "#a00000")
        self.assertEqual(module.bm_style("dt")["color"], "#00a000")
        self.assertEqual(module.bm_style("bbm")["marker"], "o")
        self.assertEqual(module.bm_style("dt")["marker"], "x")
        self.assertEqual(
            module.bm_bar_style("occamy"),
            {"facecolor": "white", "edgecolor": "#5060d0", "hatch": "xxxx", "linewidth": 1.0},
        )

    def test_summarize_sweep_traces_computes_all_metrics(self):
        module = load_script_module()
        with tempfile.TemporaryDirectory() as tmpdir:
            root = Path(tmpdir)
            self.write_run(
                root,
                "alltoallv-g8-skew08",
                8,
                "themis",
                [10, 20, 30],
                [100, 200, 300],
                prefix=Path("run-a"),
            )
            self.write_run(
                root,
                "alltoallv-g8-skew08",
                8,
                "themis",
                [40, 50],
                [400, 500],
                prefix=Path("run-b"),
            )

            traces = module.discover_sweep_traces(root, min_rx_mb=2, max_rx_mb=64)
            rows = module.summarize_sweep_traces(traces)

            self.assertEqual(
                rows,
                [
                    {
                        "scenario": "alltoallv-g8-skew08",
                        "message_size_mb": 8,
                        "rx_size_mb": 8,
                        "bm": "themis",
                        "trace_count": 2,
                        "flow_count": 5,
                        "job_count": 5,
                        "p50_fct_ns": 30,
                        "p90_fct_ns": 40,
                        "p95_fct_ns": 40,
                        "p99_fct_ns": 40,
                        "avg_fct_ns": 30.0,
                        "p99_cct_ns": 400,
                        "avg_cct_ns": 300.0,
                        "max_cct_ns": 500,
                    }
                ],
            )

    def test_add_normalized_avg_cct_uses_bbm_average_per_case(self):
        module = load_script_module()
        rows = [
            {
                "scenario": "alltoall",
                "rx_size_mb": 128,
                "bm": "dt-evict-dt-2",
                "avg_cct_ns": 100.0,
            },
            {
                "scenario": "alltoall",
                "rx_size_mb": 128,
                "bm": "bbm-dt-2",
                "avg_cct_ns": 80.0,
            },
            {
                "scenario": "alltoall",
                "rx_size_mb": 256,
                "bm": "occamy-dt-8",
                "avg_cct_ns": 200.0,
            },
        ]

        module.add_normalized_avg_cct(rows)

        self.assertEqual(rows[0]["normalized_avg_cct_vs_bbm"], 1.25)
        self.assertEqual(rows[1]["normalized_avg_cct_vs_bbm"], 1.0)
        self.assertNotIn("normalized_avg_cct_vs_bbm", rows[2])

    def test_main_writes_summary_csv_and_metric_plot_outputs(self):
        module = load_script_module()
        with tempfile.TemporaryDirectory() as tmpdir:
            results_dir = Path(tmpdir) / "results"
            output_dir = Path(tmpdir) / "analysis"
            self.write_run(
                results_dir,
                "alltoallv-g8-skew08",
                2,
                "bbm",
                [1_000, 2_000],
                [10_000, 20_000],
            )
            self.write_run(
                results_dir,
                "alltoallv-g8-skew08",
                4,
                "themis",
                [2_000, 4_000, 8_000],
                [30_000, 40_000, 50_000],
            )
            self.write_run(
                results_dir,
                "alltoallv-g8-skew08",
                128,
                "pushout",
                [9_000],
                [60_000],
            )

            self.assertEqual(
                module.main(
                    [
                        str(results_dir),
                        "--output-dir",
                        str(output_dir),
                        "--time-unit",
                        "us",
                    ]
                ),
                0,
            )

            summary_csv = output_dir / "leaf-spine-message-size-sweep-summary.csv"
            self.assertTrue(summary_csv.is_file())
            self.assertTrue((output_dir / "leaf-spine-p99-fct-vs-msgsize.png").is_file())
            self.assertTrue((output_dir / "leaf-spine-p99-fct-vs-msgsize.pdf").is_file())
            self.assertTrue((output_dir / "leaf-spine-avg-fct-vs-msgsize.png").is_file())
            self.assertTrue((output_dir / "leaf-spine-p50-fct-vs-msgsize.png").is_file())
            self.assertTrue((output_dir / "leaf-spine-p90-fct-vs-msgsize.png").is_file())
            self.assertTrue((output_dir / "leaf-spine-p95-fct-vs-msgsize.png").is_file())
            self.assertTrue((output_dir / "leaf-spine-p99-cct-vs-msgsize.png").is_file())
            self.assertTrue((output_dir / "leaf-spine-avg-cct-vs-msgsize.png").is_file())
            self.assertTrue((output_dir / "leaf-spine-max-cct-vs-msgsize.png").is_file())
            self.assertTrue((output_dir / "leaf-spine-normalized-cct-vs-msgsize.png").is_file())
            with summary_csv.open(newline="", encoding="ascii") as handle:
                rows = list(csv.DictReader(handle))

            self.assertEqual(
                rows,
                [
                    {
                        "scenario": "alltoallv-g8-skew08",
                        "message_size_mb": "2",
                        "rx_size_mb": "2",
                        "bm": "bbm",
                        "trace_count": "1",
                        "flow_count": "2",
                        "job_count": "2",
                        "p50_fct_ns": "1500.0",
                        "p90_fct_ns": "1000",
                        "p95_fct_ns": "1000",
                        "p99_fct_ns": "1000",
                        "avg_fct_ns": "1500.0",
                        "p99_cct_ns": "10000",
                        "avg_cct_ns": "15000.0",
                        "max_cct_ns": "20000",
                        "normalized_avg_cct_vs_bbm": "1.0",
                    },
                    {
                        "scenario": "alltoallv-g8-skew08",
                        "message_size_mb": "4",
                        "rx_size_mb": "4",
                        "bm": "themis",
                        "trace_count": "1",
                        "flow_count": "3",
                        "job_count": "3",
                        "p50_fct_ns": "4000",
                        "p90_fct_ns": "4000",
                        "p95_fct_ns": "4000",
                        "p99_fct_ns": "4000",
                        "avg_fct_ns": "4666.666666666667",
                        "p99_cct_ns": "40000",
                        "avg_cct_ns": "40000.0",
                        "max_cct_ns": "50000",
                        "normalized_avg_cct_vs_bbm": "",
                    },
                ],
            )

    def test_main_writes_grouped_bar_chart_outputs(self):
        module = load_script_module()
        with tempfile.TemporaryDirectory() as tmpdir:
            results_dir = Path(tmpdir) / "results"
            output_dir = Path(tmpdir) / "analysis"
            for message_size_mb in (128, 256):
                self.write_run(
                    results_dir,
                    "alltoallv-g8-skew08",
                    message_size_mb,
                    "dt",
                    [500 * message_size_mb],
                    [5_000 * message_size_mb],
                )
                self.write_run(
                    results_dir,
                    "alltoallv-g8-skew08",
                    message_size_mb,
                    "bbm",
                    [1_000 * message_size_mb],
                    [10_000 * message_size_mb],
                )
                self.write_run(
                    results_dir,
                    "alltoallv-g8-skew08",
                    message_size_mb,
                    "themis",
                    [2_000 * message_size_mb],
                    [20_000 * message_size_mb],
                )

            self.assertEqual(
                module.main(
                    [
                        str(results_dir),
                        "--output-dir",
                        str(output_dir),
                        "--message-size-mb",
                        "128 256",
                        "--bar-chart",
                    ]
                ),
                0,
            )

            for metric in (
                "p50-fct",
                "p90-fct",
                "p95-fct",
                "p99-fct",
                "avg-fct",
                "p99-cct",
                "avg-cct",
                "max-cct",
                "normalized-cct",
            ):
                self.assertTrue(
                    (output_dir / f"leaf-spine-{metric}-vs-msgsize-bar.png").is_file()
                )
                self.assertTrue(
                    (output_dir / f"leaf-spine-{metric}-vs-msgsize-bar.pdf").is_file()
                )


if __name__ == "__main__":
    unittest.main()
