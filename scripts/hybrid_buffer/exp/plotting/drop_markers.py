"""Shared packet-drop markers for buffer-occupancy figures."""

import numpy as np

import scripts.lib.py.plot.plot as myplot


DROP_COLOR = "#A8385E"
DROP_FACE_COLOR = "#ffe6e6"
MAX_DROP_MARKERS = 6


def drop_marker_samples(
    data,
    scenario,
    max_markers=MAX_DROP_MARKERS,
    event_times_us=None,
):
    """Return sparse, visible drop-event samples on the SRAM occupancy curve."""
    if event_times_us is None:
        event_times_us = data["drop_events_us"]
    drop_events_us = np.asarray(event_times_us, dtype=float)
    visible_events_us = drop_events_us[
        (drop_events_us >= 0) & (drop_events_us <= scenario.max_time_us)
    ]
    if visible_events_us.size == 0:
        return np.array([]), np.array([])

    marker_indices = np.unique(
        np.linspace(
            0,
            visible_events_us.size - 1,
            min(max_markers, visible_events_us.size),
            dtype=int,
        )
    )
    marker_times_us = visible_events_us[marker_indices]
    marker_sram_mb = np.interp(
        marker_times_us,
        np.asarray(data["sram_time_us"], dtype=float),
        np.asarray(data["sram_usage_mb"], dtype=float),
    )
    return marker_times_us, marker_sram_mb


def annotate_packet_drops(
    plot,
    data,
    scenario,
    annotation_xytext=(0.03, 0.92),
    annotation_anchor="first",
    annotation_ha="left",
    max_markers=MAX_DROP_MARKERS,
    event_times_us=None,
    annotation_text="Packet Drops",
):
    """Draw red crosses and the shared ``Packet Drops`` callout.

    The arrow targets the first visible cumulative-counter increase.  Runs with
    no drop event are intentionally left unannotated, matching the loss-free
    references in Motivation Scenarios 1 and 2.
    """
    marker_times_us, marker_sram_mb = drop_marker_samples(
        data,
        scenario,
        max_markers=max_markers,
        event_times_us=event_times_us,
    )
    if marker_times_us.size == 0:
        return False
    if annotation_anchor not in {"first", "last"}:
        raise ValueError("annotation_anchor must be 'first' or 'last'")

    anchor_index = 0 if annotation_anchor == "first" else -1

    plot.ax.plot(
        marker_times_us,
        marker_sram_mb,
        color=DROP_COLOR,
        linestyle="none",
        marker=myplot.get_marker_style("x"),
        markersize=12,
        markeredgewidth=4,
        clip_on=True,
        zorder=200,
    )
    plot.ax.annotate(
        annotation_text,
        xy=(marker_times_us[anchor_index], marker_sram_mb[anchor_index]),
        xytext=annotation_xytext,
        textcoords="axes fraction",
        ha=annotation_ha,
        va="top",
        color=DROP_COLOR,
        bbox={
            "boxstyle": "round,pad=0.3",
            "facecolor": DROP_FACE_COLOR,
            "edgecolor": DROP_COLOR,
            "linewidth": 1.2,
            "alpha": 0.8,
        },
        arrowprops={
            "arrowstyle": "->",
            "color": DROP_COLOR,
            "linewidth": 1.6,
        },
        annotation_clip=True,
        zorder=201,
    )
    return True
