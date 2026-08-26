"""Tests for per-load PCAP summary plotting orchestration."""

from __future__ import annotations

import csv
import io
import sys
import unittest
from contextlib import redirect_stdout
from pathlib import Path
from tempfile import TemporaryDirectory
from unittest import mock


TOOLS_DIR = Path(__file__).resolve().parent
if str(TOOLS_DIR) not in sys.path:
    sys.path.insert(0, str(TOOLS_DIR))

import plot_pcap_trace_summary_outputs as summary  # noqa: E402
import plot_pcap_trace_drop_summary as drop_summary  # noqa: E402


METRIC_FIELDS = tuple(spec["metric"] for spec in summary.SUMMARY_PLOTS)
LOADS = ("20%", "40%")
DROP_RATE_LOADS = tuple(f"{load}%" for load in range(10, 90, 10))


def write_csv(path: Path, fieldnames: tuple[str, ...], rows: list[dict[str, object]]) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    with path.open("w", newline="", encoding="ascii") as handle:
        writer = csv.DictWriter(handle, fieldnames=fieldnames)
        writer.writeheader()
        writer.writerows(rows)


def write_load_fixture(data_dir: Path, load: str, with_plot_inputs: bool = True) -> None:
    load_dir = data_dir / load
    load_dir.mkdir(parents=True, exist_ok=True)
    load_value = float(load.rstrip("%"))

    summary_fields = ("bm", "load_percent", *METRIC_FIELDS)
    write_csv(
        load_dir / "bm-summary.csv",
        summary_fields,
        [
            {
                "bm": bm,
                "load_percent": load_value,
                **{metric: index + 1 for index, metric in enumerate(METRIC_FIELDS)},
            }
            for bm in ("bbm", "occamy")
        ],
    )
    if not with_plot_inputs:
        return

    write_csv(
        load_dir / "flow-size-cdf.csv",
        ("flow_size_bytes", "cdf_percent"),
        [{"flow_size_bytes": 1000, "cdf_percent": 50.0}, {"flow_size_bytes": 2000, "cdf_percent": 100.0}],
    )
    write_csv(
        load_dir / "traffic-demand-matrix.csv",
        ("src_port", "dst_port", "demand_bytes"),
        [
            {"src_port": 0, "dst_port": 0, "demand_bytes": 0},
            {"src_port": 0, "dst_port": 1, "demand_bytes": 1000},
            {"src_port": 1, "dst_port": 0, "demand_bytes": 2000},
            {"src_port": 1, "dst_port": 1, "demand_bytes": 0},
        ],
    )
    write_csv(
        load_dir / "hotspot-share-distribution.csv",
        (
            "rank",
            "port_index",
            "ingress_bytes",
            "average_ingress_gbps",
            "port_egress_rate_gbps",
            "egress_load_percent",
        ),
        [
            {
                "rank": 1,
                "port_index": 0,
                "ingress_bytes": 2000,
                "average_ingress_gbps": 0.016,
                "port_egress_rate_gbps": 100,
                "egress_load_percent": 0.016,
            },
            {
                "rank": 2,
                "port_index": 1,
                "ingress_bytes": 1000,
                "average_ingress_gbps": 0.008,
                "port_egress_rate_gbps": 100,
                "egress_load_percent": 0.008,
            },
        ],
    )

    voq_rows = [
        {"bm": bm, "time": time_value, "congested_voq_count": count}
        for bm in ("bbm", "occamy")
        for time_value, count in ((0.0, 0), (1.0, 2))
    ]
    write_csv(
        load_dir / "congested-voq-timeseries.csv",
        ("bm", "time", "congested_voq_count"),
        voq_rows,
    )
    usage_rows = [
        {"bm": bm, "usage_key": usage_key, "time": time_value, "value": value}
        for bm in ("bbm", "occamy")
        for usage_key, value in (("sram", 10), ("dram", 20), ("wcache", 30))
        for time_value in (0.0, 1.0)
    ]
    write_csv(
        load_dir / "buffer-usage-timeseries.csv",
        ("bm", "usage_key", "time", "value"),
        usage_rows,
    )


