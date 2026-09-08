#!/usr/bin/env python3

import importlib.util
import tempfile
import unittest
from pathlib import Path
from unittest import mock


REPO_ROOT = Path(__file__).resolve().parents[3]
SCRIPT = REPO_ROOT / "examples/hybrid-buffer/tools/ablation_plot_groups.py"


def load_module():
    spec = importlib.util.spec_from_file_location("ablation_plot_groups_under_test", SCRIPT)
    module = importlib.util.module_from_spec(spec)
    assert spec.loader is not None
    spec.loader.exec_module(module)
    return module


class AblationPlotGroupsTest(unittest.TestCase):
    def test_incremental_paths_cover_all_factor_orders(self):
        module = load_module()

        self.assertEqual(
            module.build_incremental_paths(),
            {
                "ABC": ("dt", "dt-spill", "bbm-reactive", "bbm"),
                "ACB": ("dt", "dt-spill", "bbm-bandwidth-agnostic", "bbm"),
                "BAC": ("dt", "dt-bandwidth-aware", "bbm-reactive", "bbm"),
                "BCA": ("dt", "dt-bandwidth-aware", "bbm-pushout", "bbm"),
                "CAB": ("dt", "dt-proactive", "bbm-bandwidth-agnostic", "bbm"),
                "CBA": ("dt", "dt-proactive", "bbm-pushout", "bbm"),
            },
        )

    def test_comparison_paths_include_the_all_disabled_baseline(self):
        module = load_module()

        self.assertEqual(
            {
                module.order_label(order): module.comparison_bm_path(order)
                for order in module.factor_orders()
            },
            {
                "ABC": ("dt", "dt-spill", "bbm-reactive", "bbm"),
                "ACB": ("dt", "dt-spill", "bbm-bandwidth-agnostic", "bbm"),
                "BAC": ("dt", "dt-bandwidth-aware", "bbm-reactive", "bbm"),
                "BCA": ("dt", "dt-bandwidth-aware", "bbm-pushout", "bbm"),
                "CAB": ("dt", "dt-proactive", "bbm-bandwidth-agnostic", "bbm"),
                "CBA": ("dt", "dt-proactive", "bbm-pushout", "bbm"),
            },
        )

    def test_incremental_points_compute_signed_module_changes(self):
        module = load_module()
        values = {
            "dt": 100,
            "dt-spill": 80,
            "bbm-reactive": 70,
            "bbm": 75,
        }
        rows = [
            {"kind": "brain", "load": 40, "bm": bm, "drops": value}
            for bm, value in values.items()
        ]

        points = module.incremental_metric_points(
            rows,
            "drops",
            ("spill", "bandwidth-aware", "proactive"),
        )

        self.assertEqual(len(points), 1)
        self.assertEqual(points[0]["values"], (100.0, 80.0, 70.0, 75.0))
        self.assertEqual(points[0]["deltas"], (-20.0, -10.0, 5.0))

    def test_incremental_points_reject_incomplete_per_load_path(self):
        module = load_module()
        rows = [
            {"load": 40, "bm": "dt", "drops": 100},
            {"load": 40, "bm": "dt-spill", "drops": 80},
        ]

        with self.assertRaisesRegex(ValueError, "incomplete ablation path"):
            module.incremental_metric_points(
                rows,
                "drops",
                ("spill", "bandwidth-aware", "proactive"),
            )

    def test_area_legend_prefers_upper_corner_above_lower_values(self):
        module = load_module()

        self.assertEqual(
            module._preferred_upper_legend_locations(
                (20, 40, 60, 80),
                ((0, 1, 8, 12), (0, 2, 6, 10)),
            )[0],
            "upper left",
        )
        self.assertEqual(
            module._preferred_upper_legend_locations(
                (20, 40, 60, 80),
                ((12, 8, 1, 0), (10, 6, 2, 0)),
            )[0],
            "upper right",
        )

    def test_area_legend_box_detects_curve_overlap(self):
        module = load_module()
        loads = (20, 40, 60, 80)
        values = ((1, 3, 7, 9), (2, 4, 8, 10))

        self.assertTrue(
            module._area_values_overlap_box(loads, values, 20, 45, 3.5)
        )
        self.assertFalse(
            module._area_values_overlap_box(loads, values, 20, 35, 4.0)
        )

    def test_incremental_plot_writes_png_and_pdf(self):
        module = load_module()
        path = module.incremental_bm_path(module.factor_orders()[0])
        values_by_load = {
            20: (0.20, 0.14, 0.08, 0.12),
            40: (0.10, 0.15, 0.07, 0.05),
        }
        rows = [
            {
                "load_percent": load,
                "bm": bm,
                "drop_rate": values_by_load[load][index],
            }
            for load in (20, 40)
            for index, bm in enumerate(path)
        ]
        with tempfile.TemporaryDirectory() as temporary:
            output = (
                Path(temporary)
                / "stacked-area"
                / "spill-bandwidth-aware-proactive"
                / "drops.png"
            )
            plotted = module.plot_incremental_stacked_metric(
                rows,
                "drop_rate",
                output,
                "Drop Rate vs. Load",
                "Drop Rate (%)",
                module.factor_orders()[0],
                scale=100.0,
            )

            self.assertTrue(plotted)
            self.assertTrue(output.is_file())
            self.assertTrue(output.with_suffix(".pdf").is_file())

    def test_pair_and_stacked_writers_use_independent_roots(self):
        module = load_module()
        rows = [
            {"load": 40, "bm": bm, "drops": index}
            for index, bm in enumerate(module.BM_FACTOR)
        ]
        specs = [
            {
                "metric": "drops",
                "output_png": "drops.png",
                "title": "Dropped packets",
                "ylabel": "Packets",
            }
        ]
        with tempfile.TemporaryDirectory() as temporary, mock.patch.object(
            module,
            "plot_incremental_stacked_metric",
            return_value=True,
        ) as stacked_plot:
            group_root = Path(temporary) / "ablation-groups"
            stacked_root = Path(temporary) / "stacked-area"
            group_written = module.write_ablation_group_plots(
                rows,
                group_root,
                specs,
                mock.Mock(),
            )
            stacked_written = module.write_ablation_stacked_area_plots(
                rows,
                stacked_root,
                specs,
            )

        self.assertEqual(len(group_written), 12)
        self.assertEqual(len(stacked_written), 6)
        self.assertEqual(stacked_plot.call_count, 6)
        self.assertTrue(all(group_root in path.parents for path in group_written))
        self.assertTrue(all(stacked_root in path.parents for path in stacked_written))
        self.assertEqual(
            {path.parent.name for path in stacked_written},
            {
                "spill-bandwidth-aware-proactive",
                "spill-proactive-bandwidth-aware",
                "bandwidth-aware-spill-proactive",
                "bandwidth-aware-proactive-spill",
                "proactive-spill-bandwidth-aware",
                "proactive-bandwidth-aware-spill",
            },
        )

    def test_comparison_writer_uses_four_ordered_line_series_per_order(self):
        module = load_module()
        rows = [
            {"load_percent": 40, "bm": bm, "drops": index}
            for index, bm in enumerate(module.BM_FACTOR)
        ]
        specs = [
            {
                "metric": "drops",
                "output_png": "drops.png",
                "title": "Dropped packets",
                "ylabel": "Packets",
            }
        ]
        plot_metric = mock.Mock()
        with tempfile.TemporaryDirectory() as temporary:
            root = Path(temporary) / "ablation-comparisons"
            written = module.write_ablation_comparison_line_plots(
                rows,
                root,
                specs,
                plot_metric,
            )

        self.assertEqual(len(written), 6)
        self.assertEqual(plot_metric.call_count, 6)
        expected = {
            "spill-bandwidth-aware-proactive": (
                "dt",
                "dt-spill",
                "bbm-reactive",
                "bbm",
            ),
            "spill-proactive-bandwidth-aware": (
                "dt",
                "dt-spill",
                "bbm-bandwidth-agnostic",
                "bbm",
            ),
            "bandwidth-aware-spill-proactive": (
                "dt",
                "dt-bandwidth-aware",
                "bbm-reactive",
                "bbm",
            ),
            "bandwidth-aware-proactive-spill": (
                "dt",
                "dt-bandwidth-aware",
                "bbm-pushout",
                "bbm",
            ),
            "proactive-spill-bandwidth-aware": (
                "dt",
                "dt-proactive",
                "bbm-bandwidth-agnostic",
                "bbm",
            ),
            "proactive-bandwidth-aware-spill": (
                "dt",
                "dt-proactive",
                "bbm-pushout",
                "bbm",
            ),
        }
        for call in plot_metric.call_args_list:
            selected_rows = call.args[0]
            output_png = Path(call.args[2])
            self.assertEqual(
                {str(row["bm"]) for row in selected_rows},
                set(expected[output_png.parent.name]),
            )
            self.assertIn("dt", {str(row["bm"]) for row in selected_rows})
            self.assertEqual(
                tuple(call.kwargs["bm_order"]),
                expected[output_png.parent.name],
            )
            self.assertTrue(root in output_png.parents)


if __name__ == "__main__":
    unittest.main()
