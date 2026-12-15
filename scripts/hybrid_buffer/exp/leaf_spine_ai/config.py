"""Scenario choices; visual settings come from the shared plotting library."""

from pathlib import Path

import scripts.lib.py.plot.plot as myplot
from scripts.hybrid_buffer.exp.themis_variants import SWAP_INS, SWAP_OUTS

DEFAULT_DATA_DIR = Path("results")
DEFAULT_OUTPUT_DIR = Path("figures")
DEFAULT_TOPOLOGY = "8x16x8-400g"
DEFAULT_GROUPS = (16, 32, 64)
DEFAULT_GROUP_SWEEP_GROUPS = (16, 32, 64, 128)
DEFAULT_MESSAGE_SIZES_MB = (128, 256, 512, 1024)
DEFAULT_MESSAGE_SIZE_MB = 256
DEFAULT_THEMIS_KEY = "themis-sbm-o8-i0p25"
LOSS_MESSAGE_SIZES_MB = (32, 64, 128, 256, 512, 1024)
LOSS_METRICS = {
    "average": "average_loss_percent",
    "worst": "worst_loss_percent",
}
# The parameter sweep uses the complete recorded Themis grid.  Keep the
# values in the shared identity module so that directory names, plot labels,
# and cross-workload analysis cannot drift apart.
THEMIS_SWEEP_MESSAGE_SIZES_MB = (32, 64, 128, 256)
THEMIS_SWEEP_SWAP_INS = SWAP_INS
THEMIS_SWEEP_SWAP_OUTS = SWAP_OUTS
THEMIS_SWEEP_METRICS = ("normalized-average", "normalized-max")
METHOD_SPECS = (
    ("bbm", "BBM"),
    ("dt", "DT-Hybrid"),
    ("themis", "Themis"),
    ("occamy", "Occamy-Hybrid"),
    ("pushout", "LQD-Hybrid"),
)
# Loss and CCT comparisons share method order and style identities.
LOSS_METHOD_SPECS = METHOD_SPECS
METRICS = {
    "average": "average_cct_ms",
    "max": "max_cct_ms",
    "normalized-average": "average_cct_ms",
    "normalized-max": "max_cct_ms",
}


def method_styles():
    """Keep the full comparison mapping even when selecting fewer methods."""
    return myplot.comparison_bar_styles(
        tuple(key for key, _ in METHOD_SPECS),
        skip_first_color=False,
    )
