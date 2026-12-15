"""Hybrid-buffer experiment plotting package."""

from pathlib import Path

# Expose the simulator's tools as scripts.hybrid_buffer.tools without putting
# every standalone tool on the process-wide Python import path.
__path__.append(str(Path(__file__).resolve().parents[2] / "examples" / "hybrid-buffer"))
