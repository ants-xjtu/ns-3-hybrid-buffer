#!/usr/bin/env python3

import contextlib
import csv
import importlib.util
import io
import math
import tempfile
import sys
import unittest
import xml.etree.ElementTree as ET
from pathlib import Path


REPO_ROOT = Path(__file__).resolve().parents[3]
SCRIPT = REPO_ROOT / "examples/hybrid-buffer/tools/process_backbone_summary_data.py"


def load_module():
    spec = importlib.util.spec_from_file_location("process_backbone_summary_data", SCRIPT)
    module = importlib.util.module_from_spec(spec)
    sys.modules[spec.name] = module
    assert spec.loader is not None
    spec.loader.exec_module(module)
    return module


def write_flow_csv(path: Path, rows: list[tuple[int, int, int]]) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    with path.open("w", newline="", encoding="ascii") as handle:
        writer = csv.DictWriter(handle, fieldnames=("src_port", "dst_port", "flow_size_bytes"))
        writer.writeheader()
        for src, dst, size in rows:
            writer.writerow({"src_port": src, "dst_port": dst, "flow_size_bytes": size})


def write_flow_monitor(path: Path, tx_packets: int, rx_packets: int) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    root = ET.Element("FlowMonitor")
    stats = ET.SubElement(root, "FlowStats")
    ET.SubElement(
        stats,
        "Flow",
        flowId="1",
        txBytes=str(tx_packets * 100),
        rxBytes=str(rx_packets * 100),
        txPackets=str(tx_packets),
        rxPackets=str(rx_packets),
        lostPackets="0",
    )
    ET.ElementTree(root).write(path, encoding="ascii")


def write_tm_stats(path: Path, sram: list[int], dram: list[int], drop: int) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    fields = (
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
    )
    with path.open("w", newline="", encoding="ascii") as handle:
        writer = csv.DictWriter(handle, fieldnames=fields)
        writer.writeheader()
        for index, (sram_value, dram_value) in enumerate(zip(sram, dram, strict=True)):
            writer.writerow(
                {
                    "time": f"0.{index + 1}",
                    "sram_buffered_bytes": sram_value,
                    "sram_buffered_pkts": 0,
                    "dram_buffered_bytes": dram_value,
                    "dram_buffered_pkts": 0,
                    "total_buffered_bytes": sram_value + dram_value,
                    "total_buffered_pkts": 0,
                    "total_dropped_bytes": drop,
                    "total_dropped_pkts": drop,
                    "sram_dropped_pkts": drop,
                    "sram_dropped_bytes": drop,
                    "dram_dropped_pkts": drop + 1,
                    "dram_dropped_bytes": drop + 1,
                    "aqm_dropped_pkts": 0,
                    "aqm_dropped_bytes": 0,
                }
            )


def write_wcache(path: Path, values: list[int]) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    fields = (
        "time",
        "free_wbuffer_buffers",
        "free_wbuffer_bytes",
        "allocated_wbuffer_buffers",
        "allocated_wbuffer_bytes",
    )
    with path.open("w", newline="", encoding="ascii") as handle:
        writer = csv.DictWriter(handle, fieldnames=fields)
        writer.writeheader()
        for index, value in enumerate(values):
            writer.writerow(
                {
                    "time": f"0.{index + 1}",
                    "free_wbuffer_buffers": 0,
                    "free_wbuffer_bytes": 0,
                    "allocated_wbuffer_buffers": 0,
                    "allocated_wbuffer_bytes": value,
                }
            )


def write_voq_stats(path: Path, rows: list[dict[str, object]], fields=None) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    if fields is None:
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


def write_run(root: Path, bm: str, load: int, flow_sizes: list[int], offset: int) -> None:
    run = root / bm / f"{load}%"
    test_name = "star-sim-backbone-trace"
    write_flow_monitor(run / "flow-monitor" /
                       f"flow-monitor-{test_name}.xml", 10 + offset, 9 + offset)
    write_tm_stats(run / f"tm-stats-{test_name}.csv",
                   [100 + offset, 200 + offset], [1000, 1200], offset)
    write_wcache(run / "wbuffer" / f"wcache-usage-{test_name}.csv", [50 + offset, 60 + offset])
    write_voq_stats(
        run / "stats" / f"voq-stats-{test_name}.csv",
        [
            {
                "time": "0.1",
                "port": 0,
                "priority": 0,
                "voq_id": 0,
                "total_buffered_pkts": 0,
                "sram_unique_dequeue_pkts": 8 + offset,
                "dram_unique_dequeue_pkts": 2,
            },
            {
                "time": "0.1",
                "port": 1,
                "priority": 1,
                "voq_id": 1,
                "total_buffered_pkts": 0,
                "sram_unique_dequeue_pkts": 2 + offset,
                "dram_unique_dequeue_pkts": 1,
            },
        ],
    )
    (run / f"tm-congested-voq-{test_name}.csv").write_text(
        "time,congested_voq_count\n0.1,1\n0.1,3\n0.2,2\n",
        encoding="ascii",
    )
    write_flow_csv(
        run / "generated" / "generated-traffic-flows.csv",
        [(0, 1, flow_sizes[0]), (1, 2, flow_sizes[1])],
    )


