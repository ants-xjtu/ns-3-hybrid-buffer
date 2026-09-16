"""Runtime checks for the single-burst motivation scenarios.

These checks are intentionally opt-in because they run four 1 ms ns-3
simulations.  Enable them with ``MOTIVATION_RUNTIME_TESTS=1``.
"""

import os
from pathlib import Path
import re
import subprocess
import tempfile
import unittest
import xml.etree.ElementTree as ET


ROOT = Path(__file__).resolve().parents[4]
RUNTIME_TESTS_ENABLED = os.environ.get("MOTIVATION_RUNTIME_TESTS") == "1"
RUN_TIMEOUT_SECONDS = 180


SCENARIOS = {
    "star-sim-motivation-01": {
        "windows": (50,) * 8,
        "flow_count": 8,
    },
    "star-sim-motivation-02": {
        "windows": (50,) * 5 + (100,) * 3,
        "flow_count": 8,
    },
    "star-sim-motivation-03": {
        "windows": (120,) * 6,
        "flow_count": 6,
    },
    "star-sim-motivation-04": {
        "windows": (40,) * 8,
        "flow_count": 8,
    },
}


_TIME_RE = re.compile(
    r"^\s*([+-]?(?:\d+(?:\.\d*)?|\.\d+)(?:[eE][+-]?\d+)?)\s*(ps|ns|us|ms|s)\s*$"
)
_NS_PER_UNIT = {
    "ps": 1.0e-3,
    "ns": 1.0,
    "us": 1.0e3,
    "ms": 1.0e6,
    "s": 1.0e9,
}


def _time_to_ns(value):
    """Convert an ns-3 XML time value such as ``+82ns`` to nanoseconds."""

    match = _TIME_RE.match(value or "")
    if match is None:
        raise ValueError(f"invalid FlowMonitor time value: {value!r}")
    return float(match.group(1)) * _NS_PER_UNIT[match.group(2)]


def _flow_stats(xml_path):
    root = ET.parse(xml_path).getroot()
    flow_stats = root.find("FlowStats")
    if flow_stats is None:
        raise AssertionError(f"FlowMonitor XML has no FlowStats: {xml_path}")
    return list(flow_stats.findall("Flow"))


@unittest.skipUnless(
    RUNTIME_TESTS_ENABLED,
    "set MOTIVATION_RUNTIME_TESTS=1 to run ns-3 runtime tests",
)
class MotivationSingleBurstRuntimeTest(unittest.TestCase):
    def test_each_scenario_has_one_explicit_burst_per_flow(self):
        for target, expected in SCENARIOS.items():
            with self.subTest(target=target):
                self._run_and_check(target, expected)

    def _run_and_check(self, target, expected):
        with tempfile.TemporaryDirectory(prefix=f"{target}-") as temporary_directory:
            output_dir = Path(temporary_directory)
            command = [
                str(ROOT / "ns3"),
                "run",
                target,
                "--no-build",
                "--",
                "--bm=dt",
                f"--OutputDir={output_dir}",
            ]
            try:
                completed = subprocess.run(
                    command,
                    cwd=ROOT,
                    stdout=subprocess.PIPE,
                    stderr=subprocess.STDOUT,
                    text=True,
                    timeout=RUN_TIMEOUT_SECONDS,
                    check=False,
                )
            except subprocess.TimeoutExpired as error:
                captured = error.stdout or ""
                if isinstance(captured, bytes):
                    captured = captured.decode(errors="replace")
                self.fail(
                    "single-burst simulation timed out after "
                    f"{RUN_TIMEOUT_SECONDS}s: {' '.join(command)}\n"
                    f"Captured output:\n{captured}"
                )
            if completed.returncode != 0:
                self.fail(
                    "single-burst simulation failed "
                    f"(exit={completed.returncode}): {' '.join(command)}\n"
                    f"Captured output:\n{completed.stdout}"
                )

            xml_files = sorted((output_dir / "flow-monitor").glob("flow-monitor-*.xml"))
            self.assertEqual(
                len(xml_files),
                1,
                f"expected one FlowMonitor XML for {target}, found {xml_files}\n"
                f"Captured output:\n{completed.stdout}",
            )
            xml_path = xml_files[0]
            flows = _flow_stats(xml_path)
            active_flows = [flow for flow in flows if int(flow.attrib.get("txPackets", "0")) > 0]
            self.assertEqual(
                len(active_flows),
                expected["flow_count"],
                f"unexpected active flow count in {xml_path}",
            )

            self.assertEqual(
                len(expected["windows"]),
                expected["flow_count"],
                "scenario expectation must provide one stop window per flow",
            )
            stops_ns = [window * 1_000.0 for window in expected["windows"]]
            observed = []
            for flow in active_flows:
                flow_id = flow.attrib.get("flowId", "?")
                try:
                    first_ns = _time_to_ns(flow.attrib["timeFirstTxPacket"])
                    last_ns = _time_to_ns(flow.attrib["timeLastTxPacket"])
                    tx_packets = int(flow.attrib["txPackets"])
                except (KeyError, ValueError) as error:
                    self.fail(f"invalid FlowMonitor record for flow {flow_id}: {error}")

                matching_stops = [
                    stop_ns for stop_ns in set(stops_ns)
                    if 0 <= stop_ns - last_ns < 1_000.0
                ]
                self.assertEqual(
                    len(matching_stops),
                    1,
                    f"flow {flow_id} does not match exactly one configured stop window",
                )
                stop_ns = matching_stops[0]
                observed.append(stop_ns)

                self.assertGreater(first_ns, 0.0, f"flow {flow_id} starts at zero")
                self.assertLess(
                    first_ns,
                    1_000.0,
                    f"flow {flow_id} first packet is not within the first microsecond",
                )
                self.assertGreaterEqual(last_ns, first_ns, f"flow {flow_id} has reversed TX times")
                self.assertLess(last_ns, stop_ns, f"flow {flow_id} transmits after its stop time")
                self.assertLess(
                    stop_ns - last_ns,
                    1_000.0,
                    f"flow {flow_id} stops more than 1 us before its configured stop",
                )

                expected_packets = round(stop_ns / first_ns)
                self.assertLessEqual(
                    abs(tx_packets - expected_packets),
                    3,
                    f"flow {flow_id} packet count {tx_packets} differs from "
                    f"the expected single-window count {expected_packets}",
                )

            self.assertEqual(
                sorted(observed),
                sorted(stops_ns),
                f"observed stop-window counts differ in {xml_path}",
            )


if __name__ == "__main__":
    unittest.main()
