"""Focused tests for the unified MAWI/SNDlib backbone plot entry point."""

from __future__ import annotations

import csv
import os
import sys
import unittest
from pathlib import Path
from tempfile import TemporaryDirectory
from unittest import mock


TOOLS_DIR = Path(__file__).resolve().parent
if str(TOOLS_DIR) not in sys.path:
    sys.path.insert(0, str(TOOLS_DIR))

import plot_backbone_summary_outputs as summary  # noqa: E402


def write_csv(path: Path, fields: tuple[str, ...], rows: list[dict[str, object]]) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    with path.open("w", newline="", encoding="ascii") as handle:
        writer = csv.DictWriter(handle, fieldnames=fields)
        writer.writeheader()
        writer.writerows(rows)


def write_summary_load(
    data_root: Path,
    load: str,
    bms: tuple[str, ...] = ("dt", "bbm"),
    drop_rate_base: float = 0.01,
) -> None:
    """Write a complete unified summary fixture for one load."""

    metric_names = tuple(str(spec["metric"]) for spec in summary.SUMMARY_PLOTS)
    load_value = summary.parse_load_value(load)
    assert load_value is not None
    rows = []
    for bm_index, bm in enumerate(bms):
        rows.append(
            {
                "bm": bm,
                "load": load_value,
                "load_percent": load_value,
                "load_label": load,
                **{
                    metric: (
                        drop_rate_base + 0.01 * bm_index
                        if metric == "drop_rate"
                        else float(bm_index + 1)
                    )
                    for metric in metric_names
                },
            }
        )
    write_csv(data_root / load / "bm-summary.csv", ("bm", "load", "load_percent", "load_label", *metric_names), rows)


