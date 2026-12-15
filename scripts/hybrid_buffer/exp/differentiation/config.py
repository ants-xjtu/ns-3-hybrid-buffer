"""Configuration for the differentiation scenario."""

from scripts.hybrid_buffer.exp.plotting.config import ScenarioSpec
from scripts.hybrid_buffer.exp.differentiation.buffer import customize_dt_buffer
from scripts.hybrid_buffer.exp.differentiation.buffer import customize_small_dram_buffer
from scripts.hybrid_buffer.exp.differentiation.buffer import customize_large_dram_buffer


SCENARIO = ScenarioSpec(
    name="differentiation",
    logdir="motivation_2",
    bms=("dt", "small_dram", "large_dram", "bbm"),
    max_time_s=300e-6,
    max_buffer_bytes=4 * 1024 * 1024,
    max_drops_kb=750,
    bm_display_names={
        "dt": "BM1",
        "small_dram": "BM2",
        "large_dram": "BM3",
        "bbm": "BBM",
    },
    customizations={
        ("buffer", "dt"): customize_dt_buffer,
        ("buffer", "small_dram"): customize_small_dram_buffer,
        ("buffer", "large_dram"): customize_large_dram_buffer,
    }
)


CROSSCHECK_CONFIG = {'number': 2, 'name': 'differentiation', 'origin_us': 0, 'window_us': 300, 'ticks_us': (0, 100, 200), 'compact_ticks': True, 'notes': 'Declared software ON origin is 0 us for all groups; packet serialization and forwarding delay are preserved.'}

PORT_UTILIZATION_CONFIG = {
    'name': 'differentiation',
    'logdir': 'motivation_2',
    'active_ports': (0, 1),
    'window_us': 307.2,
    'ticks_us': (0, 75, 150, 225, 300),
    "overlay_window_us": {0: 250, 1: 300},
    "capture_window": "all",
    "utilization_window": "backlogged",
    "methods": (('bbm', 'BBM'), ('dt', 'BM1'), ('small_dram', 'BM2'), ('large_dram', 'BM3')),
}
