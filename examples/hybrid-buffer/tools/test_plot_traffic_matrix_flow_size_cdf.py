#!/usr/bin/env python3

import csv
import importlib.util
import tempfile
import unittest
from pathlib import Path


REPO_ROOT = Path(__file__).resolve().parents[3]
SCRIPT = REPO_ROOT / "examples/hybrid-buffer/tools/plot_traffic_matrix_flow_size_cdf.py"


def load_module():
    spec = importlib.util.spec_from_file_location("traffic_matrix_flow_size_cdf", SCRIPT)
    module = importlib.util.module_from_spec(spec)
    assert spec.loader is not None
    spec.loader.exec_module(module)
    return module


class FlowSizeCdfTest(unittest.TestCase):
    def test_collects_one_representative_per_rate_load(self):
        module = load_module()
        with tempfile.TemporaryDirectory() as tmpdir:
            root = Path(tmpdir)
            for bm in ("bbm", "themis"):
                path = root / "scenario" / bm / "100G-90%" / "generated-traffic-flows.csv"
                path.parent.mkdir(parents=True)
                with path.open("w", newline="", encoding="ascii") as handle:
                    writer = csv.DictWriter(handle, fieldnames=["flow_size_bytes"])
                    writer.writeheader()
                    writer.writerows([{"flow_size_bytes": "100"}, {"flow_size_bytes": "300"}])

            self.assertEqual(module.collect_flow_sizes(root), {"100G-90%": [100, 300]})
            self.assertEqual(module.percentile_99([100, 200, 300]), 300)


if __name__ == "__main__":
    unittest.main()
