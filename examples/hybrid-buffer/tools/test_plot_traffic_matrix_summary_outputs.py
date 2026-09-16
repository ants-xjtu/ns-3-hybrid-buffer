#!/usr/bin/env python3

from __future__ import annotations

import csv
import io
import importlib.util
import sys
import unittest
from contextlib import redirect_stdout
from pathlib import Path
from tempfile import TemporaryDirectory
from unittest import mock


REPO_ROOT = Path(__file__).resolve().parents[3]
SCRIPT = REPO_ROOT / "examples/hybrid-buffer/tools/plot_traffic_matrix_summary_outputs.py"


def load_module():
    spec = importlib.util.spec_from_file_location("plot_traffic_matrix_summary_outputs", SCRIPT)
    module = importlib.util.module_from_spec(spec)
    assert spec.loader is not None
    spec.loader.exec_module(module)
    return module


def write_csv(path: Path, fields: tuple[str, ...], rows: list[dict[str, object]]) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    with path.open("w", newline="", encoding="ascii") as handle:
        writer = csv.DictWriter(handle, fieldnames=fields)
        writer.writeheader()
        writer.writerows(rows)


def write_load(data_root: Path, load: str, bms: tuple[str, ...] = ("dt", "bbm")) -> None:
    load_dir = data_root / load
    metric_names = tuple(str(spec["metric"]) for spec in load_module().SUMMARY_PLOTS)
    fields = ("bm", "load_percent", *metric_names)
    write_csv(
        load_dir / "bm-summary.csv",
        fields,
        [
            {
                "bm": bm,
                "load_percent": load.rstrip("%"),
                **{
                    str(spec["metric"]): index + 1
                    for spec in load_module().SUMMARY_PLOTS
                },
            }
            for index, bm in enumerate(bms)
        ],
    )


