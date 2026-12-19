#!/usr/bin/env python3

import contextlib
import csv
import importlib.util
import io
import math
import sys
import tempfile
import unittest
import xml.etree.ElementTree as ET
from pathlib import Path


REPO_ROOT = Path(__file__).resolve().parents[3]
SCRIPT = REPO_ROOT / "examples/hybrid-buffer/tools/process_backbone_summary_data.py"


def load_module():
    spec = importlib.util.spec_from_file_location("process_backbone_summary_data", SCRIPT)
    module = importlib.util.module_from_spec(spec)
    assert spec.name is not None
    sys.modules[spec.name] = module
    assert spec.loader is not None
    spec.loader.exec_module(module)
    return module


def write_flow_monitor(path: Path, tx: int, rx: int) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    root = ET.Element("FlowMonitor")
    stats = ET.SubElement(root, "FlowStats")
    ET.SubElement(
        stats,
        "Flow",
        flowId="1",
        txBytes=str(tx * 100),
        rxBytes=str(rx * 100),
        txPackets=str(tx),
        rxPackets=str(rx),
        lostPackets="0",
    )
    ET.ElementTree(root).write(path, encoding="ascii")


def write_tm_stats(path: Path, offset: int = 0) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    fields = (
        "time",
        "sram_buffered_bytes",
        "dram_buffered_bytes",
        "total_buffered_bytes",
        "total_dropped_pkts",
        "total_dropped_bytes",
        "sram_dropped_pkts",
        "dram_dropped_pkts",
    )
    with path.open("w", newline="", encoding="ascii") as handle:
        writer = csv.DictWriter(handle, fieldnames=fields)
        writer.writeheader()
        for index in range(2):
            sram = 10 + offset + index
            dram = 100 + offset + index
            writer.writerow(
                {
                    "time": f"0.{index + 1}",
                    "sram_buffered_bytes": sram,
                    "dram_buffered_bytes": dram,
                    "total_buffered_bytes": sram + dram,
                    "total_dropped_pkts": index * offset,
                    "total_dropped_bytes": index * offset * 100,
                    "sram_dropped_pkts": index * (offset // 2),
                    "dram_dropped_pkts": index * (offset - offset // 2),
                }
            )


def write_voq_stats(path: Path, rows: list[dict[str, int | float]]) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    fields = (
        "time",
        "port",
        "priority",
        "voq_id",
        "total_buffered_pkts",
        "sram_unique_dequeue_pkts",
        "dram_unique_dequeue_pkts",
    )
    with path.open("w", newline="", encoding="ascii") as handle:
        writer = csv.DictWriter(handle, fieldnames=fields)
        writer.writeheader()
        writer.writerows(rows)


def write_wcache(path: Path, offset: int = 0) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    with path.open("w", newline="", encoding="ascii") as handle:
        writer = csv.DictWriter(
            handle,
            fieldnames=("time", "allocated_wbuffer_bytes"),
        )
        writer.writeheader()
        writer.writerow({"time": "0.1", "allocated_wbuffer_bytes": 30 + offset})
        writer.writerow({"time": "0.2", "allocated_wbuffer_bytes": 40 + offset})


def write_flows(path: Path, sizes: list[int]) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    with path.open("w", newline="", encoding="ascii") as handle:
        writer = csv.DictWriter(
            handle,
            fieldnames=("src_port", "dst_port", "flow_size_bytes"),
        )
        writer.writeheader()
        for index, size in enumerate(sizes):
            writer.writerow(
                {
                    "src_port": index % 2,
                    "dst_port": (index + 1) % 2,
                    "flow_size_bytes": size,
                }
            )


def write_matrix(path: Path, first: float, second: float) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(
        "\n".join(
            (
                "num_ports 2",
                "port_rate_gbps 100",
                "num_epochs 1",
                "epoch_duration_us 1000",
                "mode converted",
                "",
                "epoch 0",
                f"0 {first}",
                f"{second} 0",
            )
        )
        + "\n",
        encoding="ascii",
    )


def write_direct_run(root: Path, bm: str, load: str, offset: int) -> Path:
    run = root / bm / load
    test_name = "star-sim-backbone-matrix"
    (run / "case.status").parent.mkdir(parents=True, exist_ok=True)
    (run / "case.status").write_text("OK\n", encoding="ascii")
    write_flow_monitor(run / "flow-monitor" / f"flow-monitor-{test_name}.xml", 10 + offset, 9 + offset)
    write_tm_stats(run / f"tm-stats-{test_name}.csv", offset)
    write_wcache(run / "wbuffer" / f"wcache-usage-{test_name}.csv", offset)
    write_flows(run / "generated" / "generated-traffic-flows.csv", [100 + offset, 300 + offset])
    return run


class TrafficMatrixSummaryDataTest(unittest.TestCase):
    def test_base_test_name_resolves_full_sim_name_suffix(self):
        module = load_module()
        with tempfile.TemporaryDirectory() as tmpdir:
            run_dir = Path(tmpdir) / "dt" / "100G-30%"
            full_name = "star-sim-backbone-matrix-random-germany17-100G-30pct-dt"
            write_tm_stats(run_dir / f"tm-stats-{full_name}.csv", 1)
            self.assertEqual(
                module._infer_test_name(run_dir, "star-sim-backbone-matrix"),
                full_name,
            )

    def test_direct_and_epoch_layouts_are_parallel_and_deterministic(self):
        module = load_module()
        with tempfile.TemporaryDirectory() as tmpdir:
            root = Path(tmpdir) / "brain"
            output = Path(tmpdir) / "per-load-summary-data"
            load = "100G-20%"
            direct = write_direct_run(root, "dt", load, 2)
            write_flows(direct / "generated" / "generated-traffic-flows.csv", [51, 81])
            epoch_root = root / "bbm" / load
            for index in (1, 2):
                epoch = epoch_root / f"part-{index:03d}"
                epoch.mkdir(parents=True)
                (epoch / "case.status").write_text("OK\n", encoding="ascii")
                write_flow_monitor(
                    epoch / f"flow-monitor-star-sim-backbone-matrix.xml",
                    20 + index,
                    19 + index,
                )
                write_tm_stats(epoch / "tm-stats-star-sim-backbone-matrix.csv", index)
                write_flows(epoch / "generated-traffic-flows.csv", [50 + index, 80 + index])

            matrix_one = Path(tmpdir) / "matrix" / "epoch-001-first.txt"
            matrix_two = Path(tmpdir) / "matrix" / "epoch-002-second.txt"
            write_matrix(matrix_one, 80.0, 20.0)
            write_matrix(matrix_two, 90.0, 10.0)
            (root / "selected-epochs-by-load.tsv").write_text(
                "load\tepoch\tmatrix_file\n"
                f"20\tpart-001.txt\t{matrix_one}\n"
                f"20\tpart-002.txt\t{matrix_two}\n",
                encoding="ascii",
            )

            stdout = io.StringIO()
            with contextlib.redirect_stdout(stdout):
                self.assertEqual(
                    module.run_data_stage(
                        root,
                        output,
                        bms=["dt", "bbm"],
                        test_name="star-sim-backbone-matrix",
                        parallel=2,
                    ),
                    0,
                )
            self.assertIn("[data-summary] status=done", stdout.getvalue())
            load_dir = output / "by-load" / load
            self.assertTrue((load_dir / "bm-summary.csv").is_file())
            self.assertTrue((load_dir / "epoch-summary.csv").is_file())
            self.assertTrue((load_dir / "traffic-demand-matrix.csv").is_file())
            self.assertFalse(list(load_dir.rglob("*.png")))
            with (load_dir / "bm-summary.csv").open(newline="", encoding="ascii") as handle:
                bm_rows = list(csv.DictReader(handle))
            self.assertEqual([row["bm"] for row in bm_rows], ["bbm", "dt"])
            self.assertEqual(bm_rows[1]["peak_sram_buffered_bytes"], "13.0")
            with (load_dir / "epoch-summary.csv").open(newline="", encoding="ascii") as handle:
                epoch_rows = list(csv.DictReader(handle))
            self.assertEqual(len(epoch_rows), 3)
            self.assertEqual(epoch_rows[0]["epoch_label"], "part-001")
            with (load_dir / "traffic-demand-matrix.csv").open(
                newline="", encoding="ascii"
            ) as handle:
                matrix_rows = list(csv.DictReader(handle))
            self.assertEqual({row["variant"] for row in matrix_rows}, {"converted"})
            self.assertEqual(
                next(row for row in matrix_rows if row["src_port"] == "0" and row["dst_port"] == "1")[
                    "demand_gbps"
                ],
                "80",
            )
            first = {path.relative_to(output): path.read_bytes() for path in output.rglob("*.csv")}
            self.assertEqual(
                module.run_data_stage(
                    root,
                    output,
                    bms=["bbm", "dt"],
                    test_name="star-sim-backbone-matrix",
                    parallel=2,
                ),
                0,
            )
            second = {path.relative_to(output): path.read_bytes() for path in output.rglob("*.csv")}
            self.assertEqual(first, second)
            flat = Path(tmpdir) / "flat"
            self.assertEqual(module.run_data_stage(root, flat, bms=["bbm", "dt"],
                                                   test_name="star-sim-backbone-matrix",
                                                   summary_only=True), 0)
            self.assertEqual(list(flat.iterdir()), [flat / "bm-summary.csv"])
            self.assertEqual((flat / "bm-summary.csv").read_bytes(),
                             first[Path("across-load/bm-summary.csv")])

    def test_missing_optional_inputs_still_writes_required_csvs(self):
        module = load_module()
        with tempfile.TemporaryDirectory() as tmpdir:
            root = Path(tmpdir) / "results"
            load_root = root / "occamy" / "load-30"
            load_root.mkdir(parents=True)
            (load_root / "case.status").write_text("OK\n", encoding="ascii")
            output = Path(tmpdir) / "output"
            self.assertEqual(module.run_data_stage(root, output, bms=["occamy"], parallel=1), 0)
            load_dir = output / "by-load" / "load-30"
            self.assertTrue((load_dir / "bm-summary.csv").is_file())
            self.assertTrue((load_dir / "epoch-summary.csv").is_file())
            with (load_dir / "bm-summary.csv").open(newline="", encoding="ascii") as handle:
                rows = list(csv.DictReader(handle))
            self.assertEqual(rows[0]["status"], "OK")
            self.assertEqual(rows[0]["hit_rate_status"], "missing")
            self.assertTrue(math.isnan(float(rows[0]["worst_port_sram_hit_rate"])))
            self.assertEqual(rows[0]["sram_unique_dequeue_pkts"], "")
            with (load_dir / "flow-size-cdf.csv").open(newline="", encoding="ascii") as handle:
                self.assertEqual(list(csv.DictReader(handle)), [])

    def test_direct_run_writes_per_voq_and_weighted_hit_rate_summary(self):
        module = load_module()
        with tempfile.TemporaryDirectory() as tmpdir:
            root = Path(tmpdir) / "results"
            run = write_direct_run(root, "themis", "100G-30%", 1)
            write_voq_stats(
                run / "stats" / "voq-stats-star-sim-backbone-matrix.csv",
                [
                    {
                        "time": 1.0,
                        "port": 0,
                        "priority": 7,
                        "voq_id": 7,
                        "total_buffered_pkts": 0,
                        "sram_unique_dequeue_pkts": 100,
                        "dram_unique_dequeue_pkts": 20,
                    },
                    {
                        "time": 1.0,
                        "port": 1,
                        "priority": 3,
                        "voq_id": 11,
                        "total_buffered_pkts": 0,
                        "sram_unique_dequeue_pkts": 40,
                        "dram_unique_dequeue_pkts": 10,
                    },
                ],
            )
            output = Path(tmpdir) / "output"
            self.assertEqual(
                module.run_data_stage(
                    root,
                    output,
                    bms=["themis"],
                    test_name="star-sim-backbone-matrix",
                    parallel=1,
                ),
                0,
            )
            load_dir = output / "by-load" / "100G-30%"
            with (load_dir / "voq-hit-rate-summary.csv").open(
                newline="", encoding="ascii"
            ) as handle:
                voq_rows = list(csv.DictReader(handle))
            self.assertEqual(len(voq_rows), 2)
            self.assertEqual(voq_rows[0]["bm"], "themis")
            self.assertEqual(voq_rows[0]["epoch_label"], "")
            self.assertAlmostEqual(float(voq_rows[0]["sram_hit_rate"]), 0.8)
            with (load_dir / "bm-summary.csv").open(newline="", encoding="ascii") as handle:
                summary = list(csv.DictReader(handle))[0]
            self.assertEqual(int(summary["sram_unique_dequeue_pkts"]), 140)
            self.assertEqual(int(summary["dram_unique_dequeue_pkts"]), 30)
            self.assertAlmostEqual(float(summary["sram_hit_rate"]), 1.0 - 30.0 / 140.0)
            self.assertEqual(float(summary["worst_port_sram_hit_rate"]), 0.75)
            self.assertEqual(summary["hit_rate_status"], "ok")
            with (load_dir / "buffer-usage-timeseries.csv").open(
                newline="", encoding="ascii"
            ) as handle:
                usage = list(csv.DictReader(handle))
            self.assertTrue({"dram", "sram", "total", "wcache"}.issubset(
                {row["usage_key"] for row in usage}
            ))

    def test_epoch_summary_sums_counters_before_recomputing_hit_rate(self):
        module = load_module()
        with tempfile.TemporaryDirectory() as tmpdir:
            root = Path(tmpdir) / "results"
            load_root = root / "themis" / "100G-40%"
            for index, (sram, dram) in enumerate(((100, 0), (1, 1)), start=1):
                run = load_root / f"part-{index:03d}"
                run.mkdir(parents=True)
                (run / "case.status").write_text("OK\n", encoding="ascii")
                write_flow_monitor(
                    run / "flow-monitor-star-sim-backbone-matrix.xml",
                    10 + index,
                    9 + index,
                )
                write_tm_stats(run / "tm-stats-star-sim-backbone-matrix.csv", index)
                write_voq_stats(
                    run / "stats" / "voq-stats-star-sim-backbone-matrix.csv",
                    [
                        {
                            "time": 1.0,
                            "port": 0,
                            "priority": 7,
                            "voq_id": 7,
                            "total_buffered_pkts": 0,
                            "sram_unique_dequeue_pkts": sram,
                            "dram_unique_dequeue_pkts": dram,
                        }
                    ],
                )
            output = Path(tmpdir) / "output"
            self.assertEqual(
                module.run_data_stage(
                    root,
                    output,
                    bms=["themis"],
                    test_name="star-sim-backbone-matrix",
                    parallel=1,
                ),
                0,
            )
            load_dir = output / "by-load" / "100G-40%"
            with (load_dir / "bm-summary.csv").open(newline="", encoding="ascii") as handle:
                summary = list(csv.DictReader(handle))[0]
            self.assertEqual(int(summary["sram_unique_dequeue_pkts"]), 101)
            self.assertEqual(int(summary["dram_unique_dequeue_pkts"]), 1)
            self.assertEqual(int(summary["observed_voq_count"]), 1)
            self.assertAlmostEqual(float(summary["sram_hit_rate"]), 100.0 / 101.0)
            self.assertAlmostEqual(float(summary["worst_port_sram_hit_rate"]), 100.0 / 101.0)
            with (output / "across-load/bm-summary.csv").open(newline="", encoding="ascii") as handle:
                self.assertEqual(list(csv.DictReader(handle)), [summary])
            with (load_dir / "epoch-summary.csv").open(newline="", encoding="ascii") as handle:
                epochs = list(csv.DictReader(handle))
            self.assertEqual([row["epoch_label"] for row in epochs], ["part-001", "part-002"])
            with (load_dir / "voq-hit-rate-summary.csv").open(
                newline="", encoding="ascii"
            ) as handle:
                voq_rows = list(csv.DictReader(handle))
            self.assertEqual([row["epoch_label"] for row in voq_rows], ["part-001", "part-002"])

    def test_missing_epoch_hit_rate_source_is_not_reported_as_complete(self):
        module = load_module()
        with tempfile.TemporaryDirectory() as tmpdir:
            root = Path(tmpdir) / "results"
            load_root = root / "themis" / "100G-50%"
            for index in (1, 2):
                run = load_root / f"part-{index:03d}"
                run.mkdir(parents=True)
                (run / "case.status").write_text("OK\n", encoding="ascii")
                write_flow_monitor(
                    run / "flow-monitor-star-sim-backbone-matrix.xml",
                    10 + index,
                    9 + index,
                )
                write_tm_stats(run / "tm-stats-star-sim-backbone-matrix.csv", index)
            write_voq_stats(
                load_root / "part-001" / "stats" / "voq-stats-star-sim-backbone-matrix.csv",
                [
                    {
                        "time": 1.0,
                        "port": 0,
                        "priority": 7,
                        "voq_id": 7,
                        "total_buffered_pkts": 0,
                        "sram_unique_dequeue_pkts": 100,
                        "dram_unique_dequeue_pkts": 0,
                    }
                ],
            )
            output = Path(tmpdir) / "output"
            self.assertEqual(
                module.run_data_stage(
                    root,
                    output,
                    bms=["themis"],
                    test_name="star-sim-backbone-matrix",
                    parallel=1,
                ),
                0,
            )
            with (output / "by-load" / "100G-50%" / "bm-summary.csv").open(
                newline="", encoding="ascii"
            ) as handle:
                summary = list(csv.DictReader(handle))[0]
            self.assertEqual(summary["hit_rate_status"], "missing_columns")
            self.assertTrue(math.isnan(float(summary["sram_hit_rate"])))
            self.assertTrue(math.isnan(float(summary["worst_port_sram_hit_rate"])))

    def test_raw_matrix_is_added_when_selected_xml_maps_one_to_one(self):
        module = load_module()
        with tempfile.TemporaryDirectory() as tmpdir:
            root = Path(tmpdir) / "results"
            run = write_direct_run(root, "dt", "100G-20%", 1)
            matrix_path = Path(tmpdir) / "matrix" / "epoch-000-raw.txt"
            write_matrix(matrix_path, 80.0, 20.0)
            xml_path = Path(tmpdir) / "raw.xml"
            xml_path.write_text(
                """<?xml version="1.0"?>
<network xmlns="http://sndlib.zib.de/network">
  <networkStructure><nodes><node id="0"/><node id="1"/></nodes></networkStructure>
  <demands>
    <demand><source>0</source><target>1</target><demandValue>80</demandValue></demand>
    <demand><source>1</source><target>0</target><demandValue>20</demandValue></demand>
  </demands>
</network>
""",
                encoding="ascii",
            )
            (root / "selected-epochs-summary.txt").write_text(
                "aggregate_epoch_count=1\nselected_xml_files=" + str(xml_path) + "\n",
                encoding="ascii",
            )
            (root / "selected-epochs-by-load.tsv").write_text(
                "load\tepoch\tmatrix_file\n"
                f"20\tepoch-000-raw.txt\t{matrix_path}\n",
                encoding="ascii",
            )
            self.assertEqual(
                module.run_data_stage(
                    root,
                    Path(tmpdir) / "output",
                    bms=["dt"],
                    test_name="star-sim-backbone-matrix",
                    parallel=1,
                ),
                0,
            )
            with (Path(tmpdir) / "output" / "by-load" / "100G-20%" / "traffic-demand-matrix.csv").open(
                newline="", encoding="ascii"
            ) as handle:
                rows = list(csv.DictReader(handle))
            self.assertEqual({row["variant"] for row in rows}, {"raw", "converted"})
            self.assertEqual(
                next(
                    row
                    for row in rows
                    if row["variant"] == "raw" and row["src_port"] == "0" and row["dst_port"] == "1"
                )["demand_gbps"],
                "80",
            )

    def test_flow_size_mismatch_across_bms_fails_load_merge(self):
        module = load_module()
        with tempfile.TemporaryDirectory() as tmpdir:
            root = Path(tmpdir) / "results"
            write_direct_run(root, "dt", "100G-20%", 1)
            bbm = write_direct_run(root, "bbm", "100G-20%", 1)
            write_flows(bbm / "generated" / "generated-traffic-flows.csv", [1, 2, 3])
            output = Path(tmpdir) / "output"
            stdout = io.StringIO()
            with contextlib.redirect_stdout(stdout):
                status = module.run_data_stage(
                    root,
                    output,
                    bms=["dt", "bbm"],
                    test_name="star-sim-backbone-matrix",
                    parallel=2,
                )
            self.assertEqual(status, 1)
            self.assertIn("flow-size mismatch", stdout.getvalue())
            self.assertFalse((output / "by-load" / "100G-20%" / "bm-summary.csv").exists())

    def test_cli_accepts_repeated_and_space_separated_bm_values(self):
        module = load_module()
        args = module.parse_args(
            [
                "--results-root",
                "/tmp/results",
                "--output-dir",
                "/tmp/output",
                "--bm",
                "dt",
                "bbm",
                "--bm",
                "occamy",
                "--parallel",
                "3",
            ]
        )
        self.assertEqual(module._flatten_bm_values(args.bm), ["dt", "bbm", "occamy"])
        self.assertEqual(args.parallel, 3)

    def test_unified_layout_writes_by_load_and_across_load_csvs(self):
        module = load_module()
        with tempfile.TemporaryDirectory() as tmpdir:
            root = Path(tmpdir) / "data" / "runs"
            output = Path(tmpdir) / "data" / "summary"
            for load, offset in (("100G-20%", 1), ("100G-40%", 2)):
                write_direct_run(root, "dt", load, offset)
                write_direct_run(root, "bbm", load, offset)

            self.assertEqual(
                module.run_data_stage(
                    root,
                    output,
                    bms=["dt", "bbm"],
                    test_name="star-sim-backbone-matrix",
                    parallel=2,
                ),
                0,
            )

            for load in ("100G-20%", "100G-40%"):
                self.assertTrue((output / "by-load" / load / "bm-summary.csv").is_file())
            across = output / "across-load" / "bm-summary.csv"
            self.assertTrue(across.is_file())
            with across.open(newline="", encoding="ascii") as handle:
                rows = list(csv.DictReader(handle))
            self.assertEqual(
                [(row["load_label"], row["bm"]) for row in rows],
                [
                    ("100G-20%", "bbm"),
                    ("100G-20%", "dt"),
                    ("100G-40%", "bbm"),
                    ("100G-40%", "dt"),
                ],
            )
            self.assertFalse(list(output.rglob("*.png")))

    def test_canonical_themis_names_are_discovered_and_legacy_names_are_rejected(self):
        module = load_module()
        with tempfile.TemporaryDirectory() as tmpdir:
            root = Path(tmpdir)
            (root / "themis-sbm-o4-i0p125").mkdir()
            (root / "themis-portwise").mkdir()
            (root / "pw-o4-i0p125").mkdir()
            self.assertEqual(
                module._normalise_bms(None, root),
                ["themis-sbm-o4-i0p125"],
            )
            for legacy in ("themis-portwise", "pw-o4-i0p125"):
                with self.subTest(legacy=legacy):
                    with self.assertRaisesRegex(ValueError, "legacy Themis BM names"):
                        module._flatten_bm_values([legacy])

    def test_summary_keeps_final_buffer_counters_with_flow_monitor(self):
        module = load_module()
        with tempfile.TemporaryDirectory() as tmpdir:
            root = Path(tmpdir) / "runs"
            output = Path(tmpdir) / "summary"
            run = write_direct_run(root, "dt", "100G-30%", 7)
            write_flow_monitor(run / "flow-monitor/flow-monitor-star-sim-backbone-matrix.xml", 17, 10)
            self.assertEqual(
                module.run_data_stage(
                    root, output, bms=["dt"], test_name="star-sim-backbone-matrix", parallel=1
                ),
                0,
            )
            with (output / "by-load" / "100G-30%" / "bm-summary.csv").open(
                newline="", encoding="ascii"
            ) as handle:
                row = next(csv.DictReader(handle))
            self.assertEqual(float(row["total_dropped_pkts"]), 7.0)
            self.assertEqual(float(row["sram_dropped_pkts"]), 3.0)
            self.assertEqual(float(row["dram_dropped_pkts"]), 4.0)

    def test_default_discovery_includes_every_bm_with_valid_loads(self):
        module = load_module()
        with tempfile.TemporaryDirectory() as tmpdir:
            root = Path(tmpdir) / "runs"
            output = Path(tmpdir) / "summary"
            write_direct_run(root, "dt", "100G-20%", 1)
            write_direct_run(root, "new-policy", "100G-20%", 1)
            self.assertEqual(
                module.run_data_stage(root, output, test_name="star-sim-backbone-matrix", parallel=1),
                0,
            )
            with (output / "by-load" / "100G-20%" / "bm-summary.csv").open(
                newline="", encoding="ascii"
            ) as handle:
                self.assertEqual([row["bm"] for row in csv.DictReader(handle)], ["dt", "new-policy"])

    def test_invalid_load_directory_is_skipped(self):
        module = load_module()
        with tempfile.TemporaryDirectory() as tmpdir:
            root = Path(tmpdir) / "runs"
            (root / "dt" / "not-a-load").mkdir(parents=True)
            (root / "dt" / "100G-50%").mkdir()
            failed = write_direct_run(root, "dt", "100G-60%", 1)
            (failed / "case.status").write_text("FAILED\n", encoding="ascii")
            self.assertEqual(module.run_data_stage(root, Path(tmpdir) / "summary", parallel=1), 1)

    def test_rebuild_prunes_stale_load_tables_and_keeps_other_files(self):
        module = load_module()
        with tempfile.TemporaryDirectory() as tmpdir:
            root = Path(tmpdir) / "runs"
            output = Path(tmpdir) / "summary"
            write_direct_run(root, "dt", "100G-20%", 1)
            old_run = write_direct_run(root, "dt", "100G-30%", 1)
            self.assertEqual(module.run_data_stage(root, output, parallel=1), 0)
            stale = output / "by-load" / "100G-30%"
            note = stale / "notes.csv"
            note.write_text("keep\n", encoding="ascii")
            old_run.rename(root / "dt" / "archived")
            self.assertEqual(module.run_data_stage(root, output, parallel=1), 0)
            self.assertEqual(list(stale.iterdir()), [note])
            self.assertFalse(list(output.glob(".backbone-*")))
            with (output / "across-load" / "bm-summary.csv").open(newline="") as handle:
                self.assertEqual([row["load_label"] for row in csv.DictReader(handle)], ["100G-20%"])

    def test_failed_load_keeps_previous_successful_summary(self):
        module = load_module()
        with tempfile.TemporaryDirectory() as tmpdir:
            root = Path(tmpdir) / "runs"
            output = Path(tmpdir) / "summary"
            write_direct_run(root, "dt", "100G-20%", 1)
            self.assertEqual(
                module.run_data_stage(
                    root, output, bms=["dt"], test_name="star-sim-backbone-matrix", parallel=1
                ),
                0,
            )
            summary = output / "by-load" / "100G-20%" / "bm-summary.csv"
            previous = summary.read_bytes()
            bad = root / "bbm" / "100G-20%" / "flow-monitor"
            bad.mkdir(parents=True)
            (bad / "flow-monitor-star-sim-backbone-matrix.xml").write_text("<not-xml", encoding="ascii")
            self.assertEqual(
                module.run_data_stage(root, output, test_name="star-sim-backbone-matrix", parallel=1),
                1,
            )
            self.assertEqual(summary.read_bytes(), previous)
            self.assertFalse(list(output.glob(".backbone-*")))


if __name__ == "__main__":
    unittest.main()
