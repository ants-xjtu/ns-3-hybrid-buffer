#!/usr/bin/env python3

import csv
import sys
import importlib.util
import tempfile
import unittest
import xml.etree.ElementTree as ET
from pathlib import Path
from unittest import mock


REPO_ROOT = Path(__file__).resolve().parents[3]
SCRIPT = REPO_ROOT / "examples/hybrid-buffer/tools/plot_pcap_trace_drop_summary.py"
SCENARIO_SCRIPT = REPO_ROOT / "examples/hybrid-buffer/tools/plot_pcap_trace_scenario_summary.py"


def load_script_module():
    spec = importlib.util.spec_from_file_location("plot_pcap_trace_drop_summary", SCRIPT)
    module = importlib.util.module_from_spec(spec)
    assert spec.loader is not None
    spec.loader.exec_module(module)
    return module


def load_scenario_script_module():
    spec = importlib.util.spec_from_file_location("plot_pcap_trace_scenario_summary", SCENARIO_SCRIPT)
    module = importlib.util.module_from_spec(spec)
    assert spec.loader is not None
    spec.loader.exec_module(module)
    return module


class PlotRelativeUdpDropSummaryTest(unittest.TestCase):
    def test_removed_ablation_plot_options_are_rejected(self):
        module = load_script_module()
        for option in ("--ablation-groups", "--ablation-stacked-area"):
            with self.subTest(option=option), mock.patch.object(
                module.sys, "argv", ["plot_pcap_trace_drop_summary.py", option]
            ):
                with self.assertRaises(SystemExit):
                    module.parse_args()

    def test_bm_styles_are_registered(self):
        module = load_script_module()
        for bm in (
            "bbm-reactive",
            "bbm-pushout",
            "bbm-bandwidth-agnostic",
            "pushout",
            "dt-sram",
        ):
            self.assertIn(bm, module.BMS)
            plot_args = module.get_bm_plot_args(bm)
            self.assertIn("color", plot_args)
            self.assertIn("marker", plot_args)
        sweep_args = module.get_bm_plot_args("themis-sbm-o16-i0p5")
        self.assertIn("color", sweep_args)
        self.assertIn("marker", sweep_args)
        self.assertNotEqual(
            module.get_bm_plot_args("themis")["marker"],
            module.get_bm_plot_args("themis-sbm-o16-i0p5")["marker"],
        )
        themis_color = module.get_bm_plot_args("themis")["color"]
        sweep_colors = {
            module.get_bm_plot_args(case_id)["color"]
            for case_id in module.THEMIS_SWEEP_CASES
        }
        self.assertNotIn(themis_color, sweep_colors)
        self.assertEqual(len(sweep_colors), len(module.THEMIS_SWEEP_CASES))

    def test_themis_sweep_labels_require_canonical_names(self):
        module = load_script_module()
        self.assertNotIn("themis-portwise", module.BMS)
        self.assertEqual(
            list(module.THEMIS_SWEEP_CASES),
            [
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
            ],
        )
        self.assertEqual(
            module.canonical_bm_name("themis-sbm-o4-i0p5"),
            "themis-sbm-o4-i0p5",
        )
        self.assertFalse(module.is_themis_sweep_case("pw-o8-i1"))
        self.assertFalse(module.is_themis_sweep_case("themis-portwise"))
        with self.assertRaises(module.argparse.ArgumentTypeError):
            module.parse_bm_filter("pw-o4-i0p5")
        with self.assertRaises(module.argparse.ArgumentTypeError):
            module.parse_bm_filter("themis-portwise")

    def test_plot_groups_choose_defaults_without_filtering_explicit_bms(self):
        module = load_script_module()
        self.assertEqual(module.bm_filter_for_group(None, "baseline"), list(module.BASELINE_BMS))
        self.assertEqual(module.bm_filter_for_group(None, "ablation"), list(module.ABLATION_BMS))
        variants = module.bm_filter_for_group(None, "themis-varients")
        self.assertEqual(variants, list(module.THEMIS_VARIANT_BMS))
        self.assertEqual(len(variants), 17)
        self.assertIn("themis", variants)
        self.assertEqual(
            module.bm_filter_for_group(
                "themis-sbm-o4-i1,themis-sbm-o2-i1", "themis-varients"
            ),
            ["themis-sbm-o4-i1", "themis-sbm-o2-i1"],
        )
        # Group names are labels, not the old comparison/themis-sweep filter.
        self.assertEqual(module.bm_filter_for_group("bbm", "themis-varients"), ["bbm"])

    def test_parse_run_scenario_supports_new_and_legacy_names(self):
        module = load_script_module()
        detailed = module.parse_run_scenario(Path("/tmp/400G-20%-100us-10ms"), 10000)
        self.assertIsNotNone(detailed)
        self.assertEqual(detailed.run_name, "400G-20%-100us-10ms")
        self.assertEqual(detailed.gbps, 80.0)
        self.assertEqual(detailed.link_gbps, 400.0)
        self.assertEqual(detailed.load_percent, 20.0)
        self.assertEqual(detailed.bin_us, 100)
        self.assertEqual(detailed.total_us, 10000)

        new = module.parse_run_scenario(Path("/tmp/400G-20%-10ms"), 10000)
        self.assertIsNotNone(new)
        self.assertEqual(new.gbps, 80.0)
        self.assertEqual(new.link_gbps, 400.0)
        self.assertEqual(new.load_percent, 20.0)

        legacy = module.parse_run_scenario(Path("/tmp/80g-10ms"), 10000)
        self.assertIsNotNone(legacy)
        self.assertEqual(legacy.gbps, 80.0)
        self.assertIsNone(legacy.link_gbps)
        self.assertIsNone(legacy.load_percent)

        self.assertIsNone(module.parse_run_scenario(Path("/tmp/400G-20%-10us-1ms"), 10000))

        sub_ms = module.parse_run_scenario(Path("/tmp/100G-20%-100us-100us"), 100)
        self.assertIsNotNone(sub_ms)
        self.assertEqual(sub_ms.total_us, 100)
        self.assertEqual(sub_ms.segment_ms, 0.1)

        compact = module.parse_run_scenario(Path("/tmp/20%"), 100, 100, 100)
        self.assertIsNotNone(compact)
        self.assertEqual(compact.gbps, 20.0)
        self.assertEqual(compact.link_gbps, 100.0)
        self.assertEqual(compact.bin_us, 100)

    def test_drop_rate_display_value_is_percent(self):
        module = load_script_module()
        self.assertEqual(module.metric_display_value("drop_rate", 0.0125), 1.25)
        self.assertEqual(module.metric_display_value("total_dropped_pkts", 3), 3)

    def test_congested_voq_series_is_step_ready(self):
        module = load_script_module()
        rows = [
            {"time": "0.1", "congested_voq_count": "1"},
            {"time": "0.1", "congested_voq_count": "3"},
            {"time": "0.2", "congested_voq_count": "2"},
        ]
        self.assertEqual(
            module.normalize_congested_voq_series(rows),
            [(0.0, 0), (0.1, 3), (0.2, 2)],
        )

    def test_congested_voq_scenarios_group_by_load_and_bm(self):
        module = load_script_module()
        grouped = module.group_congested_voq_series_by_load(
            [
                {
                    "bm": "bbm",
                    "load_percent": 20.0,
                    "gbps": 20.0,
                    "series": [(0.0, 0), (0.1, 1)],
                },
                {
                    "bm": "occamy",
                    "load_percent": 20.0,
                    "gbps": 20.0,
                    "series": [(0.0, 0), (0.1, 2)],
                },
                {
                    "bm": "bbm",
                    "load_percent": 30.0,
                    "gbps": 30.0,
                    "series": [(0.0, 0), (0.1, 3)],
                },
            ]
        )
        self.assertEqual(set(grouped), {20.0, 30.0})
        self.assertEqual(set(grouped[20.0]), {"bbm", "occamy"})
        self.assertEqual(set(grouped[30.0]), {"bbm"})

    def test_title_link_context_reports_link_rate(self):
        module = load_script_module()
        rows = [
            {"load_percent": 20.0, "gbps": 80.0, "link_gbps": 400.0},
            {"load_percent": 90.0, "gbps": 360.0, "link_gbps": 400.0},
        ]
        self.assertEqual(module.title_link_context(rows), "at 400Gbps")

    def write_usage_csv(self, path: Path, value_key: str, values: list[tuple[float, int]]) -> None:
        fieldnames = {
            "allocated_wbuffer_bytes": [
                "time",
                "free_wbuffer_buffers",
                "free_wbuffer_bytes",
                "allocated_wbuffer_buffers",
                "allocated_wbuffer_bytes",
            ],
        }[value_key]

        path.parent.mkdir(parents=True, exist_ok=True)
        with path.open("w", newline="", encoding="ascii") as handle:
            writer = csv.DictWriter(handle, fieldnames=fieldnames)
            writer.writeheader()
            for time_value, allocated_bytes in values:
                row = {name: "0" for name in fieldnames}
                row["time"] = str(time_value)
                row[value_key] = str(allocated_bytes)
                writer.writerow(row)

    def write_tm_stats_csv(
        self,
        path: Path,
        sram_buffered_bytes: list[tuple[float, int]],
        dram_buffered_bytes: list[tuple[float, int]],
        sram_dropped_pkts: list[int] | None = None,
        dram_dropped_pkts: list[int] | None = None,
    ) -> None:
        if sram_dropped_pkts is None:
            sram_dropped_pkts = [0] * len(sram_buffered_bytes)
        if dram_dropped_pkts is None:
            dram_dropped_pkts = [0] * len(dram_buffered_bytes)

        path.parent.mkdir(parents=True, exist_ok=True)
        with path.open("w", newline="", encoding="ascii") as handle:
            writer = csv.DictWriter(
                handle,
                fieldnames=[
                    "time",
                    "sram_buffered_bytes",
                    "sram_buffered_pkts",
                    "dram_buffered_bytes",
                    "dram_buffered_pkts",
                    "total_buffered_bytes",
                    "total_buffered_pkts",
                    "total_dropped_bytes",
                    "total_dropped_pkts",
                    "sram_dropped_pkts",
                    "sram_dropped_bytes",
                    "dram_dropped_pkts",
                    "dram_dropped_bytes",
                    "aqm_dropped_pkts",
                    "aqm_dropped_bytes",
                ],
            )
            writer.writeheader()
            for index, ((time_sram, sram_bytes), (time_dram, dram_bytes)) in enumerate(
                zip(sram_buffered_bytes, dram_buffered_bytes, strict=True)
            ):
                self.assertEqual(time_sram, time_dram)
                writer.writerow(
                    {
                        "time": str(time_sram),
                        "sram_buffered_bytes": str(sram_bytes),
                        "sram_buffered_pkts": str(max(0, sram_bytes // 100)),
                        "dram_buffered_bytes": str(dram_bytes),
                        "dram_buffered_pkts": str(max(0, dram_bytes // 1000)),
                        "total_buffered_bytes": str(sram_bytes + dram_bytes),
                        "total_buffered_pkts": str(max(0, sram_bytes // 100) + max(0, dram_bytes // 1000)),
                        "total_dropped_bytes": str(index),
                        "total_dropped_pkts": str(index),
                        "sram_dropped_pkts": str(sram_dropped_pkts[index]),
                        "sram_dropped_bytes": str(sram_dropped_pkts[index] * 100),
                        "dram_dropped_pkts": str(dram_dropped_pkts[index]),
                        "dram_dropped_bytes": str(dram_dropped_pkts[index] * 100),
                        "aqm_dropped_pkts": "0",
                        "aqm_dropped_bytes": "0",
                    }
                )

    def test_collect_rows_uses_flow_monitor_tm_stats_and_wcache_peaks(self):
        module = load_script_module()
        with tempfile.TemporaryDirectory() as tmpdir:
            root = Path(tmpdir)
            run_dir = root / "bbm" / "100G-40%-1ms"
            run_dir.mkdir(parents=True)
            flow_dir = run_dir / "flow-monitor"
            flow_dir.mkdir(parents=True)
            flow_monitor = flow_dir / f"flow-monitor-{module.TEST_NAME}.xml"
            root_node = ET.Element("FlowMonitor")
            flow_stats = ET.SubElement(root_node, "FlowStats")
            ET.SubElement(
                flow_stats,
                "Flow",
                flowId="1",
                txBytes="1000",
                rxBytes="900",
                txPackets="10",
                rxPackets="9",
                lostPackets="0",
            )
            ET.SubElement(
                flow_stats,
                "Flow",
                flowId="2",
                txBytes="500",
                rxBytes="300",
                txPackets="5",
                rxPackets="3",
                lostPackets="0",
            )
            ET.ElementTree(root_node).write(flow_monitor, encoding="ascii")

            self.write_tm_stats_csv(
                run_dir / f"tm-stats-{module.TEST_NAME}.csv",
                [(0.1, 128), (0.2, 512)],
                [(0.1, 4096), (0.2, 2048)],
                sram_dropped_pkts=[1, 4],
                dram_dropped_pkts=[2, 3],
            )
            self.write_usage_csv(
                run_dir / "wbuffer" / f"wcache-usage-{module.TEST_NAME}.csv",
                "allocated_wbuffer_bytes",
                [(0.1, 64), (0.2, 256)],
            )

            rows, scenario_usage = module.collect_rows(root, 1000, module.TEST_NAME)
            self.assertEqual(
                rows,
                [
                    {
                        "bm": "bbm",
                        "run_name": "100G-40%-1ms",
                        "gbps": 40.0,
                        "link_gbps": 100.0,
                        "load_percent": 40.0,
                        "segment_ms": 1,
                        "tx_packets": 15,
                        "rx_packets": 12,
                        "tx_bytes": 1500,
                        "rx_bytes": 1200,
                        "xml_lost_packets": 0,
                        "total_dropped_pkts": 3,
                        "sram_dropped_pkts": 4,
                        "dram_dropped_pkts": 3,
                        "total_dropped_bytes": 300,
                        "delivery_ratio": 12 / 15,
                        "drop_rate": 3 / 15,
                        "avg_sram_buffered_bytes": 320.0,
                        "avg_dram_buffered_bytes": 3072.0,
                        "avg_total_buffered_bytes": 3392.0,
                        "avg_wcache_usage_bytes": 160.0,
                        "peak_sram_buffered_bytes": 512,
                        "peak_dram_buffered_bytes": 4096,
                        "peak_total_buffered_bytes": 4224,
                        "peak_wcache_bytes": 256,
                    }
                ],
            )
            self.assertEqual(
                scenario_usage,
                {
                    40: {
                        "sram": {"bbm": [(0.1, 128), (0.2, 512)]},
                        "dram": {"bbm": [(0.1, 4096), (0.2, 2048)]},
                        "wcache": {"bbm": [(0.1, 64), (0.2, 256)]},
                    }
                },
            )

    def test_resolve_output_dir_appends_link_rate_for_default_summary_dir(self):
        module = load_script_module()
        self.assertEqual(
            module.resolve_output_dir(Path("/tmp/results/summary"), 100.0, 10, 1000),
            Path("/tmp/results/summary-100G-10us-1ms"),
        )
        self.assertEqual(
            module.resolve_output_dir(Path("/tmp/results/summary"), 100.0, 1000, 1000),
            Path("/tmp/results/summary-100G-1000us-1ms"),
        )
        self.assertEqual(
            module.resolve_output_dir(Path("/tmp/results/summary"), 100.0),
            Path("/tmp/results/summary-100G"),
        )
        self.assertEqual(
            module.resolve_output_dir(Path("/tmp/results/custom-summary"), 100.0),
            Path("/tmp/results/custom-summary"),
        )
        self.assertEqual(
            module.resolve_output_dir(Path("/tmp/results/summary"), None),
            Path("/tmp/results/summary"),
        )
        self.assertEqual(
            module.resolve_output_dir(
                Path("/tmp/results/100G-100us-100us-aggregate/summary"), 100.0, 100, 100
            ),
            Path("/tmp/results/100G-100us-100us-aggregate/summary"),
        )
        self.assertEqual(
            module.resolve_output_dir(
                Path("/tmp/results/100G-100us-100us-aggregate-ablation/summary"),
                100.0,
                100,
                100,
            ),
            Path("/tmp/results/100G-100us-100us-aggregate-ablation/summary"),
        )
        for run_group in ("comparison", "themis-sweep", "baseline", "ablation", "themis-varients"):
            grouped_summary = Path(
                f"/tmp/results/100G-100us-100us/{run_group}/summary"
            )
            self.assertEqual(
                module.resolve_output_dir(grouped_summary, 100.0, 100, 100),
                grouped_summary.parent / "summary-100G-100us-100us",
            )

    def test_resolve_output_dir_keeps_destination_nested_timeslice_summary(self):
        module = load_script_module()
        scenario_root = Path("/tmp/results/40G-400us-400us-timeslice-400us")
        for destination in ("ip", "prefix-ecmp-8way"):
            standalone_summary = scenario_root / destination / "summary"
            self.assertEqual(
                module.resolve_output_dir(standalone_summary, 40.0, 400, 400),
                standalone_summary,
            )
            for run_group in ("comparison", "themis-sweep", "baseline", "ablation", "themis-varients"):
                grouped_summary = scenario_root / destination / run_group / "summary"
                self.assertEqual(
                    module.resolve_output_dir(grouped_summary, 40.0, 400, 400),
                    grouped_summary.parent / "summary-40G-400us-400us",
                )

    def test_parse_bm_filter_accepts_commas_spaces_and_dedupes(self):
        module = load_script_module()
        self.assertEqual(module.parse_bm_filter("bbm, occamy dt-sram,bbm"), ["bbm", "occamy", "dt-sram"])
        with self.assertRaises(module.argparse.ArgumentTypeError):
            module.parse_bm_filter("bbm,unknown")

    def test_collect_rows_can_filter_by_bm_list(self):
        module = load_script_module()
        with tempfile.TemporaryDirectory() as tmpdir:
            root = Path(tmpdir)
            for bm in ("bbm", "occamy"):
                run_dir = root / bm / "100G-80%-10ms"
                run_dir.mkdir(parents=True)
                self.write_tm_stats_csv(
                    run_dir / f"tm-stats-{module.TEST_NAME}.csv",
                    [(0.1, 100)],
                    [(0.1, 200)],
                )

            rows, _ = module.collect_rows(root, 10000, module.TEST_NAME, bms=["bbm"])

            self.assertEqual(len(rows), 1)
            self.assertEqual(rows[0]["bm"], "bbm")

    def test_collect_rows_ignores_legacy_sweep_directory(self):
        module = load_script_module()
        with tempfile.TemporaryDirectory() as tmpdir:
            root = Path(tmpdir)
            run_dir = root / "pw-o4-i0p5" / "100G-80%-10ms"
            run_dir.mkdir(parents=True)
            self.write_tm_stats_csv(
                run_dir / f"tm-stats-{module.TEST_NAME}.csv",
                [(0.1, 100)],
                [(0.1, 200)],
            )

            rows, _ = module.collect_rows(
                root,
                10000,
                module.TEST_NAME,
                bms=["themis-sbm-o4-i0p5"],
            )

            self.assertEqual(rows, [])
            self.assertIsNone(module.find_bm_result_dir(root, "pw-o4-i0p5"))
            self.assertIsNone(module.find_bm_result_dir(root, "themis-portwise"))

    def test_collect_rows_supports_load_only_run_dirs(self):
        module = load_script_module()
        with tempfile.TemporaryDirectory() as tmpdir:
            root = Path(tmpdir)
            run_dir = root / "bbm" / "40%"
            run_dir.mkdir(parents=True)
            self.write_tm_stats_csv(
                run_dir / f"tm-stats-{module.TEST_NAME}.csv",
                [(0.1, 100)],
                [(0.1, 200)],
            )

            rows, scenario_usage = module.collect_rows(
                root,
                100,
                module.TEST_NAME,
                link_gbps=100.0,
                bms=["bbm"],
                input_bin_us=100,
            )

            self.assertEqual(len(rows), 1)
            self.assertEqual(rows[0]["run_name"], "40%")
            self.assertEqual(rows[0]["gbps"], 40.0)
            self.assertEqual(set(scenario_usage), {40.0})

    def test_collect_rows_can_filter_new_format_runs_by_link_gbps(self):
        module = load_script_module()
        with tempfile.TemporaryDirectory() as tmpdir:
            root = Path(tmpdir)
            for run_name in ("100G-80%-10ms", "400G-20%-10ms"):
                run_dir = root / "bbm" / run_name
                run_dir.mkdir(parents=True)
                self.write_tm_stats_csv(
                    run_dir / f"tm-stats-{module.TEST_NAME}.csv",
                    [(0.1, 100)],
                    [(0.1, 200)],
                )

            rows, scenario_usage = module.collect_rows(root, 10000, module.TEST_NAME, link_gbps=100.0)

            self.assertEqual(len(rows), 1)
            self.assertEqual(rows[0]["run_name"], "100G-80%-10ms")
            self.assertEqual(rows[0]["gbps"], 80.0)
            self.assertEqual(rows[0]["link_gbps"], 100.0)
            self.assertEqual(rows[0]["load_percent"], 80.0)
            self.assertEqual(set(scenario_usage), {80.0})

    def test_collect_rows_filters_by_input_bin_and_segment_ms(self):
        module = load_script_module()
        with tempfile.TemporaryDirectory() as tmpdir:
            root = Path(tmpdir)
            for run_name in (
                "100G-80%-10us-1ms",
                "100G-80%-100us-1ms",
                "100G-80%-10us-10ms",
                "100G-80%-1ms",
            ):
                run_dir = root / "bbm" / run_name
                run_dir.mkdir(parents=True)
                self.write_tm_stats_csv(
                    run_dir / f"tm-stats-{module.TEST_NAME}.csv",
                    [(0.1, 100)],
                    [(0.1, 200)],
                )

            rows, scenario_usage = module.collect_rows(
                root,
                1000,
                module.TEST_NAME,
                link_gbps=100.0,
                input_bin_us=10,
            )

            self.assertEqual(len(rows), 1)
            self.assertEqual(rows[0]["run_name"], "100G-80%-10us-1ms")
            self.assertEqual(rows[0]["segment_ms"], 1)
            self.assertEqual(set(scenario_usage), {80.0})

    def test_write_usage_csv_outputs_long_format_rows(self):
        module = load_script_module()
        with tempfile.TemporaryDirectory() as tmpdir:
            output_csv = Path(tmpdir) / "40g-sram-buffered-bytes-by-bm.csv"
            module.write_usage_csv(
                40,
                "sram",
                {
                    "bbm": [(0.1, 128), (0.2, 256)],
                    "occamy": [(0.15, 64)],
                },
                output_csv,
            )

            with output_csv.open(newline="", encoding="ascii") as handle:
                rows = list(csv.DictReader(handle))

            self.assertEqual(
                rows,
                [
                    {"gbps": "40", "bm": "bbm", "time": "0.1", "value": "128"},
                    {"gbps": "40", "bm": "bbm", "time": "0.2", "value": "256"},
                    {"gbps": "40", "bm": "occamy", "time": "0.15", "value": "64"},
                ],
            )

    def test_main_writes_new_summary_plots(self):
        module = load_script_module()
        with tempfile.TemporaryDirectory() as tmpdir:
            root = Path(tmpdir) / "results"
            output_dir = Path(tmpdir) / "summary"
            run_dir = root / "bbm" / "30g-1ms"
            flow_dir = run_dir / "flow-monitor"
            flow_dir.mkdir(parents=True)
            (flow_dir / f"flow-monitor-{module.TEST_NAME}.xml").write_text(
                """<FlowMonitor>
<FlowStats>
  <Flow flowId="1" txBytes="1000" rxBytes="900" txPackets="10" rxPackets="9" lostPackets="0"/>
</FlowStats>
</FlowMonitor>
""",
                encoding="ascii",
            )
            self.write_tm_stats_csv(
                run_dir / f"tm-stats-{module.TEST_NAME}.csv",
                [(0.1, 128), (0.2, 256)],
                [(0.1, 1024), (0.2, 2048)],
                sram_dropped_pkts=[0, 2],
                dram_dropped_pkts=[0, 5],
            )
            self.write_usage_csv(
                run_dir / "wbuffer" / f"wcache-usage-{module.TEST_NAME}.csv",
                "allocated_wbuffer_bytes",
                [(0.1, 64), (0.2, 128)],
            )

            (run_dir / f"tm-congested-voq-{module.TEST_NAME}.csv").write_text(
                "time,congested_voq_count\n0.1,1\n0.1,3\n0.2,2\n",
                encoding="ascii",
            )

            module.parse_args = lambda: module.argparse.Namespace(
                results_root=root,
                output_dir=output_dir,
                segment_ms=1,
                segment_us=None,
                input_bin_us=None,
                link_gbps=None,
                bm=list(module.BMS),
                group="baseline",
                test_name=module.TEST_NAME,
            )
            self.assertEqual(module.main(), 0)
            self.assertTrue((output_dir / "sram-dropped-pkts-vs-load.png").is_file())
            self.assertTrue((output_dir / "sram-dropped-pkts-vs-load.pdf").is_file())
            self.assertTrue((output_dir / "dram-dropped-pkts-vs-load.png").is_file())
            self.assertTrue((output_dir / "dram-dropped-pkts-vs-load.pdf").is_file())
            self.assertTrue((output_dir / "avg-total-buffered-bytes-vs-load.png").is_file())
            self.assertTrue((output_dir / "avg-total-buffered-bytes-vs-load.pdf").is_file())
            self.assertTrue((output_dir / "avg-wcache-usage-bytes-vs-load.png").is_file())
            self.assertTrue((output_dir / "avg-wcache-usage-bytes-vs-load.pdf").is_file())
            self.assertFalse((output_dir / "scenario-usage").exists())
            self.assertFalse((output_dir / "congested-voq-over-time.png").exists())
            self.assertFalse((output_dir / "congested-voq-over-time.pdf").exists())

    def test_scenario_main_writes_one_congested_voq_plot_per_load(self):
        scenario_module = load_scenario_script_module()
        common = scenario_module.common
        with tempfile.TemporaryDirectory() as tmpdir:
            root = Path(tmpdir) / "results"
            output_dir = Path(tmpdir) / "summary"
            for bm in ("bbm", "occamy"):
                for load in (20, 30):
                    run_dir = root / bm / f"100G-{load}%-10us-1ms"
                    run_dir.mkdir(parents=True)
                    (run_dir / f"tm-congested-voq-{common.TEST_NAME}.csv").write_text(
                        "time,congested_voq_count\n0.1,1\n0.2,2\n",
                        encoding="ascii",
                    )

            scenario_module.parse_args = lambda: scenario_module.argparse.Namespace(
                results_root=root,
                output_dir=output_dir,
                segment_ms=1,
                segment_us=None,
                input_bin_us=10,
                link_gbps=None,
                bm=["bbm", "occamy"],
                test_name=common.TEST_NAME,
            )
            self.assertEqual(scenario_module.main(), 0)

            scenario_dir = output_dir / "scenario"
            self.assertEqual(
                {path.name for path in scenario_dir.iterdir() if path.is_dir()},
                {"load-20", "load-30"},
            )
            for load in (20, 30):
                load_dir = scenario_dir / f"load-{load}"
                self.assertEqual(
                    {path.name for path in load_dir.iterdir()},
                    {"congested-voq-over-time.png", "congested-voq-over-time.pdf"},
                )
            self.assertFalse((output_dir / "scenario-usage").exists())
            self.assertFalse((output_dir / "pcap-trace-drop-summary.csv").exists())
            self.assertFalse((output_dir / "congested-voq-over-time.png").exists())

    def test_collect_rows_without_flow_monitor_falls_back_to_tm_stats(self):
        module = load_script_module()
        with tempfile.TemporaryDirectory() as tmpdir:
            root = Path(tmpdir)
            run_dir = root / "bbm" / "30g-1ms"
            run_dir.mkdir(parents=True)
            self.write_tm_stats_csv(
                run_dir / f"tm-stats-{module.TEST_NAME}.csv",
                [(0.1, 100), (0.2, 200)],
                [(0.1, 300), (0.2, 500)],
                sram_dropped_pkts=[1, 6],
                dram_dropped_pkts=[2, 7],
            )

            rows, scenario_usage = module.collect_rows(root, 1000, module.TEST_NAME)
            self.assertEqual(rows[0]["tx_packets"], 0)
            self.assertEqual(rows[0]["total_dropped_pkts"], 1)
            self.assertEqual(rows[0]["total_dropped_bytes"], 1)
            self.assertEqual(rows[0]["sram_dropped_pkts"], 6)
            self.assertEqual(rows[0]["dram_dropped_pkts"], 7)
            self.assertEqual(rows[0]["avg_total_buffered_bytes"], 550.0)
            self.assertEqual(rows[0]["peak_total_buffered_bytes"], 700)
            self.assertEqual(
                scenario_usage,
                {30: {"sram": {"bbm": [(0.1, 100), (0.2, 200)]}, "dram": {"bbm": [(0.1, 300), (0.2, 500)]}, "wcache": {}}},
            )

    def test_collect_rows_tolerates_empty_usage_csv(self):
        module = load_script_module()
        with tempfile.TemporaryDirectory() as tmpdir:
            root = Path(tmpdir)
            run_dir = root / "bbm" / "30g-1ms"
            run_dir.mkdir(parents=True)
            flow_dir = run_dir / "flow-monitor"
            flow_dir.mkdir(parents=True)
            flow_monitor = flow_dir / f"flow-monitor-{module.TEST_NAME}.xml"
            flow_monitor.write_text(
                """<FlowMonitor>
<FlowStats>
  <Flow flowId="1" txBytes="1000" rxBytes="1000" txPackets="10" rxPackets="10" lostPackets="0"/>
</FlowStats>
</FlowMonitor>
""",
                encoding="ascii",
            )

            tm_stats = run_dir / f"tm-stats-{module.TEST_NAME}.csv"
            tm_stats.write_text(
                (
                    "time,sram_buffered_bytes,sram_buffered_pkts,dram_buffered_bytes,dram_buffered_pkts,"
                    "total_buffered_bytes,total_buffered_pkts,total_dropped_bytes,total_dropped_pkts,"
                    "sram_dropped_pkts,sram_dropped_bytes,dram_dropped_pkts,dram_dropped_bytes,"
                    "aqm_dropped_pkts,aqm_dropped_bytes\n"
                    "0.1,0,0,0,0,0,0,0,0,0,0,0,0,0,0\n"
                ),
                encoding="ascii",
            )

            empty_wcache = run_dir / "wbuffer" / f"wcache-usage-{module.TEST_NAME}.csv"
            empty_wcache.parent.mkdir(parents=True)
            empty_wcache.write_text(
                "time,free_wbuffer_buffers,free_wbuffer_bytes,allocated_wbuffer_buffers,allocated_wbuffer_bytes\n",
                encoding="ascii",
            )

            rows, scenario_usage = module.collect_rows(root, 1000, module.TEST_NAME)
            self.assertEqual(rows[0]["avg_dram_buffered_bytes"], 0.0)
            self.assertEqual(rows[0]["avg_sram_buffered_bytes"], 0.0)
            self.assertEqual(rows[0]["avg_total_buffered_bytes"], 0.0)
            self.assertEqual(rows[0]["avg_wcache_usage_bytes"], 0.0)
            self.assertEqual(rows[0]["sram_dropped_pkts"], 0)
            self.assertEqual(rows[0]["dram_dropped_pkts"], 0)
            self.assertEqual(rows[0]["peak_dram_buffered_bytes"], 0)
            self.assertEqual(rows[0]["peak_sram_buffered_bytes"], 0)
            self.assertEqual(rows[0]["peak_wcache_bytes"], 0)
            self.assertEqual(
                scenario_usage,
                {30: {"sram": {"bbm": [(0.1, 0)]}, "dram": {"bbm": [(0.1, 0)]}, "wcache": {}}},
            )

    def test_summarize_flow_monitor_rejects_nonzero_lost_packets(self):
        module = load_script_module()
        with tempfile.TemporaryDirectory() as tmpdir:
            xml_path = Path(tmpdir) / "flow-monitor.xml"
            xml_path.write_text(
                """<FlowMonitor>
<FlowStats>
  <Flow flowId="7" txBytes="100" rxBytes="90" txPackets="10" rxPackets="9" lostPackets="1"/>
</FlowStats>
</FlowMonitor>
""",
                encoding="ascii",
            )

            with self.assertRaisesRegex(ValueError, r"lostPackets must be zero.*flowId=7"):
                module.summarize_flow_monitor(xml_path)


if __name__ == "__main__":
    unittest.main()
