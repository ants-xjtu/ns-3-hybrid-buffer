#!/usr/bin/env python3

import csv
import importlib.util
import sys
import tempfile
import types
import unittest
import xml.etree.ElementTree as ET
from pathlib import Path
from unittest import mock


REPO_ROOT = Path(__file__).resolve().parents[3]
SCRIPT = REPO_ROOT / "examples/hybrid-buffer/tools/plot_traffic_matrix_summary.py"


def load_script_module():
    spec = importlib.util.spec_from_file_location("plot_traffic_matrix_summary", SCRIPT)
    module = importlib.util.module_from_spec(spec)
    assert spec.loader is not None
    spec.loader.exec_module(module)
    return module


class PlotTrafficMatrixSummaryTest(unittest.TestCase):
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

    def test_parse_load_dir_name_supports_rate_and_percent(self):
        module = load_script_module()
        self.assertEqual(module.parse_load_dir_name("100G-90%"), ("90", 90.0))
        self.assertEqual(module.parse_load_dir_name("100.5G-37.5%"), ("37.5", 37.5))
        self.assertIn("themis-sbm-o4-i0p125", module.BMS)
        self.assertEqual(module.BM_DIR_NAMES["themis-sbm-o4-i0p125"], "THEMIS-SBM-O4-I0P125")
        self.assertEqual(
            module.parse_bm_filter("themis-sbm-o4-i0p125"), ["themis-sbm-o4-i0p125"]
        )
        self.assertEqual(
            module.parse_bm_filter("themis-sbm-o16-i0p125"), ["themis-sbm-o16-i0p125"]
        )
        self.assertNotEqual(
            module.get_bm_plot_args("themis")["marker"],
            module.get_bm_plot_args("themis-sbm-o4-i0p125")["marker"],
        )
        themis_color = module.get_bm_plot_args("themis")["color"]
        sweep_colors = {
            module.get_bm_plot_args(case_id)["color"]
            for case_id in module.THEMIS_SWEEP_CASE_ORDER
        }
        self.assertNotIn(themis_color, sweep_colors)
        self.assertEqual(len(sweep_colors), len(module.THEMIS_SWEEP_CASE_ORDER))

    def test_discovers_dynamic_themis_sweep_case_layout(self):
        module = load_script_module()
        with tempfile.TemporaryDirectory() as tmpdir:
            root = Path(tmpdir)
            case_dir = (
                root
                / "germany50-scenario"
                / "themis-sweep"
                / "themis-sbm-o4-i0p5"
            )
            (case_dir / "100G-30%").mkdir(parents=True)

            layouts = module.discover_bm_layouts(root)

            self.assertIn(("germany50", "themis-sbm-o4-i0p5", case_dir), layouts)
            self.assertEqual(module.parse_bm_filter("themis-sbm-o4-i0p5"), ["themis-sbm-o4-i0p5"])

    def test_rejects_removed_themis_names(self):
        module = load_script_module()
        for bm in ("themis-portwise", "pw-o4-i0p5"):
            with self.subTest(bm=bm):
                with self.assertRaises(module.argparse.ArgumentTypeError):
                    module.parse_bm_filter(bm)

    def test_themis_sbm_legend_does_not_overlap_axis_label(self):
        module = load_script_module()
        plot = module.LinePointPlot()
        try:
            for case_id in module.THEMIS_SWEEP_CASE_ORDER:
                plot.plot([30, 90], [1, 2], label=case_id)
            plot.ax.set_xlabel("Target Load")
            plot.ax.set_ylabel("Synthetic Packets")
            module.add_compact_legend(plot.fig, plot.ax)
            plot.fig.canvas.draw()
            legend_bbox = plot.fig.legends[0].get_window_extent()
            label_bbox = plot.ax.xaxis.label.get_window_extent()
            self.assertLess(legend_bbox.y1, label_bbox.y0)
            self.assertGreaterEqual(legend_bbox.x0, plot.fig.bbox.x0)
            self.assertLessEqual(legend_bbox.x1, plot.fig.bbox.x1)
            ylabel_bbox = plot.ax.yaxis.label.get_window_extent()
            self.assertGreaterEqual(ylabel_bbox.y0, plot.fig.bbox.y0)
            self.assertLessEqual(ylabel_bbox.y1, plot.fig.bbox.y1)
        finally:
            module.plt.close(plot.fig)

    def test_parse_args_ablation_groups_is_explicit_boolean(self):
        module = load_script_module()
        with mock.patch.object(sys, "argv", [str(SCRIPT)]):
            self.assertFalse(module.parse_args().ablation_groups)
        with mock.patch.object(sys, "argv", [str(SCRIPT), "--ablation-groups"]):
            self.assertTrue(module.parse_args().ablation_groups)
        with mock.patch.object(sys, "argv", [str(SCRIPT)]):
            self.assertFalse(module.parse_args().ablation_stacked_area)
        with mock.patch.object(sys, "argv", [str(SCRIPT), "--ablation-stacked-area"]):
            self.assertTrue(module.parse_args().ablation_stacked_area)

    def test_main_reuses_collected_rows_for_ablation_groups(self):
        module = load_script_module()
        rows = [{"kind": "brain", "bm": "dt", "load": 0.3}]
        captured: dict[str, object] = {}

        def fake_write_groups(group_rows, output_dir, **kwargs):
            captured["rows"] = group_rows
            captured["output_dir"] = output_dir
            captured["kwargs"] = kwargs

        helper = types.ModuleType("ablation_plot_groups")
        helper.write_ablation_group_plots = fake_write_groups
        with tempfile.TemporaryDirectory() as tmpdir:
            output_dir = Path(tmpdir) / "summary"
            args = types.SimpleNamespace(
                results_root=Path(tmpdir) / "results",
                output_dir=output_dir,
                test_name="test",
                bm=["dt"],
                log_level="ERROR",
                ablation_groups=True,
                ablation_stacked_area=False,
            )
            with (
                mock.patch.object(module, "parse_args", return_value=args),
                mock.patch.object(module, "collect_rows", return_value=(rows, [], {})) as collect_rows,
                mock.patch.object(module, "plot_metric") as plot_metric,
                mock.patch.dict(sys.modules, {"ablation_plot_groups": helper}),
            ):
                self.assertEqual(module.main(), 0)

            collect_rows.assert_called_once_with(args.results_root, args.test_name, args.bm)
            self.assertIs(captured["rows"], rows)
            self.assertEqual(captured["output_dir"], output_dir.parent / "ablation-groups")
            self.assertIs(captured["kwargs"]["plot_specs"], module.SUMMARY_PLOTS)
            self.assertTrue(callable(captured["kwargs"]["plot_metric"]))
            self.assertEqual(plot_metric.call_count, len(module.SUMMARY_PLOTS))
            with mock.patch.object(module, "plot_metric") as group_plot_metric:
                captured["kwargs"]["plot_metric"](
                    rows,
                    "drop_rate",
                    output_dir.parent
                    / "ablation-groups"
                    / "spill"
                    / "dt-vs-dt-spill"
                    / "drop-rate-vs-load.png",
                    "Drop Rate vs. Load",
                    "Drop Rate (%)",
                )
            group_call = group_plot_metric.call_args
            self.assertEqual(group_call.args[1], "drop_rate")
            self.assertIn("spill", group_call.args[3])
            self.assertIn("dt vs dt-spill", group_call.args[3])
            self.assertEqual(group_call.args[-1], 100.0)
            self.assertTrue((output_dir / "traffic-matrix-summary.csv").is_file())
            self.assertFalse(
                (output_dir.parent / "ablation-groups" / "traffic-matrix-summary.csv").exists()
            )

    def test_collect_rows_reads_kind_load_and_epoch_manifest(self):
        module = load_script_module()
        with tempfile.TemporaryDirectory() as tmpdir:
            root = Path(tmpdir)
            run_dir = (
                root
                / "germany50"
                / "random-oversubscribed_dst-100G"
                / "BBM"
                / "load-0.3"
            )
            run_dir.mkdir(parents=True)
            (run_dir / "case.status").write_text("OK\n", encoding="ascii")
            (run_dir / "input-epochs.txt").write_text("part-001.txt\npart-002.txt\n", encoding="ascii")

            flow_monitor = run_dir / "flow-monitor" / f"flow-monitor-{module.TEST_NAME}.xml"
            flow_monitor.parent.mkdir()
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
                run_dir / f"wcache-usage-{module.TEST_NAME}.csv",
                "allocated_wbuffer_bytes",
                [(0.1, 64), (0.2, 256)],
            )

            rows, epoch_rows, scenario_usage = module.collect_rows(root, None)
            self.assertEqual(
                rows,
                [
                    {
                        "kind": "germany50",
                        "bm": "bbm",
                        "load": 0.3,
                        "load_label": "0.3",
                        "epoch_label": "",
                        "sampled_epoch_count": 2,
                        "sampled_epochs": "part-001.txt part-002.txt",
                        "tx_packets": 15.0,
                        "rx_packets": 12.0,
                        "tx_bytes": 1500.0,
                        "rx_bytes": 1200.0,
                        "xml_lost_packets": 0.0,
                        "total_dropped_pkts": 3.0,
                        "sram_dropped_pkts": 4.0,
                        "dram_dropped_pkts": 3.0,
                        "total_dropped_bytes": 300.0,
                        "delivery_ratio": 12 / 15,
                        "drop_rate": 3 / 15,
                        "avg_sram_buffered_bytes": 320.0,
                        "avg_dram_buffered_bytes": 3072.0,
                        "avg_total_buffered_bytes": 3392.0,
                        "avg_wcache_usage_bytes": 160.0,
                        "peak_sram_buffered_bytes": 512.0,
                        "peak_dram_buffered_bytes": 4096.0,
                        "peak_total_buffered_bytes": 4224.0,
                        "peak_wcache_bytes": 256.0,
                    }
                ],
            )
            self.assertEqual(
                epoch_rows,
                [
                    {
                        "kind": "germany50",
                        "bm": "bbm",
                        "load": 0.3,
                        "load_label": "0.3",
                        "epoch_label": "load-0.3",
                        "sampled_epoch_count": 2,
                        "sampled_epochs": "part-001.txt part-002.txt",
                        "input_matrix_source": "",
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
                    "germany50": {
                        "0.3": {
                            "sram": {"bbm": [(0.1, 128), (0.2, 512)]},
                            "dram": {"bbm": [(0.1, 4096), (0.2, 2048)]},
                            "wcache": {"bbm": [(0.1, 64), (0.2, 256)]},
                        }
                    }
                },
            )

    def test_collect_rows_aggregates_epoch_runs_under_one_load(self):
        module = load_script_module()
        with tempfile.TemporaryDirectory() as tmpdir:
            root = Path(tmpdir)
            load_dir = root / "germany50" / "THEMIS" / "load-0.3"
            epoch_one = load_dir / "part-010"
            epoch_two = load_dir / "part-020"
            epoch_one.mkdir(parents=True)
            epoch_two.mkdir(parents=True)
            (load_dir / "selected-epochs.txt").write_text(
                "part-010.txt\npart-020.txt\n",
                encoding="ascii",
            )

            for run_dir, tx_packets, rx_packets, tx_bytes, rx_bytes, sram_series, dram_series, wcache_series, sram_drop, dram_drop, source_name in [
                (
                    epoch_one,
                    10,
                    9,
                    1000,
                    900,
                    [(0.1, 100), (0.2, 300)],
                    [(0.1, 1000), (0.2, 2000)],
                    [(0.1, 40), (0.2, 60)],
                    [0, 2],
                    [0, 1],
                    "part-010.txt",
                ),
                (
                    epoch_two,
                    20,
                    18,
                    2000,
                    1800,
                    [(0.1, 200), (0.2, 500)],
                    [(0.1, 500), (0.2, 1500)],
                    [(0.1, 30), (0.2, 70)],
                    [1, 4],
                    [2, 3],
                    "part-020.txt",
                ),
            ]:
                (run_dir / "case.status").write_text("OK\n", encoding="ascii")
                (run_dir / "input-matrix-source.txt").write_text(
                    f"/tmp/{source_name}\n",
                    encoding="ascii",
                )

                flow_monitor = run_dir / f"flow-monitor-{module.TEST_NAME}.xml"
                root_node = ET.Element("FlowMonitor")
                flow_stats = ET.SubElement(root_node, "FlowStats")
                ET.SubElement(
                    flow_stats,
                    "Flow",
                    flowId="1",
                    txBytes=str(tx_bytes),
                    rxBytes=str(rx_bytes),
                    txPackets=str(tx_packets),
                    rxPackets=str(rx_packets),
                    lostPackets="0",
                )
                ET.ElementTree(root_node).write(flow_monitor, encoding="ascii")

                self.write_tm_stats_csv(
                    run_dir / f"tm-stats-{module.TEST_NAME}.csv",
                    sram_series,
                    dram_series,
                    sram_dropped_pkts=sram_drop,
                    dram_dropped_pkts=dram_drop,
                )
                self.write_usage_csv(
                    run_dir / f"wcache-usage-{module.TEST_NAME}.csv",
                    "allocated_wbuffer_bytes",
                    wcache_series,
                )

            rows, epoch_rows, scenario_usage = module.collect_rows(root, module.TEST_NAME)
            self.assertEqual(
                rows,
                [
                    {
                        "kind": "germany50",
                        "bm": "themis",
                        "load": 0.3,
                        "load_label": "0.3",
                        "epoch_label": "",
                        "sampled_epoch_count": 2,
                        "sampled_epochs": "part-010.txt part-020.txt",
                        "tx_packets": 15.0,
                        "rx_packets": 13.5,
                        "tx_bytes": 1500.0,
                        "rx_bytes": 1350.0,
                        "xml_lost_packets": 0.0,
                        "total_dropped_pkts": 1.5,
                        "sram_dropped_pkts": 3.0,
                        "dram_dropped_pkts": 2.0,
                        "total_dropped_bytes": 150.0,
                        "delivery_ratio": 0.9,
                        "drop_rate": 0.1,
                        "avg_sram_buffered_bytes": 275.0,
                        "avg_dram_buffered_bytes": 1250.0,
                        "avg_total_buffered_bytes": 1525.0,
                        "avg_wcache_usage_bytes": 50.0,
                        "peak_sram_buffered_bytes": 500.0,
                        "peak_dram_buffered_bytes": 2000.0,
                        "peak_total_buffered_bytes": 2300.0,
                        "peak_wcache_bytes": 70.0,
                    }
                ],
            )
            self.assertEqual(
                epoch_rows,
                [
                    {
                        "kind": "germany50",
                        "bm": "themis",
                        "load": 0.3,
                        "load_label": "0.3",
                        "epoch_label": "part-010",
                        "sampled_epoch_count": 0,
                        "sampled_epochs": "",
                        "input_matrix_source": "part-010.txt",
                        "tx_packets": 10,
                        "rx_packets": 9,
                        "tx_bytes": 1000,
                        "rx_bytes": 900,
                        "xml_lost_packets": 0,
                        "total_dropped_pkts": 1,
                        "sram_dropped_pkts": 2,
                        "dram_dropped_pkts": 1,
                        "total_dropped_bytes": 100,
                        "delivery_ratio": 0.9,
                        "drop_rate": 0.1,
                        "avg_sram_buffered_bytes": 200.0,
                        "avg_dram_buffered_bytes": 1500.0,
                        "avg_total_buffered_bytes": 1700.0,
                        "avg_wcache_usage_bytes": 50.0,
                        "peak_sram_buffered_bytes": 300,
                        "peak_dram_buffered_bytes": 2000,
                        "peak_total_buffered_bytes": 2300,
                        "peak_wcache_bytes": 60,
                    },
                    {
                        "kind": "germany50",
                        "bm": "themis",
                        "load": 0.3,
                        "load_label": "0.3",
                        "epoch_label": "part-020",
                        "sampled_epoch_count": 0,
                        "sampled_epochs": "",
                        "input_matrix_source": "part-020.txt",
                        "tx_packets": 20,
                        "rx_packets": 18,
                        "tx_bytes": 2000,
                        "rx_bytes": 1800,
                        "xml_lost_packets": 0,
                        "total_dropped_pkts": 2,
                        "sram_dropped_pkts": 4,
                        "dram_dropped_pkts": 3,
                        "total_dropped_bytes": 200,
                        "delivery_ratio": 0.9,
                        "drop_rate": 0.1,
                        "avg_sram_buffered_bytes": 350.0,
                        "avg_dram_buffered_bytes": 1000.0,
                        "avg_total_buffered_bytes": 1350.0,
                        "avg_wcache_usage_bytes": 50.0,
                        "peak_sram_buffered_bytes": 500,
                        "peak_dram_buffered_bytes": 1500,
                        "peak_total_buffered_bytes": 2000,
                        "peak_wcache_bytes": 70,
                    },
                ],
            )
            self.assertEqual(
                scenario_usage,
                {
                    "germany50": {
                        "0.3": {
                            "sram": {"themis": [(0.1, 150.0), (0.2, 400.0)]},
                            "dram": {"themis": [(0.1, 750.0), (0.2, 1750.0)]},
                            "wcache": {"themis": [(0.1, 35.0), (0.2, 65.0)]},
                        }
                    }
                },
            )

    def test_main_writes_summary_and_metric_plots_without_per_run_plots(self):
        module = load_script_module()
        with tempfile.TemporaryDirectory() as tmpdir:
            output_dir = Path(tmpdir) / "summary" / "germany50"
            rows = [
                {
                    "kind": "germany50",
                    "bm": "bbm",
                    "load": 30.0,
                    "sampled_epoch_count": 10,
                    "sampled_epochs": "part-001.txt part-002.txt",
                    "tx_packets": 10,
                    "rx_packets": 9,
                    "total_dropped_pkts": 1,
                    "sram_dropped_pkts": 1,
                    "dram_dropped_pkts": 0,
                    "drop_rate": 0.1,
                    "delivery_ratio": 0.9,
                    "tx_bytes": 1000,
                    "rx_bytes": 900,
                    "total_dropped_bytes": 100,
                    "xml_lost_packets": 0,
                    "avg_sram_buffered_bytes": 128.0,
                    "avg_dram_buffered_bytes": 2048.0,
                    "avg_total_buffered_bytes": 2176.0,
                    "avg_wcache_usage_bytes": 64.0,
                    "peak_sram_buffered_bytes": 256,
                    "peak_dram_buffered_bytes": 4096,
                    "peak_total_buffered_bytes": 4352,
                    "peak_wcache_bytes": 96,
                }
            ]
            scenario_usage = {
                "30": {
                    "sram": {"bbm": [(0.1, 128), (0.2, 256)]},
                    "dram": {"bbm": [(0.1, 2048), (0.2, 1024)]},
                    "wcache": {"bbm": [(0.1, 32), (0.2, 96)]},
                }
            }

            with (
                mock.patch.object(sys, "argv", [str(SCRIPT), "--output-dir", str(output_dir)]),
                mock.patch.object(
                    module, "collect_rows", return_value=(rows, [], {"germany50": scenario_usage})
                ),
            ):
                self.assertEqual(module.main(), 0)

            with (output_dir / "traffic-matrix-summary.csv").open(newline="") as stream:
                (row,) = csv.DictReader(stream)
            self.assertEqual(
                (row["kind"], row["bm"], row["total_dropped_pkts"]),
                ("germany50", "bbm", "1"),
            )
            self.assertTrue((output_dir / "drop-pkts-vs-load.png").is_file())
            self.assertTrue((output_dir / "drop-pkts-vs-load.pdf").is_file())
            self.assertFalse((output_dir / "scenario-usage").exists())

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
