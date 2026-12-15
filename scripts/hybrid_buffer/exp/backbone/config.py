"""Configuration for the backbone Themis parameter sweep."""

from __future__ import annotations

from pathlib import Path

from scripts.hybrid_buffer.exp.themis_variants import SWAP_INS, SWAP_OUTS


DEFAULT_DATA_DIR = Path("results")
DEFAULT_OUTPUT_DIR = Path("figures")
WORKLOADS = ("sndlib", "mawi-trace")
DEFAULT_THEMIS_KEY = "themis-sbm-o8-i0p25"
ORIGINAL_THEMIS_KEY = "themis"
ORIGINAL_THEMIS_LABEL = "Original Themis"

SRAM_HIT_LOADS = tuple(float(load) for load in range(20, 100, 10))
SRAM_HIT_METRICS = (
    ("overall", r"Overall SRAM Hit (\%)"),
    ("worst-voq", r"Worst-VOQ SRAM Hit (\%)"),
)
SRAM_HIT_LOAD_XLABEL = r"Load (\%)"

# Appendix D.1: original Legacy Themis in the shared-buffer simulator.
# Keep the source method and load grid explicit so the appendix figures cannot
# silently select one of the parameterized Themis result directories.
ORIGINAL_THEMIS_HIT_METHOD = ORIGINAL_THEMIS_KEY
ORIGINAL_THEMIS_HIT_LOADS = SRAM_HIT_LOADS
ORIGINAL_THEMIS_HIT_SERIES = (
    ("average", "Average"),
    ("worst-port", "Worst port"),
)
ORIGINAL_THEMIS_HIT_YLABEL = r"On-Chip Hit Rate (\%)"
ORIGINAL_THEMIS_HIT_XLABEL = SRAM_HIT_LOAD_XLABEL

# Appendix D.2: selected shared-buffer Themis configuration.
SELECTED_THEMIS_HIT_METHOD = DEFAULT_THEMIS_KEY
SELECTED_THEMIS_HIT_LABEL = "Themis-sbm (8/0.25)"
SELECTED_THEMIS_HIT_SERIES = (
    ("original", ORIGINAL_THEMIS_LABEL),
    ("selected", SELECTED_THEMIS_HIT_LABEL),
)

PACKET_LOSS_METRIC = "packet_loss_percent"
PACKET_LOSS_YLABEL = r"Packet Loss Rate (\%)"
LOAD_XLABEL = r"Load(\%)"
