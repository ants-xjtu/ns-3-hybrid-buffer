"""Experimental selections; visual defaults belong to the shared library."""

from scripts.hybrid_buffer.exp.themis_variants import SWAP_INS as _SWAP_INS
from scripts.hybrid_buffer.exp.themis_variants import variant_key

BASELINE = (8, 0.25)
ORIGINAL = "themis"

# This local grid includes the out=16 runs available for backbone and AI
# workloads.  Do not widen the shared ``themis_variants`` grid because other
# sweep figures intentionally use only out=2, 4, and 8.
SWAP_INS = tuple(_SWAP_INS)
SWAP_OUTS = (2, 4, 8, 16)
BACKBONE_EXTRA = tuple((16, inp) for inp in SWAP_INS)
GROUPS = {
    "fixed-in0p25": tuple((out, 0.25) for out in SWAP_OUTS),
    "fixed-out8": tuple((8, inp) for inp in SWAP_INS),
    "fixed-ratio32": ((4, 0.125), BASELINE, (16, 0.5)),
    "varying-ratio": ((2, 1.0), (4, 0.5), BASELINE, (16, 0.125)),
}
PLOTTED_PAIRS = tuple(dict.fromkeys(
    pair for pairs in GROUPS.values() for pair in pairs
))
AI_AVAILABLE = frozenset(
    (out, inp) for out in SWAP_OUTS for inp in SWAP_INS
)
METRICS = ("sndlib-loss", "mawi-loss", "ai64-max-cct")
LABELS = {
    "sndlib-loss": r"Packet Loss Rate (\%)",
    "mawi-loss": r"Packet Loss Rate (\%)",
    "ai64-max-cct": "Normalized CCT",
}
MESSAGE_SIZES = (32, 64, 128, 256)
LOADS = tuple(range(20, 100, 10))
TOPOLOGY = "8x16x8-400g"


def key(pair):
    return variant_key(pair[1], pair[0])


def label(pair):
    if pair == ORIGINAL:
        return "Original Themis"
    return f"{pair[0]:g}/{pair[1]:g}"


def series(group, metric=None):
    pairs = GROUPS[group]
    if metric == "ai64-max-cct":
        pairs = tuple(pair for pair in pairs if pair in AI_AVAILABLE)
    return (ORIGINAL,) + tuple(pairs)


def legend_label(pair, group):
    if pair == ORIGINAL:
        return label(pair)
    return f"Themis-sbm ({label(pair)})"


def normalization_reference(metric):
    return ORIGINAL if metric == "ai64-max-cct" else BASELINE