class PcapTraceSummaryDataTest(unittest.TestCase):
    def test_summary_only_writes_the_selected_bms_without_auxiliary_tables(self):
        module = load_module()
        with tempfile.TemporaryDirectory() as tmpdir:
            root = Path(tmpdir) / "runs"
            full = Path(tmpdir) / "full"
            flat = Path(tmpdir) / "flat"
            for load in (100, 20):
                for bm in ("bbm", "dt", "themis"):
                    write_run(root, bm, load, [120, 240], load)
            args = ["--results-root", str(root), "--bm", "themis", "bbm", "--parallel", "2",
                    "--segment-us", "400", "--link-gbps", "50"]
            self.assertEqual(module.main([*args, "--output-dir", str(full)]), 0)
            # An unusable auxiliary trace must not affect BM-only aggregation.
            (root / "bbm/20%/tm-congested-voq-star-sim-backbone-trace.csv").write_text(
                "time,congested_voq_count\ninvalid,invalid\n", encoding="ascii"
            )
            self.assertEqual(module.main([*args, "--output-dir", str(flat), "--summary-only"]), 0)
            self.assertEqual(list(flat.iterdir()), [flat / "bm-summary.csv"])
            self.assertEqual((flat / "bm-summary.csv").read_bytes(),
                             (full / "across-load/bm-summary.csv").read_bytes())

    def test_hit_rate_summary_is_packet_weighted_and_keeps_each_voq(self):
        module = load_module()
        with tempfile.TemporaryDirectory() as tmpdir:
            root = Path(tmpdir) / "results"
            output = Path(tmpdir) / "summary"
            write_run(root, "themis", 20, [100, 200], 0)
            write_voq_stats(
                root / "themis" / "20%" / "stats" /
                "voq-stats-star-sim-backbone-trace.csv",
                [
                    {
                        "time": "0.1",
                        "port": 0,
                        "priority": 0,
                        "voq_id": 7,
                        "total_buffered_pkts": 0,
                        "sram_unique_dequeue_pkts": 10,
                        "dram_unique_dequeue_pkts": 2,
                    },
                    {
                        "time": "0.1",
                        "port": 1,
                        "priority": 0,
                        "voq_id": 8,
                        "total_buffered_pkts": 0,
                        "sram_unique_dequeue_pkts": 90,
                        "dram_unique_dequeue_pkts": 0,
                    },
                ],
            )

            self.assertEqual(
                module.run_data_stage(
                    root,
                    output,
                    total_us=1000,
                    input_bin_us=10,
                    link_gbps=100.0,
                    bms=["themis"],
                    test_name="star-sim-backbone-trace",
                    port_count=4,
                    parallel=1,
                ),
                0,
            )

            with (output / "by-load" / "20%" / "bm-summary.csv").open(
                newline="", encoding="ascii"
            ) as handle:
                summary = list(csv.DictReader(handle))
            self.assertEqual(summary[0]["sram_unique_dequeue_pkts"], "100")
            self.assertEqual(summary[0]["dram_unique_dequeue_pkts"], "2")
            self.assertEqual(summary[0]["sram_hit_rate"], "0.98")
            self.assertEqual(summary[0]["worst_port_sram_hit_rate"], "0.8")
            self.assertEqual(summary[0]["hit_rate_status"], "ok")
            self.assertEqual(summary[0]["observed_voq_count"], "2")
            with (output / "across-load/bm-summary.csv").open(newline="", encoding="ascii") as handle:
                self.assertEqual(list(csv.DictReader(handle)), summary)

            with (output / "by-load" / "20%" / "voq-hit-rate-summary.csv").open(
                newline="", encoding="ascii"
            ) as handle:
                rows = list(csv.DictReader(handle))
            self.assertEqual(
                [(row["port"], row["sram_unique_dequeue_pkts"], row["sram_hit_rate"])
                 for row in rows],
                [("0", "10", "0.8"), ("1", "90", "1.0")],
            )

    def test_voq_only_run_and_old_or_missing_columns_are_retained(self):
        module = load_module()
        with tempfile.TemporaryDirectory() as tmpdir:
            root = Path(tmpdir) / "results"
            output = Path(tmpdir) / "summary"
            old_run = root / "bbm" / "20%" / "stats"
            write_voq_stats(
                old_run / "voq-stats-star-sim-backbone-trace.csv",
                [
                    {
                        "time": "0.1",
                        "port": 2,
                        "priority": 3,
                        "vod_id": 17,
                        "total_buffered_pkts": 0,
                        "sram_unique_dequeue_pkts": 2,
                        "dram_unique_dequeue_pkts": 1,
                    }
                ],
                fields=(
                    "time",
                    "port",
                    "priority",
                    "vod_id",
                    "total_buffered_pkts",
                    "sram_unique_dequeue_pkts",
                    "dram_unique_dequeue_pkts",
                ),
            )
            missing_run = root / "bbm" / "40%" / "stats"
            write_voq_stats(
                missing_run / "voq-stats-star-sim-backbone-trace.csv",
                [
                    {
                        "time": "0.1",
                        "port": 1,
                        "priority": 2,
                        "voq_id": 9,
                        "total_buffered_pkts": 0,
                        "sram_unique_dequeue_pkts": 4,
                    }
                ],
                fields=(
                    "time",
                    "port",
                    "priority",
                    "voq_id",
                    "total_buffered_pkts",
                    "sram_unique_dequeue_pkts",
                ),
            )

            self.assertEqual(
                module.run_data_stage(
                    root,
                    output,
                    total_us=1000,
                    input_bin_us=10,
                    link_gbps=100.0,
                    bms=["bbm"],
                    test_name="star-sim-backbone-trace",
                    port_count=4,
                    parallel=1,
                ),
                0,
            )

            with (output / "by-load" / "20%" / "bm-summary.csv").open(
                newline="", encoding="ascii"
            ) as handle:
                old_summary = list(csv.DictReader(handle))[0]
            self.assertEqual(old_summary["sram_unique_dequeue_pkts"], "2")
            self.assertEqual(old_summary["dram_unique_dequeue_pkts"], "1")
            self.assertEqual(old_summary["sram_hit_rate"], "0.6666666666666666")
            self.assertEqual(old_summary["worst_port_sram_hit_rate"], old_summary["sram_hit_rate"])
            self.assertEqual(old_summary["hit_rate_status"], "ok")

            with (output / "by-load" / "40%" / "bm-summary.csv").open(
                newline="", encoding="ascii"
            ) as handle:
                missing_summary = list(csv.DictReader(handle))[0]
            self.assertEqual(missing_summary["sram_unique_dequeue_pkts"], "")
            self.assertEqual(missing_summary["dram_unique_dequeue_pkts"], "")
            self.assertEqual(missing_summary["hit_rate_status"], "missing_columns")
            self.assertTrue(math.isnan(float(missing_summary["worst_port_sram_hit_rate"])))
            self.assertTrue((output / "by-load" / "40%" / "voq-hit-rate-summary.csv").is_file())

    def test_unified_layout_writes_by_load_and_across_load_summary(self):
        module = load_module()
        with tempfile.TemporaryDirectory() as tmpdir:
            root = Path(tmpdir) / "results"
            output = Path(tmpdir) / "summary"
            # Deliberately create the loads in reverse order.  The merged
            # summary must use numeric load order, not filesystem/completion
            # order.
            for load in (100, 20):
                write_run(root, "dt", load, [900 + load, 1000 + load], 2 + load)
                write_run(root, "bbm", load, [100 + load, 300 + load], load)

            status = module.run_data_stage(
                root,
                output,
                total_us=1000,
                input_bin_us=10,
                link_gbps=100.0,
                bms=["dt", "bbm"],
                test_name="star-sim-backbone-trace",
                port_count=4,
                parallel=2,
            )
            self.assertEqual(status, 0)

            for load in (20, 100):
                load_dir = output / "by-load" / f"{load}%"
                self.assertTrue((load_dir / "bm-summary.csv").is_file())
                self.assertEqual(len(list(load_dir.glob("*.csv"))), 8)

            across_path = output / "across-load" / "bm-summary.csv"
            self.assertTrue(across_path.is_file())
            with across_path.open(newline="", encoding="ascii") as handle:
                rows = list(csv.DictReader(handle))
            self.assertEqual(
                [(row["run_name"], row["bm"]) for row in rows],
                [("20%", "bbm"), ("20%", "dt"), ("100%", "bbm"), ("100%", "dt")],
            )
            self.assertEqual(
                list(rows[0]),
                list(module.SUMMARY_FIELDS),
            )
            self.assertFalse(list(output.rglob("*.png")))
            self.assertFalse(list(output.rglob("*.pdf")))

    def test_processes_each_load_and_bm_and_writes_only_sorted_csv_data(self):
        module = load_module()
        with tempfile.TemporaryDirectory() as tmpdir:
            root = Path(tmpdir) / "results"
            output = Path(tmpdir) / "summary-data"
            for load in (20, 40):
                # bbm sorts before dt, so its flow CSV is the deterministic
                # representative even when its values differ from dt.
                write_run(root, "dt", load, [900 + load, 1000 + load], 2 + load)
                write_run(root, "bbm", load, [100 + load, 300 + load], load)

            stdout = io.StringIO()
            with contextlib.redirect_stdout(stdout):
                status = module.run_data_stage(
                    root,
                    output,
                    total_us=1000,
                    input_bin_us=10,
                    link_gbps=100.0,
                    bms=["dt", "bbm"],
                    test_name="star-sim-backbone-trace",
                    port_count=4,
                    parallel=2,
                )
            self.assertEqual(status, 0)
            self.assertIn("[data-task]", stdout.getvalue())
            self.assertIn("[data-summary] status=done", stdout.getvalue())

            for load in (20, 40):
                load_dir = output / "by-load" / f"{load}%"
                self.assertEqual(
                    {
                        path.name
                        for path in load_dir.iterdir()
                    },
                    {
                        "bm-summary.csv",
                        "buffer-usage-timeseries.csv",
                        "congested-voq-timeseries.csv",
                        "flow-size-cdf.csv",
                        "flow-size-summary.csv",
                        "traffic-demand-matrix.csv",
                        "hotspot-share-distribution.csv",
                        "voq-hit-rate-summary.csv",
                    },
                )
                self.assertFalse(list(load_dir.rglob("*.png")))
                self.assertFalse(list(load_dir.rglob("*.pdf")))

                with (load_dir / "bm-summary.csv").open(newline="", encoding="ascii") as handle:
                    summary = list(csv.DictReader(handle))
                self.assertEqual([row["bm"] for row in summary], ["bbm", "dt"])
                self.assertEqual(float(summary[0]["total_dropped_pkts"]), 1.0)
                self.assertEqual(float(summary[0]["peak_sram_buffered_bytes"]), float(200 + load))
                self.assertEqual(summary[0]["sram_unique_dequeue_pkts"], str(10 + 2 * load))
                self.assertEqual(summary[0]["dram_unique_dequeue_pkts"], "3")
                self.assertEqual(summary[0]["observed_voq_count"], "2")

                with (load_dir / "voq-hit-rate-summary.csv").open(
                    newline="", encoding="ascii"
                ) as handle:
                    hit_rows = list(csv.DictReader(handle))
                self.assertEqual(list(hit_rows[0]), list(module.VOQ_HIT_RATE_FIELDS))
                self.assertEqual(
                    [(row["bm"], row["port"], row["priority"]) for row in hit_rows],
                    [("bbm", "0", "0"), ("bbm", "1", "1"),
                     ("dt", "0", "0"), ("dt", "1", "1")],
                )

                with (load_dir / "buffer-usage-timeseries.csv").open(
                    newline="", encoding="ascii"
                ) as handle:
                    usage = list(csv.DictReader(handle))
                self.assertTrue({"dram", "sram", "total", "wcache"}.issubset(
                    {row["usage_key"] for row in usage}
                ))
                self.assertAlmostEqual(
                    float(next(row["value"] for row in usage if row["usage_key"] == "dram")),
                    1000.0,
                )

                with (load_dir / "congested-voq-timeseries.csv").open(
                    newline="", encoding="ascii"
                ) as handle:
                    voq = list(csv.DictReader(handle))
                self.assertEqual(
                    [(row["bm"], row["time"], row["congested_voq_count"]) for row in voq[:3]],
                    [("bbm", "0.0", "0"), ("bbm", "0.1", "3"), ("bbm", "0.2", "2")],
                )

                with (load_dir / "flow-size-summary.csv").open(
                    newline="", encoding="ascii"
                ) as handle:
                    flow_summary = list(csv.DictReader(handle))
                self.assertEqual(flow_summary[0]["flow_count"], "2")
                self.assertEqual(flow_summary[0]["avg_flow_size_bytes"], f"{200 + load}.0")
                self.assertEqual(flow_summary[0]["p99_flow_size_bytes"], str(300 + load))

                with (load_dir / "flow-size-cdf.csv").open(newline="", encoding="ascii") as handle:
                    cdf = list(csv.DictReader(handle))
                self.assertEqual(
                    [(row["flow_size_bytes"], row["cdf_percent"]) for row in cdf],
                    [(str(100 + load), "50.0"), (str(300 + load), "100.0")],
                )

                with (load_dir / "traffic-demand-matrix.csv").open(
                    newline="", encoding="ascii"
                ) as handle:
                    matrix = list(csv.DictReader(handle))
                self.assertEqual(len(matrix), 16)
                self.assertEqual(
                    next(
                        row
                        for row in matrix
                        if row["src_port"] == "0" and row["dst_port"] == "1"
                    )["demand_bytes"],
                    str(100 + load),
                )

                with (load_dir / "hotspot-share-distribution.csv").open(
                    newline="", encoding="ascii"
                ) as handle:
                    hotspot = list(csv.DictReader(handle))
                self.assertEqual(hotspot[0]["port_index"], "2")
                self.assertEqual(hotspot[-1]["port_index"], "3")

            # A second run must produce byte-identical CSVs despite process
            # completion order being nondeterministic.
            first = {
                path.relative_to(output): path.read_bytes()
                for path in output.rglob("*.csv")
            }
            self.assertEqual(
                module.run_data_stage(
                    root,
                    output,
                    total_us=1000,
                    input_bin_us=10,
                    link_gbps=100.0,
                    bms=["bbm", "dt"],
                    test_name="star-sim-backbone-trace",
                    port_count=4,
                    parallel=2,
                ),
                0,
            )
            second = {
                path.relative_to(output): path.read_bytes()
                for path in output.rglob("*.csv")
            }
            self.assertEqual(first, second)

    def test_worker_failure_is_reported_with_nonzero_status(self):
        module = load_module()
        with tempfile.TemporaryDirectory() as tmpdir:
            root = Path(tmpdir) / "results"
            run = root / "bbm" / "20%"
            run.mkdir(parents=True)
            (run / "flow-monitor" / "flow-monitor-star-sim-backbone-trace.xml").parent.mkdir()
            (run / "flow-monitor" / "flow-monitor-star-sim-backbone-trace.xml").write_text(
                "<not-xml",
                encoding="ascii",
            )
            stdout = io.StringIO()
            with contextlib.redirect_stdout(stdout):
                status = module.run_data_stage(
                    root,
                    Path(tmpdir) / "output",
                    total_us=1000,
                    input_bin_us=10,
                    link_gbps=100.0,
                    bms=["bbm"],
                    test_name="star-sim-backbone-trace",
                    parallel=2,
                )
            self.assertEqual(status, 1)
            self.assertIn("status=failed", stdout.getvalue())
            self.assertIn("[data-summary] status=failed", stdout.getvalue())

    def test_generated_matrix_preserves_silent_ports(self):
        module = load_module()
        with tempfile.TemporaryDirectory() as tmpdir:
            root = Path(tmpdir) / "runs"
            output = Path(tmpdir) / "summary"
            write_run(root, "dt", 20, [100, 200], 0)
            self.assertEqual(
                module.run_data_stage(
                    root,
                    output,
                    total_us=1000,
                    input_bin_us=10,
                    link_gbps=100.0,
                    bms=["dt"],
                    test_name="star-sim-backbone-trace",
                    port_count=4,
                    parallel=1,
                ),
                0,
            )
            load_dir = output / "by-load" / "20%"
            with (load_dir / "traffic-demand-matrix.csv").open(newline="", encoding="ascii") as handle:
                matrix = list(csv.DictReader(handle))
            self.assertEqual(len(matrix), 16)
            with (load_dir / "hotspot-share-distribution.csv").open(
                newline="", encoding="ascii"
            ) as handle:
                hotspot = list(csv.DictReader(handle))
            self.assertEqual(len(hotspot), 4)
            self.assertEqual({row["port_index"] for row in hotspot}, {"0", "1", "2", "3"})


if __name__ == "__main__":
    unittest.main()
