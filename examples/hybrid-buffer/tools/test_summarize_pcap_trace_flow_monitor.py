#!/usr/bin/env python3

import argparse
import csv
import importlib.util
import tempfile
import unittest
from pathlib import Path


REPO_ROOT = Path(__file__).resolve().parents[3]
SCRIPT = REPO_ROOT / "examples/hybrid-buffer/tools/summarize_pcap_trace_flow_monitor.py"


def load_script_module():
    spec = importlib.util.spec_from_file_location("summarize_pcap_trace_flow_monitor", SCRIPT)
    module = importlib.util.module_from_spec(spec)
    assert spec.loader is not None
    spec.loader.exec_module(module)
    return module


class SummarizeRelativeUdpFlowMonitorTest(unittest.TestCase):
    def test_tx_denominator_only_uses_flow_stats_and_keeps_integer_precision(self):
        module = load_script_module()
        with tempfile.TemporaryDirectory() as tmpdir:
            path = Path(tmpdir) / "flow-monitor.xml"
            path.write_text(
                '<FlowMonitor><FlowStats><Flow txPackets="9007199254740993" lostPackets="2"/>'
                '<Flow txPackets="4"/></FlowStats>'
                '<Ipv4FlowClassifier><Flow txPackets="100"/></Ipv4FlowClassifier></FlowMonitor>'
            )
            self.assertEqual(module.transmitted_packets(path), 9007199254740997)
            with self.assertRaisesRegex(ValueError, "lostPackets must be zero"):
                module.summarize_flow_monitor(path)

    def test_tx_denominator_rejects_incomplete_or_invalid_counters(self):
        module = load_script_module()
        with tempfile.TemporaryDirectory() as tmpdir:
            path = Path(tmpdir) / "flow-monitor.xml"
            for flow in ("", "<Flow/>", '<Flow txPackets="0"/>', '<Flow txPackets="1.5"/>',
                         '<Flow txPackets="8"/><Flow txPackets="-1"/>'):
                with self.subTest(flow=flow), self.assertRaisesRegex(ValueError, path.name):
                    path.write_text(f"<FlowMonitor><FlowStats>{flow}</FlowStats></FlowMonitor>")
                    module.transmitted_packets(path)

    def test_bm_filter_accepts_only_canonical_themis_sbm_names(self):
        module = load_script_module()

        canonical = "themis-sbm-o16-i0p125"
        self.assertEqual(module.parse_bm_filter(canonical), [canonical])
        for legacy in ("themis-portwise", "pw-o4-i0p125"):
            with self.subTest(legacy=legacy):
                with self.assertRaises(argparse.ArgumentTypeError):
                    module.parse_bm_filter(legacy)

    def test_collect_rows_sums_all_flows(self):
        module = load_script_module()
        with tempfile.TemporaryDirectory() as tmpdir:
            root = Path(tmpdir)
            flow_dir = root / "pushout" / "40g-1ms" / "flow-monitor"
            flow_dir.mkdir(parents=True)
            xml_path = flow_dir / f"flow-monitor-{module.TEST_NAME}.xml"
            xml_path.write_text(
                """<FlowMonitor>
<FlowStats>
  <Flow flowId="1" txBytes="100" rxBytes="80" txPackets="10" rxPackets="8" lostPackets="0"/>
  <Flow flowId="2" txBytes="200" rxBytes="150" txPackets="20" rxPackets="15" lostPackets="0"/>
</FlowStats>
</FlowMonitor>
""",
                encoding="ascii",
            )

            rows = module.collect_rows(root, 1)
            self.assertEqual(
                rows,
                [
                    {
                        "bm": "pushout",
                        "gbps": 40,
                        "tx_packets": 30,
                        "rx_packets": 23,
                        "lost_packets": 0,
                        "total_dropped_packets": 7,
                        "tx_bytes": 300,
                        "rx_bytes": 230,
                        "total_dropped_bytes": 70,
                        "delivery_ratio": 23 / 30,
                        "drop_rate": 7 / 30,
                    }
                ],
            )

    def test_collect_rows_rejects_nonzero_lost_packets(self):
        module = load_script_module()
        with tempfile.TemporaryDirectory() as tmpdir:
            root = Path(tmpdir)
            flow_dir = root / "pushout" / "40g-1ms" / "flow-monitor"
            flow_dir.mkdir(parents=True)
            xml_path = flow_dir / f"flow-monitor-{module.TEST_NAME}.xml"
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
                module.collect_rows(root, 1)


if __name__ == "__main__":
    unittest.main()
