"""Common scenario configuration shared by every experiment."""

from dataclasses import dataclass, field
from typing import Callable, Mapping, Tuple

FIGURE_KINDS = ("buffer", "bandwidth", "drops")
DEFAULT_PEAK_DRAM_BANDWIDTH_BPS = 800e9
DEFAULT_ATTAIN_DRAM_BANDWIDTH_BPS = 720e9


@dataclass(frozen=True)
class ScenarioSpec:
    """Data paths, plot limits, and customizations for one scenario."""

    name: str
    logdir: str
    bms: Tuple[str, ...]
    max_time_s: float
    max_buffer_bytes: int
    max_drops_kb: float
    peak_dram_bandwidth_bps: float = DEFAULT_PEAK_DRAM_BANDWIDTH_BPS
    attain_dram_bandwidth_bps: float = DEFAULT_ATTAIN_DRAM_BANDWIDTH_BPS
    buffer_series: Tuple[str, str] = ("sram", "dram")
    bm_display_names: Mapping[str, str] = field(default_factory=dict)
    customizations: Mapping[Tuple[str, str], Callable] = field(
        default_factory=dict
    )

    @property
    def max_time_us(self) -> float:
        return self.max_time_s * 1e6

    @property
    def max_buffer_mb(self) -> float:
        return self.max_buffer_bytes / 1024 / 1024

    @property
    def peak_dram_bandwidth_gbps(self) -> float:
        return self.peak_dram_bandwidth_bps / 1e9

    @property
    def attain_dram_bandwidth_gbps(self) -> float:
        return self.attain_dram_bandwidth_bps / 1e9