class TrafficMatrixSummaryOutputsTest(unittest.TestCase):
    def test_discovers_themis_sweep_case_from_summary_data(self):
        module = load_module()
        with TemporaryDirectory() as temporary:
            data_root = Path(temporary) / "data"
            write_load(data_root, "100G-30%", ("themis-sbm-o4-i0p5", "themis"))

            self.assertEqual(
                module.discover_summary_bms(data_root),
                ["themis", "themis-sbm-o4-i0p5"],
            )
            self.assertEqual(
                module.parse_bm_filter("themis-sbm-o4-i0p5,themis"),
                ["themis-sbm-o4-i0p5", "themis"],
            )

    def test_parse_cli_contract_accepts_data_root_and_stage(self):
        module = load_module()
        with TemporaryDirectory() as temporary:
            args = module.parse_args(
                ["--data-root", temporary, "--stage", "drop-rate-by-bm", "--parallel", "3"]
            )
        self.assertEqual(args.data_dir, Path(temporary))
        self.assertEqual(args.stages, ["drop-rate-by-bm"])
        self.assertEqual(args.parallel, 3)

    def test_drop_rate_by_bm_stage_builds_one_task_for_all_loads(self):
        module = load_module()
        with TemporaryDirectory() as temporary:
            root = Path(temporary)
            data_root = root / "data"
            output_root = root / "per-load"
            loads = tuple(f"100G-{load}%" for load in (20, 30, 40, 50, 60, 70, 80, 90))
            for load in loads:
                write_load(data_root, load, ("themis-sbm-o8-i1", "themis"))
            captured: list[dict[str, object]] = []

            def fake_run(tasks, worker, parallel):
                del worker
                self.assertEqual(parallel, 2)
                captured.extend(tasks)
                return []

            with mock.patch.object(module, "_run_process_tasks", side_effect=fake_run):
                module.run_drop_rate_by_bm_stage(
                    data_root, output_root, ("themis-sbm-o8-i1", "themis"), parallel=2
                )

            self.assertEqual(len(captured), 1)
            task = captured[0]
            self.assertEqual(
                Path(str(task["output"])).relative_to(output_root).as_posix(),
                "drop-rate-by-bm.png",
            )
            self.assertEqual(task["bms"], ("themis-sbm-o8-i1", "themis"))
            self.assertEqual([load["load"] for load in task["loads"]], list(loads))
            self.assertEqual(len(task["loads"]), 8)

    def test_drop_rate_main_routes_combined_plot_to_across_load_output(self):
        module = load_module()
        with TemporaryDirectory() as temporary:
            root = Path(temporary)
            data_root = root / "data"
            per_output = root / "per-load"
            across_output = root / "across-load"
            write_load(data_root, "100G-20%", ("themis-sbm-o8-i1", "themis"))
            write_load(data_root, "100G-30%", ("themis-sbm-o8-i1", "themis"))

            result = module.main(
                [
                    "--data-root",
                    str(data_root),
                    "--per-load-output-dir",
                    str(per_output),
                    "--across-load-output-dir",
                    str(across_output),
                    "--bm",
                    "themis-sbm-o8-i1,themis",
                    "--stage",
                    "drop-rate-by-bm",
                ]
            )

            self.assertEqual(result, 0)
            self.assertTrue((across_output / "drop-rate-by-bm.png").is_file())
            self.assertTrue((across_output / "drop-rate-by-bm.pdf").is_file())
            self.assertFalse((per_output / "drop-rate-by-bm.png").exists())

    def test_drop_rate_by_bm_task_writes_png_and_pdf_for_all_selected_bms(self):
        module = load_module()
        with TemporaryDirectory() as temporary:
            root = Path(temporary)
            data_root = root / "data"
            selected = tuple(
                f"themis-sbm-o{swap_out}-i{swap_in}"
                for swap_out in (16, 8, 4, 2)
                for swap_in in ("1", "0p5", "0p25", "0p125")
            ) + ("themis",)
            loads = tuple(f"100G-{load}%" for load in (20, 30, 40, 50, 60, 70, 80, 90))
            for load in loads:
                write_load(data_root, load, selected)
            output = root / "per-load" / "drop-rate-by-bm.png"

            result = module._drop_rate_by_bm_task(
                {
                    "loads": tuple(
                        {
                            "input": str(data_root / load / "bm-summary.csv"),
                            "load": load,
                            "load_value": module.parse_load_value(load),
                        }
                        for load in loads
                    ),
                    "output": str(output),
                    "bms": selected,
                }
            )

            self.assertEqual(result, str(output))
            self.assertTrue(output.is_file())
            self.assertTrue(output.with_suffix(".pdf").is_file())

    def test_drop_rate_by_bm_task_uses_one_colored_line_per_load(self):
        module = load_module()
        selected = (
            "themis-sbm-o8-i1",
            "themis-sbm-o4-i0p5",
            "themis-sbm-o2-i0p125",
            "themis",
        )
        loads = tuple(f"100G-{load}%" for load in (20, 30, 40, 50, 60, 70, 80, 90))
        with TemporaryDirectory() as temporary:
            root = Path(temporary)
            data_root = root / "data"
            for load in loads:
                write_load(data_root, load, selected)
            output = root / "per-load" / "drop-rate-by-bm.png"

            figure = mock.Mock()
            axis = mock.Mock()
            import matplotlib

            matplotlib.use("Agg")
            import matplotlib.pyplot as pyplot

            with mock.patch.object(pyplot, "subplots", return_value=(figure, axis)):
                with mock.patch.object(module, "_save_figure"):
                    result = module._drop_rate_by_bm_task(
                        {
                            "loads": tuple(
                                {
                                    "input": str(data_root / load / "bm-summary.csv"),
                                    "load": load,
                                    "load_value": module.parse_load_value(load),
                                }
                                for load in loads
                            ),
                            "output": str(output),
                            "bms": selected,
                        }
                    )

            self.assertEqual(result, str(output))
            expected_x = list(range(len(selected)))
            expected_y = [100.0 * (index + 1) for index in range(len(selected))]
            self.assertEqual(axis.plot.call_count, 8)
            for index, call in enumerate(axis.plot.call_args_list):
                self.assertEqual(call.args[:2], (expected_x, expected_y))
                self.assertEqual(call.kwargs["color"], call.kwargs["markerfacecolor"])
                self.assertEqual(call.kwargs["color"], call.kwargs["markeredgecolor"])
                self.assertEqual(call.kwargs["label"], loads[index])
            self.assertEqual(
                len({call.kwargs["color"] for call in axis.plot.call_args_list}), 8
            )
            import plot_traffic_matrix_summary as common

            self.assertEqual(
                [call.kwargs["color"] for call in axis.plot.call_args_list],
                list(common.colors[: len(loads)]),
            )
            self.assertEqual(
                [call.kwargs["marker"] for call in axis.plot.call_args_list],
                list(common.markers[: len(loads)]),
            )
            self.assertFalse(axis.scatter.called)
            self.assertFalse(axis.bar.called)
            self.assertEqual(axis.set_xticks.call_args.args[0], expected_x)
            self.assertEqual(axis.set_xticks.call_args.kwargs["labels"], list(selected))
            self.assertEqual(axis.legend.call_args.kwargs["title"], "Load")

    def test_flow_and_heatmap_outputs_are_png_pdf_only_with_deterministic_paths(self):
        module = load_module()
        with TemporaryDirectory() as temporary:
            root = Path(temporary)
            data_root = root / "per-load-summary-data"
            per_output = root / "per-load-summary-plot"
            across_output = root / "across-load-summary-plot"
            write_load(data_root, "100G-20%")
            load_dir = data_root / "100G-20%"
            write_csv(
                load_dir / "flow-size-cdf.csv",
                ("flow_size_bytes", "cdf_percent"),
                [
                    {"flow_size_bytes": 100, "cdf_percent": 50},
                    {"flow_size_bytes": 200, "cdf_percent": 100},
                ],
            )
            write_csv(
                load_dir / "traffic-demand-matrix.csv",
                ("epoch", "variant", "src", "dst", "demand"),
                [
                    {"epoch": 0, "variant": "converted", "src": 0, "dst": 1, "demand": 4},
                    {"epoch": 0, "variant": "converted", "src": 1, "dst": 0, "demand": 1},
                    {"epoch": 1, "variant": "converted", "src": 0, "dst": 1, "demand": 2},
                    {"epoch": 1, "variant": "converted", "src": 1, "dst": 0, "demand": 3},
                ],
            )

            argv = [
                "--data-root",
                str(data_root),
                "--per-load-output-dir",
                str(per_output),
                "--across-load-output-dir",
                str(across_output),
                "--parallel",
                "2",
                "--stage",
                "flow-size-cdf",
            ]
            self.assertEqual(module.main(argv), 0)
            argv[argv.index("flow-size-cdf")] = "heatmap"
            self.assertEqual(module.main(argv), 0)

            expected = {
                "flow-size-cdf.png",
                "flow-size-cdf.pdf",
                "traffic-demand-heatmap-epoch-0.png",
                "traffic-demand-heatmap-epoch-0.pdf",
                "hotspot-share-distribution-epoch-0.png",
                "hotspot-share-distribution-epoch-0.pdf",
                "traffic-demand-heatmap-epoch-1.png",
                "traffic-demand-heatmap-epoch-1.pdf",
                "hotspot-share-distribution-epoch-1.png",
                "hotspot-share-distribution-epoch-1.pdf",
            }
            self.assertEqual(
                {path.name for path in (per_output / "100G-20%").iterdir()}, expected
            )
            self.assertFalse(list(per_output.rglob("*.csv")))
            self.assertFalse(list(across_output.rglob("*.csv")))
            first_paths = sorted(
                str(path.relative_to(per_output)) for path in per_output.rglob("*")
            )
            self.assertEqual(module.main(argv), 0)
            second_paths = sorted(
                str(path.relative_to(per_output)) for path in per_output.rglob("*")
            )
            self.assertEqual(first_paths, second_paths)

    def test_across_load_writes_metric_png_pdf_without_csv(self):
        module = load_module()
        with TemporaryDirectory() as temporary:
            root = Path(temporary)
            data_root = root / "data"
            per_output = root / "per"
            across_output = root / "across"
            write_load(data_root, "100G-20%")
            write_load(data_root, "100G-40%")
            result = module.main(
                [
                    "--data-root",
                    str(data_root),
                    "--per-load-output-dir",
                    str(per_output),
                    "--across-load-output-dir",
                    str(across_output),
                    "--bm",
                    "dt,bbm",
                    "--stage",
                    "across-load",
                ]
            )
            self.assertEqual(result, 0)
            for spec in module.SUMMARY_PLOTS:
                if spec["metric"] in {"total_dropped_pkts", "drop_rate"}:
                    self.assertTrue((across_output / spec["output_png"]).is_file())
                    self.assertTrue(
                        (across_output / spec["output_png"])
                        .with_suffix(".pdf")
                        .is_file()
                    )
            self.assertFalse(list(across_output.rglob("*.csv")))

    def test_merge_summary_rows_reads_only_bm_summary(self):
        module = load_module()
        with TemporaryDirectory() as temporary:
            data_root = Path(temporary) / "data"
            write_load(data_root, "50G-20%")
            load_dir = data_root / "50G-20%"
            write_csv(
                load_dir / "epoch-summary.csv",
                ("bm", "load_percent", "total_dropped_pkts"),
                [
                    {"bm": "dt", "load_percent": 20, "total_dropped_pkts": 999},
                    {"bm": "bbm", "load_percent": 20, "total_dropped_pkts": 999},
                ],
            )

            rows = module.merge_summary_rows(data_root, ("dt", "bbm"))

            self.assertEqual(len(rows), 2)
            self.assertEqual({row["bm"] for row in rows}, {"dt", "bbm"})
            self.assertNotIn("999", {row["total_dropped_pkts"] for row in rows})
            self.assertEqual(
                module.find_summary_files(load_dir),
                [load_dir / "bm-summary.csv"],
            )

    def test_ablation_comparison_stage_builds_six_four_bm_line_groups(self):
        module = load_module()
        rows = [
            {
                "bm": bm,
                "load": 20,
                "load_value": 20,
                **{str(spec["metric"]): 1 for spec in module.SUMMARY_PLOTS},
            }
            for bm in module.ablation_plot_groups.BM_FACTOR
        ]
        with TemporaryDirectory() as temporary:
            captured: list[dict[str, object]] = []

            def fake_run(tasks, worker, parallel):
                del worker
                captured.extend(tasks)
                self.assertEqual(parallel, 3)
                return []

            root = Path(temporary)
            comparison_root = root / "ablation-comparisons"
            with mock.patch.object(module, "_run_process_tasks", side_effect=fake_run):
                module.run_ablation_comparison_stage(rows, comparison_root, parallel=3)
            comparison_tasks = 6 * len(module.SUMMARY_PLOTS)
            self.assertEqual(len(captured), comparison_tasks)
            self.assertTrue(
                all(
                    Path(str(task["output"])).is_absolute()
                    and comparison_root in Path(str(task["output"])).parents
                    for task in captured
                )
            )
            self.assertTrue(all("factor_order" not in task for task in captured))
            comparison_directories = {
                Path(str(task["output"])).parent.name
                for task in captured
            }
            self.assertEqual(
                comparison_directories,
                {
                    "spill-bandwidth-aware-proactive",
                    "spill-proactive-bandwidth-aware",
                    "bandwidth-aware-spill-proactive",
                    "bandwidth-aware-proactive-spill",
                    "proactive-spill-bandwidth-aware",
                    "proactive-bandwidth-aware-spill",
                },
            )
            first_metric_tasks = [
                task
                for task in captured
                if str(task["output"]).endswith(str(module.SUMMARY_PLOTS[0]["output_png"]))
            ]
            self.assertEqual(len(first_metric_tasks), 6)
            for task in first_metric_tasks:
                self.assertEqual(len({row["bm"] for row in task["rows"]}), 4)
                self.assertEqual(task["bm_order"][0], "dt")
                self.assertEqual(task["bm_order"][-1], "bbm")
                self.assertIn("bbm", {row["bm"] for row in task["rows"]})
            missing = [row for row in rows if row["bm"] != "bbm"]
            with self.assertRaisesRegex(ValueError, r"complete 2\^3"):
                module.run_ablation_comparison_stage(missing, comparison_root, parallel=3)

    def test_image_root_routes_outputs_and_only_new_ablation_flag_is_accepted(self):
        module = load_module()
        with TemporaryDirectory() as temporary:
            root = Path(temporary)
            common = [
                "--data-root",
                str(root / "data" / "summary" / "by-load"),
                "--image-root",
                str(root / "plots" / "ablation"),
            ]
            args = module.parse_args([*common, "--ablation-comparisons"])

            self.assertEqual(args.stages, ["ablation-comparisons"])
            self.assertEqual(args.per_load_output_dir, root / "plots/ablation/per-load")
            self.assertEqual(args.across_load_output_dir, root / "plots/ablation/across-load")
            self.assertEqual(
                args.ablation_comparisons_output_dir,
                root / "plots/ablation/ablation-comparisons",
            )

        for removed in ("--ablation-groups", "--ablation-stacked-area"):
            with self.subTest(removed=removed):
                with self.assertRaises(SystemExit):
                    module.parse_args([*common, removed])

    def test_legacy_themis_names_are_rejected(self):
        module = load_module()
        for legacy in ("themis-portwise", "pw-o4-i0p5"):
            with self.subTest(legacy=legacy):
                with self.assertRaisesRegex(ValueError, "invalid BM"):
                    module.parse_bm_filter(legacy)


if __name__ == "__main__":
    unittest.main()
