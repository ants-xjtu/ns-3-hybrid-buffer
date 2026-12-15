"""Shared comparison order and metric definitions for hardware/software checks."""
# Cross-check styling follows the user's explicit first-two-palette-colors request.
CROSSCHECK_METHODS = ("bbm", "dt")
CROSSCHECK_IMPLEMENTATIONS = (("hw", "-", "-HW"), ("sw", "-", ""))
CROSSCHECK_METRICS = (
    ("sram", "SRAM occupancy", "Occupancy (MB)"),
    ("dram", "DRAM occupancy", "Occupancy (MB)"),
    ("read", "DRAM read bandwidth", "Bandwidth (Gbps)"),
    ("write", "DRAM write bandwidth", "Bandwidth (Gbps)"),
    ("total", "DRAM total bandwidth", "Bandwidth (Gbps)"),
)
