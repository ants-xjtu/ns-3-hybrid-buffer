#!/usr/bin/env python3

import contextlib
import csv
import importlib.util
import io
import sys
import tempfile
import unittest
import xml.etree.ElementTree as ET
from pathlib import Path


REPO_ROOT = Path(__file__).resolve().parents[3]
SCRIPT = REPO_ROOT / "examples/hybrid-buffer/tools/process_traffic_matrix_summary_data.py"


def load_module():
    spec = importlib.util.spec_from_file_location("process_traffic_matrix_summary_data", SCRIPT)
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
                    "total_dropped_pkts": offset,
                    "total_dropped_bytes": offset * 100,
                    "sram_dropped_pkts": offset,
                    "dram_dropped_pkts": offset + 1,
                }
            )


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
            load_dir = output / load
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

    def test_missing_optional_inputs_still_writes_required_csvs(self):
        module = load_module()
        with tempfile.TemporaryDirectory() as tmpdir:
            root = Path(tmpdir) / "results"
            (root / "occamy" / "load-30").mkdir(parents=True)
            output = Path(tmpdir) / "output"
            self.assertEqual(module.run_data_stage(root, output, bms=["occamy"], parallel=1), 0)
            load_dir = output / "load-30"
            self.assertTrue((load_dir / "bm-summary.csv").is_file())
            self.assertTrue((load_dir / "epoch-summary.csv").is_file())
            with (load_dir / "bm-summary.csv").open(newline="", encoding="ascii") as handle:
                rows = list(csv.DictReader(handle))
            self.assertEqual(rows[0]["status"], "OK")
            with (load_dir / "flow-size-cdf.csv").open(newline="", encoding="ascii") as handle:
                self.assertEqual(list(csv.DictReader(handle)), [])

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
            with (Path(tmpdir) / "output" / "100G-20%" / "traffic-demand-matrix.csv").open(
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
            self.assertFalse((output / "100G-20%" / "bm-summary.csv").exists())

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


if __name__ == "__main__":
    unittest.main()
