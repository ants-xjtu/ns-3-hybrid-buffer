"""Regression tests for the Figure 17 backbone ablation plots."""

from __future__ import annotations

from contextlib import redirect_stdout
import csv
from io import StringIO
from pathlib import Path
import sys
import tempfile
import unittest
from unittest import mock


REPO_ROOT = Path(__file__).resolve().parents[2]
with mock.patch.object(sys, "path", [str(REPO_ROOT), *sys.path]):
    from scripts.hybrid_buffer.exp.ablation import config, data, plot


class AblationBackboneTests(unittest.TestCase):
    def setUp(self) -> None:
        temporary = tempfile.TemporaryDirectory()
        self.addCleanup(temporary.cleanup)
        self.root = Path(temporary.name)
        self.loads = (20.0, 30.0)
        for workload in config.BACKBONE_WORKLOADS:
            summary = self.root / workload / "data/summary/across-load/bm-summary.csv"
            summary.parent.mkdir(parents=True)
            load_field = "load" if workload == "sndlib" else "load_percent"
            fields = [
                "bm", load_field, "status", "drop_rate",
                "peak_sram_buffered_bytes", "peak_dram_buffered_bytes", "peak_wcache_bytes",
            ]
            rows = []
            for method in config.METHOD_ORDER:
                for load in self.loads:
                    rows.append({
                        "bm": method,
                        load_field: str(load),
                        "status": "OK",
                        "drop_rate": "0.1",
                        "peak_sram_buffered_bytes": "100",
                        "peak_dram_buffered_bytes": "200",
                        "peak_wcache_bytes": "300",
                    })
            with summary.open("w", newline="", encoding="utf-8") as stream:
                writer = csv.DictWriter(stream, fieldnames=fields)
                writer.writeheader()
                writer.writerows(rows)

    def test_data_loaders_return_only_two_backbone_panels(self) -> None:
        self.assertEqual(config.METHOD_ORDER, ("bbm", "bbm-bandwidth-agnostic", "dt-spill", "dt"))
        self.assertEqual(config.DEFAULT_LOADS, (20, 30, 40, 50, 60, 70, 80, 90))
        sweep = data.load_sweep_panels(self.root, loads=self.loads)
        self.assertEqual(
            [panel.key for panel in sweep],
            ["ablation-sndlib-packet-loss", "ablation-mawi-packet-loss"],
        )
        for panel in sweep:
            self.assertEqual(panel.values, ((10.0,) * 4,) * 2)

        single = data.load_panels(self.root, load=20)
        self.assertEqual(
            [panel.key for panel in single],
            ["ablation-sndlib-load20-packet-loss", "ablation-mawi-load20-packet-loss"],
        )

    def test_loss_comes_from_summary_drop_rate(self) -> None:
        summary = self.root / "sndlib/data/summary/across-load/bm-summary.csv"
        text = summary.read_text(encoding="utf-8").replace(",0.1,100,200,300", ",0.25,100,200,300", 1)
        summary.write_text(text, encoding="utf-8")
        self.assertEqual(data.load_panels(self.root, load=20)[0].values[0], 25.0)

    def test_missing_summary_fails_without_raw_fallback(self) -> None:
        summary = self.root / "sndlib/data/summary/across-load/bm-summary.csv"
        summary.unlink()
        with self.assertRaises(data.DataValidationError):
            data.load_panels(self.root, load=20)

    def test_cli_renders_two_backbone_pdfs_without_ai_data(self) -> None:
        figures = [plot.plt.figure(), plot.plt.figure()]
        with mock.patch.object(
            plot,
            "build_figure",
            side_effect=[(figures[0], mock.Mock()), (figures[1], mock.Mock())],
        ), mock.patch.object(plot.myplot, "savefig") as savefig, redirect_stdout(StringIO()):
            result = plot.main([
                "--data-dir", str(self.root),
                "--output-dir", str(self.root / "figures"),
                "--loads", "20", "30",
            ])
        self.assertEqual(result, 0)
        self.assertEqual(savefig.call_count, 2)
        self.assertEqual(
            {call.args[1].name for call in savefig.call_args_list},
            {"ablation-sndlib-packet-loss.pdf", "ablation-mawi-packet-loss.pdf"},
        )

    def test_cli_accepts_only_existing_backbone_options(self) -> None:
        self.assertEqual(
            set(vars(plot._parser().parse_args([]))),
            {"data_dir", "output_dir", "aux_dir", "loads", "load"},
        )

    def test_missing_backbone_input_still_fails(self) -> None:
        with self.assertRaises(data.DataValidationError):
            data.load_sweep_panels(self.root / "missing", loads=self.loads)


if __name__ == "__main__":
    unittest.main()