class SummaryPlotOutputsTest(unittest.TestCase):
    def invoke(self, data_dir: Path, per_dir: Path, across_dir: Path, *flags: str) -> tuple[int, str]:
        argv = [
            "--data-dir",
            str(data_dir),
            "--per-load-output-dir",
            str(per_dir),
            "--across-load-output-dir",
            str(across_dir),
            "--parallel",
            "2",
            "--bm",
            "bbm,occamy",
            *flags,
        ]
        output = io.StringIO()
        with redirect_stdout(output):
            result = summary.main(argv)
        return result, output.getvalue()

    def test_hotspot_line_connects_ports_in_numeric_order(self) -> None:
        pyplot = mock.Mock()
        figure = mock.Mock()
        axis = mock.Mock()
        pyplot.subplots.return_value = (figure, axis)
        rows = [
            {"rank": "1", "port_index": "2", "egress_load_percent": "30"},
            {"rank": "2", "port_index": "0", "egress_load_percent": "20"},
            {"rank": "3", "port_index": "1", "egress_load_percent": "10"},
        ]

        summary._plot_hotspot_rows(pyplot, rows, Path("hotspot.png"), "test")

        self.assertEqual(axis.bar.call_args.args[:2], ([0, 1, 2], [20.0, 10.0, 30.0]))
        self.assertEqual(axis.plot.call_args.args[:2], ([0, 1, 2], [20.0, 10.0, 30.0]))

    def test_drop_rate_all_loads_uses_one_colored_line_per_load(self) -> None:
        figure = mock.Mock()
        axis = mock.Mock()
        bms = ("themis", *summary.THEMIS_SWEEP_CASES)
        loads = DROP_RATE_LOADS
        task = {
            "values_by_load": {
                load: {
                    bm: (load_index + bm_index + 1) / 100
                    for bm_index, bm in enumerate(bms)
                }
                for load_index, load in enumerate(loads)
            },
            "bms": list(bms),
            "output": "drop-rate-by-bm.png",
        }

        with mock.patch("matplotlib.pyplot.subplots", return_value=(figure, axis)):
            with mock.patch("matplotlib.pyplot.close"):
                with mock.patch("matplotlib.use"):
                    with mock.patch.object(summary, "_write_png_pdf") as write_png_pdf:
                        # The worker imports pyplot locally, so execute the plotter
                        # passed to _write_png_pdf to inspect its axis operations.
                        def invoke_plotter(plotter, _output):
                            plotter(Path("drop-rate-by-bm.png"))

                        write_png_pdf.side_effect = invoke_plotter
                        summary._drop_rate_task(task)

        axis.bar.assert_not_called()
        axis.scatter.assert_not_called()
        self.assertEqual(axis.plot.call_count, len(loads))
        expected_positions = list(range(len(bms)))
        colors = []
        for load_index, call in enumerate(axis.plot.call_args_list):
            expected_rates = [
                float(load_index + bm_index + 1) for bm_index in expected_positions
            ]
            self.assertEqual(call.args[0], expected_positions)
            for actual, expected in zip(call.args[1], expected_rates, strict=True):
                self.assertAlmostEqual(actual, expected)
            self.assertEqual(call.kwargs["label"], loads[load_index])
            self.assertEqual(call.kwargs["color"], call.kwargs["markerfacecolor"])
            self.assertEqual(call.kwargs["color"], call.kwargs["markeredgecolor"])
            colors.append(call.kwargs["color"])
        self.assertEqual(len(set(colors)), len(loads))
        self.assertEqual(colors, list(drop_summary.colors[: len(loads)]))
        self.assertEqual(
            [call.kwargs["marker"] for call in axis.plot.call_args_list],
            list(drop_summary.markers[: len(loads)]),
        )
        self.assertEqual(axis.set_xticklabels.call_args.args[0], list(bms))
        self.assertEqual(axis.legend.call_args.kwargs["title"], "Load")

    def test_drop_rate_stage_uses_one_task_for_all_loads(self) -> None:
        with TemporaryDirectory() as temporary:
            root = Path(temporary)
            data_dir, output_dir = root / "data", root / "per"
            for load in DROP_RATE_LOADS:
                write_load_fixture(data_dir, load, with_plot_inputs=False)

            captured: list[object] = []

            def capture(tasks, _worker, _parallel):
                captured.extend(tasks)
                return []

            with mock.patch.object(summary, "_run_process_tasks", side_effect=capture):
                summary.run_drop_rate_stage(data_dir, output_dir, ("bbm", "occamy"), 2)

            self.assertEqual(len(captured), 1)
            task = captured[0]
            self.assertEqual(task["output"], str(output_dir / "drop-rate-by-bm.png"))
            self.assertEqual(list(task["values_by_load"]), list(DROP_RATE_LOADS))

    def test_per_load_layout_logs_and_no_csv_outputs(self) -> None:
        with TemporaryDirectory() as temporary:
            root = Path(temporary)
            data_dir, per_dir, across_dir = root / "data", root / "per", root / "across"
            for load in LOADS:
                write_load_fixture(data_dir, load)

            result, logs = self.invoke(
                data_dir,
                per_dir,
                across_dir,
                "--flow-size-cdf",
                "--heatmap",
                "--drop-rate",
                "--congested-voq",
                "--buffer-usage",
                "--group",
                "test-group",
                "--scenario",
                "test-scenario",
            )

            self.assertEqual(result, 0)
            self.assertEqual(
                sorted(path.name for path in per_dir.iterdir() if path.is_dir()),
                sorted(LOADS),
            )
            for suffix in ("png", "pdf"):
                self.assertTrue((across_dir / f"drop-rate-by-bm.{suffix}").is_file())
            for load in LOADS:
                load_dir = per_dir / load
                for stem in (
                    "flow-size-cdf",
                    "traffic-demand-heatmap",
                    "hotspot-share-distribution",
                    "congested-voq-over-time",
                    "sram-buffered-bytes-by-bm",
                    "dram-buffered-bytes-by-bm",
                    "wcache-usage-by-bm",
                ):
                    self.assertTrue((load_dir / f"{stem}.png").is_file(), stem)
                    self.assertTrue((load_dir / f"{stem}.pdf").is_file(), stem)
            self.assertFalse(list(per_dir.rglob("*.csv")))
            self.assertIn(
                "[stage:summary-plot-flow-size-cdf] group=test-group scenario=test-scenario "
                "status=start",
                logs,
            )
            for name in (
                "flow-size-cdf",
                "heatmap",
                "drop-rate",
                "congested-voq",
                "buffer-usage",
            ):
                self.assertIn(f"[stage:summary-plot-{name}]", logs)
                self.assertRegex(
                    logs,
                    rf"\[stage:summary-plot-{name}\].*status=done elapsed_s=\d+\.\d{{3}}",
                )
            self.assertIn("status=done", logs)

    def test_across_load_metric_outputs_are_png_pdf_only(self) -> None:
        with TemporaryDirectory() as temporary:
            root = Path(temporary)
            data_dir, per_dir, across_dir = root / "data", root / "per", root / "across"
            for load in LOADS:
                write_load_fixture(data_dir, load, with_plot_inputs=False)

            result, logs = self.invoke(data_dir, per_dir, across_dir, "--across-load")

            self.assertEqual(result, 0)
            for spec in summary.SUMMARY_PLOTS:
                output_png = across_dir / spec["output_png"]
                self.assertTrue(output_png.is_file(), output_png)
                self.assertTrue(output_png.with_suffix(".pdf").is_file(), output_png)
            self.assertFalse(list(across_dir.rglob("*.csv")))
            self.assertIn("[stage:summary-plot-across-load]", logs)
            self.assertIn("status=start", logs)
            self.assertIn("status=done", logs)
            self.assertRegex(
                logs, r"\[stage:summary-plot-across-load\].*status=done elapsed_s=\d+\.\d{3}"
            )

    def test_ablation_flags_run_independent_sibling_stages(self) -> None:
        with TemporaryDirectory() as temporary:
            root = Path(temporary)
            data_dir, per_dir, across_dir = root / "data", root / "per", root / "across"
            for load in LOADS:
                write_load_fixture(data_dir, load, with_plot_inputs=False)

            with mock.patch.object(summary, "run_across_load_stage") as across_stage, mock.patch.object(
                summary, "run_ablation_group_stage"
            ) as group_stage, mock.patch.object(
                summary, "run_ablation_stacked_area_stage"
            ) as stacked_stage:
                result, logs = self.invoke(data_dir, per_dir, across_dir, "--ablation-groups")

            self.assertEqual(result, 0)
            self.assertEqual(sorted(path.name for path in per_dir.iterdir()), sorted(LOADS))
            self.assertTrue(across_dir.is_dir())
            self.assertFalse(list(across_dir.rglob("*.csv")))
            across_stage.assert_not_called()
            group_stage.assert_called_once()
            self.assertEqual(group_stage.call_args.args[1], root / "ablation-groups")
            stacked_stage.assert_not_called()
            self.assertFalse(
                any((across_dir / spec["output_png"]).exists() for spec in summary.SUMMARY_PLOTS)
            )
            self.assertNotIn("[stage:summary-plot-across-load]", logs)
            self.assertIn("[stage:summary-plot-ablation-groups]", logs)
            self.assertIn("status=done", logs)

            self.assertRegex(
                logs,
                r"\[stage:summary-plot-ablation-groups\].*status=done elapsed_s=\d+\.\d{3}",
            )

            with mock.patch.object(
                summary, "run_ablation_group_stage"
            ) as second_group_stage, mock.patch.object(
                summary, "run_ablation_stacked_area_stage"
            ) as second_stacked_stage:
                result, logs = self.invoke(
                    data_dir, per_dir, across_dir, "--ablation-stacked-area"
                )
            self.assertEqual(result, 0)
            second_group_stage.assert_not_called()
            second_stacked_stage.assert_called_once()
            self.assertEqual(second_stacked_stage.call_args.args[1], root / "stacked-area")
            self.assertNotIn("[stage:summary-plot-ablation-groups]", logs)
            self.assertIn("[stage:summary-plot-ablation-stacked-area]", logs)

if __name__ == "__main__":
    unittest.main()
