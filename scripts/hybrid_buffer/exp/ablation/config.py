"""Configuration for the cumulative Parallel/Proactive/Efficiency ablation comparison."""

from __future__ import annotations

from pathlib import Path

import scripts.lib.py.plot.plot as myplot
from scripts.hybrid_buffer.exp.backbone.config import WORKLOADS as BACKBONE_WORKLOADS
from scripts.hybrid_buffer.exp.backbone.config import DEFAULT_DATA_DIR
from scripts.hybrid_buffer.tools.ablation_plot_groups import LOAD_TICKS, comparison_bm_path


DEFAULT_OUTPUT_DIR = Path("figures")
DEFAULT_LOAD = 90.0
DEFAULT_LOADS = LOAD_TICKS

# Figure 17 follows one path through the simulator's ablation cube.
CUMULATIVE_METHOD_ORDER = comparison_bm_path(("spill", "proactive", "bandwidth-aware"))
METHOD_ORDER = CUMULATIVE_METHOD_ORDER[::-1]
_PAPER_LABELS = (
    "DT+Parallel+Proactive+Efficiency (BBM)",
    "DT+Parallel+Proactive",
    "DT+Parallel",
    "DT",
)
METHOD_SPECS = tuple(zip(METHOD_ORDER, _PAPER_LABELS, strict=True))
METHOD_LABELS = dict(METHOD_SPECS)


def line_styles():
    """Use the original line palette and shared markers."""
    return myplot.comparison_line_styles(METHOD_ORDER, skip_first_color=False)