class BackboneSummaryOutputsTest(unittest.TestCase):
    def test_public_metric_set_has_thirteen_shared_metrics(self) -> None:
        self.assertEqual(len(summary.SUMMARY_PLOTS), 13)
        self.assertEqual(
            [spec["metric"] for spec in summary.SUMMARY_PLOTS[:3]],
            ["total_dropped_pkts", "total_dropped_bytes", "drop_rate"],
        )

    def test_legacy_themis_labels_are_rejected(self) -> None:
        for legacy in ("themis-portwise", "pw-o4-i0p5", "group-64"):
            with self.subTest(legacy=legacy), self.assertRaisesRegex(ValueError, "invalid BM"):
                summary.parse_bm_filter(legacy)

    def test_across_load_stage_renders_all_shared_metrics(self) -> None:
        with TemporaryDirectory() as temporary, mock.patch.dict(os.environ, {"MPLBACKEND": "Agg"}):
            root = Path(temporary)
            data = root / "summary"
            write_summary_load(data, "20%", ("dt",), drop_rate_base=0.02)
            write_summary_load(data, "40%", ("dt",), drop_rate_base=0.04)
            image_root = root / "plots"

            self.assertEqual(
                summary.main(
                    [
                        "--data-dir",
                        str(data),
                        "--image-root",
                        str(image_root),
                        "--parallel",
                        "1",
                        "--bm",
                        "dt",
                        "--stage",
                        "across-load",
                    ]
                ),
                0,
            )
            across = image_root / "across-load"
            for spec in summary.SUMMARY_PLOTS:
                png = across / str(spec["output_png"])
                self.assertTrue(png.is_file(), png)
                self.assertTrue(png.with_suffix(".pdf").is_file(), png.with_suffix(".pdf"))
            self.assertFalse(list(across.rglob("*.csv")))

    def test_drop_rate_worker_draws_one_percent_curve_per_load(self) -> None:
        figure = mock.Mock()
        axis = mock.Mock()
        loads = ("20%", "40%", "80%")
        task = {
            "values_by_load": {
                load: {"dt": value}
                for load, value in zip(loads, (0.125, 0.25, 0.875), strict=True)
            },
            "bms": ["dt"],
            "output": "drop-rate-by-bm.png",
        }
        with mock.patch.dict(os.environ, {"MPLBACKEND": "Agg"}):
            with mock.patch("matplotlib.pyplot.subplots", return_value=(figure, axis)):
                with mock.patch("matplotlib.pyplot.close"):
                    with mock.patch("matplotlib.use"):
                        with mock.patch.object(summary, "_save_figure") as save_figure:
                            result = summary._drop_rate_task(task)
        self.assertEqual(result, "drop-rate-by-bm.png")
        self.assertEqual(axis.plot.call_count, len(loads))
        self.assertEqual(
            [call.args[1] for call in axis.plot.call_args_list],
            [[12.5], [25.0], [87.5]],
        )
        self.assertEqual(
            [call.kwargs["label"] for call in axis.plot.call_args_list],
            list(loads),
        )

    def test_ablation_stage_builds_six_four_bm_groups(self) -> None:
        import ablation_plot_groups

        rows = [
            {
                "bm": bm,
                "load_percent": 20,
                "load": 20,
                **{str(spec["metric"]): 1 for spec in summary.SUMMARY_PLOTS},
            }
            for bm in ablation_plot_groups.BM_FACTOR
        ]
        with TemporaryDirectory() as temporary:
            output = Path(temporary) / "ablation"
            captured: list[tuple[Path, tuple[str, ...], tuple[str, ...]]] = []

            def fake_metric(metric_rows, metric, output_png, title, ylabel, **kwargs):
                del title, ylabel
                captured.append(
                    (
                        Path(output_png),
                        tuple(str(row["bm"]) for row in metric_rows),
                        tuple(kwargs.get("bm_order", ())),
                    )
                )

            def run_worker(tasks, worker, parallel):
                self.assertEqual(parallel, 2)
                for task in tasks:
                    worker(task)
                return []

            import plot_pcap_trace_drop_summary as drop_summary

            with mock.patch.object(summary, "_run_process_tasks", side_effect=run_worker):
                with mock.patch.object(drop_summary, "plot_metric", side_effect=fake_metric):
                    summary.run_ablation_comparison_stage(rows, output, parallel=2)

            self.assertEqual(len(captured), 6 * len(summary.SUMMARY_PLOTS))
            groups = {path.parent.name for path, _, _ in captured}
            self.assertEqual(
                groups,
                {
                    ablation_plot_groups.order_directory_name(order)
                    for order in ablation_plot_groups.factor_orders()
                },
            )
            for _, group_rows, bm_order in captured:
                self.assertEqual(len(set(group_rows)), 4)
                self.assertEqual(len(bm_order), 4)

    def test_unified_cli_and_bm_discovery(self) -> None:
        with TemporaryDirectory() as temporary:
            data = Path(temporary) / "summary"
            write_csv(
                data / "50G-20%" / "bm-summary.csv",
                ("bm", "load", "load_label", "drop_rate"),
                [{"bm": "themis", "load": 20, "load_label": "50G-20%", "drop_rate": 0}],
            )
            parser = summary.build_parser()
            args = parser.parse_args(
                [
                    "--data-dir",
                    str(data),
                    "--image-root",
                    str(Path(temporary) / "plots"),
                    "--stage",
                    "across-load",
                ]
            )
            self.assertEqual(args.stage, "across-load")
            self.assertEqual(summary.discover_summary_bms(data), ["themis"])

    def test_merge_ignores_epoch_summary_and_normalizes_sndlib_load(self) -> None:
        with TemporaryDirectory() as temporary:
            data = Path(temporary) / "summary"
            fields = ("bm", "load", "load_label", "drop_rate", "tx_packets")
            write_csv(
                data / "50G-50%" / "bm-summary.csv",
                fields,
                [{"bm": "dt", "load": 50, "load_label": "50G-50%", "drop_rate": 0.1, "tx_packets": 10}],
            )
            write_csv(
                data / "50G-50%" / "epoch-summary.csv",
                fields,
                [{"bm": "dt", "load": 50, "load_label": "50G-50%", "drop_rate": 0.9, "tx_packets": 99}],
            )
            rows = summary.merge_summary_rows(data, ["dt"])
            self.assertEqual(len(rows), 1)
            self.assertEqual(float(rows[0]["load_percent"]), 50.0)
            self.assertEqual(float(rows[0]["tx_packets"]), 10.0)

    def test_epoch_variant_matrix_and_hotspot_are_supported(self) -> None:
        with TemporaryDirectory() as temporary:
            root = Path(temporary)
            matrix = root / "traffic-demand-matrix.csv"
            write_csv(
                matrix,
                ("epoch", "variant", "src_port", "dst_port", "demand_bytes"),
                [
                    {"epoch": "epoch-1", "variant": "converted", "src_port": 0, "dst_port": 1, "demand_bytes": 2},
                    {"epoch": "epoch-2", "variant": "converted", "src_port": 1, "dst_port": 0, "demand_bytes": 3},
                ],
            )
            slices = summary._matrix_slices(matrix)
            self.assertEqual(sorted(slices), [("converted", "epoch-1"), ("converted", "epoch-2")])
            self.assertEqual(summary._build_matrix(slices[("converted", "epoch-1")])[0][1], 2.0)

            hotspot = root / "hotspot-share-distribution.csv"
            write_csv(
                hotspot,
                ("variant", "epoch", "port_index", "egress_load_percent"),
                [{"variant": "converted", "epoch": "epoch-1", "port_index": 1, "egress_load_percent": 120}],
            )
            self.assertEqual(len(summary._hotspot_rows_for(hotspot, "converted", "epoch-1")), 1)

    def test_traffic_analysis_without_summary_rows_is_allowed(self) -> None:
        with TemporaryDirectory() as temporary:
            data = Path(temporary) / "summary"
            load = data / "50G-20%"
            write_csv(
                load / "flow-size-cdf.csv",
                ("flow_size_bytes", "cdf_percent"),
                [{"flow_size_bytes": 10, "cdf_percent": 100}],
            )
            write_csv(
                load / "traffic-demand-matrix.csv",
                ("src_port", "dst_port", "demand_bytes"),
                [{"src_port": 0, "dst_port": 1, "demand_bytes": 1}],
            )
            with mock.patch.object(summary, "_run_process_tasks") as run_tasks:
                self.assertEqual(
                    summary.main(
                        [
                            "--data-dir",
                            str(data),
                            "--image-root",
                            str(Path(temporary) / "plots"),
                            "--stage",
                            "flow-size-cdf",
                        ]
                    ),
                    0,
                )
                run_tasks.assert_called_once()

    def test_usage_reader_streams_only_selected_bms(self) -> None:
        with TemporaryDirectory() as temporary:
            load = Path(temporary) / "50%"
            write_csv(
                load / "buffer-usage-timeseries.csv",
                ("bm", "usage_key", "time", "value"),
                [
                    {"bm": "dt", "usage_key": "sram", "time": 0, "value": 1},
                    {"bm": "bbm", "usage_key": "sram", "time": 0, "value": 2},
                ],
            )
            usage = summary.collect_usage(load, ["dt"])
            self.assertEqual(usage["sram"], {"dt": [(0.0, 1.0)]})

    def test_congested_voq_preserves_multi_epoch_averages(self) -> None:
        with TemporaryDirectory() as temporary:
            load = Path(temporary) / "50G-20%"
            write_csv(
                load / "congested-voq-timeseries.csv",
                ("bm", "time", "congested_voq_count"),
                [
                    {"bm": "dt", "time": 0.2, "congested_voq_count": 2.5},
                    {"bm": "bbm", "time": 0.1, "congested_voq_count": 1},
                    {"bm": "dt", "time": 0.1, "congested_voq_count": 0.5},
                ],
            )
            self.assertEqual(summary.collect_congested(load, ["dt"]), {"dt": [(0.1, 0.5), (0.2, 2.5)]})

    def test_cdf_cli_writes_only_per_load_images_for_both_workloads(self) -> None:
        with TemporaryDirectory() as temporary:
            base = Path(temporary)
            for label in ("20%", "50G-20%"):
                with self.subTest(load=label):
                    data = base / label / "by-load"
                    images = base / label / "plots"
                    write_csv(
                        data / label / "flow-size-cdf.csv",
                        ("flow_size_bytes", "cdf_percent"),
                        [
                            {"flow_size_bytes": 10, "cdf_percent": 50},
                            {"flow_size_bytes": 100, "cdf_percent": 100},
                        ],
                    )
                    status = summary.main([
                        "--stage", "flow-size-cdf", "--parallel", "1",
                        "--data-dir", str(data), "--image-root", str(images),
                    ])
                    self.assertEqual(status, 0)
                    self.assertEqual(
                        {path.relative_to(images) for path in images.rglob("*") if path.is_file()},
                        {Path("per-load") / label / f"flow-size-cdf.{ext}" for ext in ("png", "pdf")},
                    )

    def test_heatmap_worker_writes_both_image_formats(self) -> None:
        with TemporaryDirectory() as temporary, mock.patch.dict(os.environ, {"MPLBACKEND": "Agg"}):
            root = Path(temporary)
            matrix = root / "traffic-demand-matrix.csv"
            hotspot = root / "hotspot-share-distribution.csv"
            write_csv(
                matrix,
                ("src_port", "dst_port", "demand_bytes"),
                [{"src_port": 0, "dst_port": 1, "demand_bytes": 2}],
            )
            write_csv(
                hotspot,
                ("port_index", "egress_load_percent"),
                [{"port_index": 1, "egress_load_percent": 120}],
            )
            output = root / "plots"
            result = summary._heatmap_task(
                {
                    "matrix_path": str(matrix),
                    "hotspot_path": str(hotspot),
                    "output": str(output),
                    "load": "50%",
                }
            )
            self.assertTrue(result)
            self.assertTrue((output / "traffic-demand-heatmap.png").is_file())
            self.assertTrue((output / "traffic-demand-heatmap.pdf").is_file())

    def test_heatmap_stage_writes_each_epoch_and_variant_slice(self) -> None:
        with TemporaryDirectory() as temporary, mock.patch.dict(os.environ, {"MPLBACKEND": "Agg"}):
            root = Path(temporary)
            data = root / "summary"
            load = data / "50G-20%"
            write_csv(
                load / "traffic-demand-matrix.csv",
                ("epoch", "variant", "src_port", "dst_port", "demand_bytes"),
                [
                    {"epoch": "0", "variant": "converted", "src_port": 0, "dst_port": 1, "demand_bytes": 2},
                    {"epoch": "1", "variant": "converted", "src_port": 0, "dst_port": 1, "demand_bytes": 3},
                    {"epoch": "0", "variant": "raw", "src_port": 1, "dst_port": 0, "demand_bytes": 4},
                    {"epoch": "1", "variant": "raw", "src_port": 1, "dst_port": 0, "demand_bytes": 5},
                ],
            )
            write_csv(
                load / "hotspot-share-distribution.csv",
                ("variant", "epoch", "port_index", "egress_load_percent"),
                [
                    {"variant": "converted", "epoch": "0", "port_index": 1, "egress_load_percent": 20},
                    {"variant": "converted", "epoch": "1", "port_index": 1, "egress_load_percent": 30},
                    {"variant": "raw", "epoch": "0", "port_index": 0, "egress_load_percent": 40},
                    {"variant": "raw", "epoch": "1", "port_index": 0, "egress_load_percent": 50},
                ],
            )
            image_root = root / "plots"
            self.assertEqual(
                summary.main(
                    [
                        "--data-dir",
                        str(data),
                        "--image-root",
                        str(image_root),
                        "--parallel",
                        "1",
                        "--stage",
                        "heatmap",
                    ]
                ),
                0,
            )
            output = image_root / "per-load" / "50G-20%"
            pngs = sorted(path.name for path in output.glob("*.png"))
            pdfs = sorted(path.name for path in output.glob("*.pdf"))
            self.assertEqual(len(pngs), 8)
            self.assertEqual(len(pdfs), 8)
            self.assertIn("traffic-demand-heatmap-converted-epoch-0.png", pngs)
            self.assertIn("traffic-demand-heatmap-raw-epoch-1.png", pngs)
            self.assertIn("hotspot-share-distribution-converted-epoch-0.pdf", pdfs)
            self.assertIn("hotspot-share-distribution-raw-epoch-1.pdf", pdfs)

    def test_drop_rate_worker_converts_fraction_to_percent(self) -> None:
        with TemporaryDirectory() as temporary, mock.patch.dict(os.environ, {"MPLBACKEND": "Agg"}):
            output = Path(temporary) / "drop-rate-by-bm.png"
            result = summary._drop_rate_task(
                {
                    "values_by_load": {"50G-20%": {"dt": 0.125}},
                    "bms": ["dt"],
                    "output": str(output),
                }
            )
            self.assertEqual(result, str(output))
            self.assertTrue(output.is_file())
            self.assertTrue(output.with_suffix(".pdf").is_file())

    def test_ablation_stage_rejects_incomplete_cube(self) -> None:
        with self.assertRaises(ValueError):
            summary.run_ablation_comparison_stage(
                [{"bm": "dt", "load_percent": 20, "drop_rate": 0}],
                Path("/tmp/unused-ablation-output"),
                parallel=1,
            )


if __name__ == "__main__":
    unittest.main()
