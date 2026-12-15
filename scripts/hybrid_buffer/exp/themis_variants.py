"""Shared identities and comparison order for the recorded Themis grid."""

from __future__ import annotations

import math
import re

SWAP_INS = (0.125, 0.25, 0.5, 1.0)
SWAP_OUTS = (2, 4, 8)
_VARIANT = re.compile(r"themis-sbm-o(\d+(?:p\d+)?)-i(\d+(?:p\d+)?)")


def token(value: float) -> str:
    """Use the result tree's decimal token, e.g. 0.125 becomes 0p125."""
    if not math.isfinite(value) or value <= 0:
        raise ValueError("Themis parameters must be positive and finite")
    return f"{value:g}".replace(".", "p")


def variant_key(swap_in: float, swap_out: float) -> str:
    return f"themis-sbm-o{token(swap_out)}-i{token(swap_in)}"


def parse_variant(key: str) -> tuple[float, float] | None:
    """Return (swap-in, swap-out); original Themis and other BMs return None."""
    match = _VARIANT.fullmatch(key)
    if match is None:
        return None
    swap_out, swap_in = (float(value.replace("p", ".")) for value in match.groups())
    if swap_in <= 0 or swap_out <= 0:
        raise ValueError(f"invalid Themis parameter key: {key}")
    return swap_in, swap_out


def series_specs(swap_in: float) -> tuple[tuple[str, str], ...]:
    """Original first, followed by increasing swap-out at a fixed swap-in."""
    if swap_in not in SWAP_INS:
        raise ValueError(f"swap-in must be one of {SWAP_INS}")
    return (("themis", "Original Themis"),) + tuple(
        (variant_key(swap_in, swap_out), f"Swap-out = {swap_out:g}")
        for swap_out in SWAP_OUTS
    )
