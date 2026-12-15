from scripts.hybrid_buffer.exp.plotting.drop_markers import annotate_packet_drops


LARGE_DRAM_MAX_BUFFER_MB = 4.5


def customize_dt_buffer(plot, data, scenario):
    # incident_time_us = 16
    # plot.ax.axvline(
    #     incident_time_us,
    #     color="#FFB700",
    #     linestyle="dashed",
    #     linewidth=1.6,
    #     zorder=200,
    # )
    # text_position = (incident_time_us + 10, 3.5)
    # plot.ax.annotate(
    #     r"$t={}\mu$s:"
    #     "\n"
    #     "Queues migrate".format(incident_time_us),
    #     xytext=text_position,
    #     xy=(incident_time_us, 3),
    #     # textcoords="offset points",
    #     ha="left",
    #     va="center",
    #     color="#3F3F3F",
    #     bbox={
    #         "boxstyle": "round,pad=0.3",
    #         "facecolor": "#FFF0B8",
    #         "edgecolor": "#FFB700",
    #         "linewidth": 1.2,
    #         "alpha": 0.5,
    #     },
    #     arrowprops={
    #         "arrowstyle": "->",
    #         "color": "#FFB700",
    #         "linewidth": 1.6,
    #     },
    #     zorder=201,
    # )

    annotate_packet_drops(
        plot,
        data,
        scenario,
        annotation_xytext=(0.3, 0.45),
        max_markers=2,
    )


def customize_large_dram_buffer(plot, data, scenario):
    customize_dt_buffer(plot, data, scenario)
    plot.ax.set_ylim(0, LARGE_DRAM_MAX_BUFFER_MB)


def customize_small_dram_buffer(plot, data, scenario):
    customize_dt_buffer(plot, data, scenario)
