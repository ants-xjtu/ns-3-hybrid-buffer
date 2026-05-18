#!/usr/bin/env python3

import csv
import importlib.util
import tempfile
import unittest
from pathlib import Path


REPO_ROOT = Path(__file__).resolve().parents[3]
SCRIPT = REPO_ROOT / "examples/hybrid-buffer/tools/summarize_relative_udp_flow_monitor.py"


def load_script_module():
    spec = importlib.util.spec_from_file_location("summarize_relative_udp_flow_monitor", SCRIPT)
    module = importlib.util.module_from_spec(spec)
    assert spec.loader is not None
    spec.loader.exec_module(module)
    return module


class SummarizeRelativeUdpFlowMonitorTest(unittest.TestCase):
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
  <Flow flowId="1" txBytes="100" rxBytes="80" txPackets="10" rxPackets="8" lostPackets="1"/>
  <Flow flowId="2" txBytes="200" rxBytes="150" txPackets="20" rxPackets="15" lostPackets="2"/>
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
                        "lost_packets": 3,
                        "total_dropped_packets": 7,
                        "tx_bytes": 300,
                        "rx_bytes": 230,
                        "total_dropped_bytes": 70,
                        "delivery_ratio": 23 / 30,
                        "drop_rate": 7 / 30,
                    }
                ],
            )


if __name__ == "__main__":
    unittest.main()
