import os
import filecmp
import copy
import itertools
import io
from pathlib import Path
from contextvars import ContextVar
from contextlib import contextmanager
from functools import wraps
from types import MappingProxyType
import numpy as np
import matplotlib
import matplotlib as mpl
import matplotlib.pyplot as plt
from matplotlib.backends.backend_pdf import PdfFile, RendererPdf
from matplotlib.markers import MarkerStyle
from matplotlib.markers import CapStyle
from matplotlib.markers import JoinStyle
from matplotlib.transforms import Bbox

try:
    from scripts.lib.py.utils import stat as mystat
except ModuleNotFoundError:
    # The copied plotting package does not include the optional statistics
    # helper.  Only CDFPlot needs it, so the experiment plots remain usable.
    mystat = None


markers = ('o', 's', 'x', '>', '+', '*', 'd')

def get_marker_style(marker):
    mstyle = MarkerStyle(
        marker,
        joinstyle=JoinStyle.round,
        capstyle=CapStyle.round,
    )
    # mstyle._joinstyle = 'round'
    # mstyle._capstyle = 'round'
    return mstyle

# colors = (
#     '#a00000', '#00a000',
#     '#5060d0', '#f25900',
#     '#500050', '#ffb700',
#     '#000000', '#808080',
# )
colors = (
    '#A8385E', '#3874B0',
    '#00A000', '#F25900',
    '#500050', '#FFB700',
    '#000000', '#808080',
)

markerstyles = (
    {
        'marker': get_marker_style('o'),
        'markevery': 1,
        'markersize': 15,
        'markerfacecolor': 'White',
    },
    {
        'marker': get_marker_style('s'),
        'markevery': 1,
        'markerfacecolor': 'White',

    },
    {
        'marker': get_marker_style('x'),
        'markevery': 1,

    },
    {
        'marker': get_marker_style('>'),
        'markersize': 15,
        'markevery': 1,

    },
    {
        'marker': get_marker_style('+'),
        'markevery': 1,
        'markersize': 20,
        'markerfacecolor': 'White',
    },
    {
        'marker': get_marker_style('*'),
        'markevery': 1,
        'markersize': 20,
    },
    {
        'marker': get_marker_style('d'),
        'markevery': 1,
        'markersize': 12,
    },
)

fillstyles = [
    {
        'linewidth': 2,
        'facecolor': colors[0],
        'edgecolor': colors[0],
    },
    {
        'linewidth': 2,
        # 'facecolor': '#E1B1B1',
        # 'edgecolor': '#E1B1B1',
        'facecolor': '#A0A0A0',
        'edgecolor': '#A0A0A0',
    },
    {
        'edgecolor': colors[1],
        'linewidth': 2,
        'fill': False,
        'hatch': '////',
    },
    {
        'edgecolor': colors[2],
        'fill': False,
        'linewidth': 2,
        'hatch': '//\\\\',
    },
    {
        'edgecolor': colors[3],
        'fill': False,
        'linewidth': 2,
        'hatch': '--',
    },
    {
        'edgecolor': colors[4],
        'fill': False,
        'linewidth': 2,
        'hatch': '/.',
    },
    {
        'edgecolor': colors[5],
        'fill': False,
        'linewidth': 2,
        'hatch': 'xx',
    },
    {
        'edgecolor': colors[7],
        'fill': False,
        'linewidth': 2,
        'hatch': '..',
    },
]

# Keep comparison styles independent of legacy scenario modules that rebind
# ``colors`` after importing this module.  Mapping proxies also prevent a
# caller from changing the templates used by later comparisons.
INITIAL_COLORS = tuple(colors)
INITIAL_FILLSTYLES = tuple(
    MappingProxyType(copy.deepcopy(style)) for style in fillstyles
)


def comparison_line_styles(series_order, *, skip_first_color=True):
    """Return independent, non-recycling line styles in comparison order."""
    keys = tuple(series_order)
    if len(set(keys)) != len(keys):
        raise ValueError("comparison series must be unique")
    palette = INITIAL_COLORS[1:] if skip_first_color else INITIAL_COLORS
    patterns = ("-",) * len(palette)
    if len(keys) > len(palette):
        raise ValueError("shared comparison line styles exhausted")
    return {
        key: {"color": color, "linestyle": pattern}
        for key, color, pattern in zip(keys, palette, patterns)
    }


def bandwidth_capacity_reference_style():
    """Shared attainable-bandwidth reference used by testbed figures."""
    return {
        "color": "#A8385E",
        "linestyle": "--",
        "linewidth": mpl.rcParams["lines.linewidth"],
        "zorder": 100,
    }


def port_utilization_styles():
    """Shared individual-port, mean, and capacity-reference appearances.

    Resolve the complete BM order so subsets retain their canonical colors,
    even after legacy modules rebind the public ``colors`` variable.
    """
    base = comparison_line_styles(("bbm", "themis", "occamy", "pushout", "dt"))
    width = mpl.rcParams["lines.linewidth"]
    styles = {}
    for method, pattern in (("bbm", "-"), ("dt", "--")):
        common = dict(base[method], linestyle=pattern)
        styles[method] = {
            "port": dict(common, linewidth=width / 2, alpha=0.45, zorder=2),
            "mean": dict(common, linewidth=width, alpha=1, zorder=3),
        }
    styles["reference"] = {
        "color": mpl.rcParams["grid.color"],
        "linestyle": ":",
        "linewidth": mpl.rcParams["grid.linewidth"],
        "alpha": 0.6,
        "zorder": 1,
    }
    return styles


def comparison_bar_styles(method_order, *, skip_first_color=True):
    """Return publication bar styles keyed by the requested method order.

    By default, comparison colors start at the second palette entry. Set
    skip_first_color=False to include the first color. The
    fill, hatch, and line-width pattern comes from the initial shared
    fillstyle sequence, while both face and edge colors are set to the
    comparison color.  Each returned style is a fresh dictionary.

    Args:
        method_order: An iterable of unique, hashable method keys.
        skip_first_color: Whether to omit the first shared palette color.

    Raises:
        ValueError: If method keys repeat or the shared styles cannot cover
            the requested comparison.
        TypeError: If a method key cannot be used as a dictionary key.
    """
    method_keys = tuple(method_order)
    seen = set()
    for key in method_keys:
        try:
            if key in seen:
                raise ValueError(
                    "comparison bar method_order contains duplicate key {!r}".format(
                        key,
                    )
                )
            seen.add(key)
        except TypeError as error:
            raise TypeError(
                "comparison bar method keys must be hashable; got {!r}".format(
                    key,
                )
            ) from error

    palette = INITIAL_COLORS[1:] if skip_first_color else INITIAL_COLORS
    color_count = len(palette)
    too_many_colors = len(method_keys) > color_count
    too_many_fillstyles = len(method_keys) > len(INITIAL_FILLSTYLES)
    if too_many_colors and too_many_fillstyles:
        raise ValueError(
            "comparison bar styles need more palette colors and fillstyles "
            "than are available ({} colors, {} fillstyles)".format(
                color_count,
                len(INITIAL_FILLSTYLES),
            )
        )
    if too_many_colors:
        raise ValueError(
            "comparison bar styles need {} palette colors, "
            "but only {} are available".format(
                len(method_keys),
                color_count,
            )
        )
    if too_many_fillstyles:
        raise ValueError(
            "comparison bar styles need {} fillstyles, but only {} are "
            "available".format(
                len(method_keys),
                len(INITIAL_FILLSTYLES),
            )
        )

    styles = {}
    for key, color, template in zip(
        method_keys,
        palette[:len(method_keys)],
        INITIAL_FILLSTYLES[:len(method_keys)],
    ):
        style = copy.deepcopy(dict(template))
        style['facecolor'] = color
        style['edgecolor'] = color
        styles[key] = style
    return styles


def _format_bar_value(value):
    """Format a finite bar value without adding a scenario-specific unit."""
    return "{:.3g}".format(value)


def _format_relative_change(previous, current):
    """Return the signed relative change used by ``annotate_bar_steps``."""
    if previous == 0:
        return "N/A"
    change = 100.0 * (current - previous) / previous
    if not np.isfinite(change):
        return "N/A"
    if change == 0:
        return "0.0\\%"
    if abs(change) < 0.05:
        return r"$\sim$0\%"
    # The percent sign is escaped because the shared paper style enables
    # TeX rendering for exported figures.
    return "{:+.1f}\\%".format(change)


def annotate_bar_steps(
    ax,
    values,
    module_labels=('P', 'B', 'E'),
    *,
    positions=None,
    reference_max=None,
):
    """Annotate a four-bar incremental ablation comparison.

    ``values`` contains the metric at the starting configuration followed by
    the values after adding each module in ``module_labels``.  The helper
    adds a value label above every bar and a staggered bracket between each
    adjacent pair.  Bracket labels report the signed relative change from the
    previous bar, so a negative value denotes an improvement when lower is
    better.  The function reads the current Matplotlib style and leaves axis
    limits and global style state unchanged.

    Args:
        ax: Matplotlib ``Axes`` receiving the annotations.
        values: One-dimensional finite numeric values, one per bar.
        module_labels: Labels for the modules added between adjacent bars.
        positions: Optional x coordinates for the bars.  Defaults to
            ``range(len(values))``.
        reference_max: Optional positive upper reference shared with another
            panel.  When provided, it must be at least the largest value and
            controls both the bracket anchor and spacing scale.

    Returns:
        A dictionary containing ``ymin``/``ymax`` suggestions for the caller,
        plus the created value labels, step labels, and bracket line artists.

    Raises:
        ValueError: If the values, positions, or module labels have
            incompatible lengths, contain non-finite values, or an invalid
            ``reference_max`` is supplied.
    """
    values = np.asarray(values, dtype=float)
    if values.ndim != 1 or values.size < 2:
        raise ValueError(
            "values must contain at least two entries in one dimension"
        )
    if not np.all(np.isfinite(values)):
        raise ValueError("values must contain only finite numbers")

    module_labels = tuple(module_labels)
    if len(module_labels) != values.size - 1:
        raise ValueError(
            "module_labels must contain one label per adjacent bar pair"
        )
    if any(not isinstance(label, str) or not label for label in module_labels):
        raise ValueError("module_labels must contain non-empty strings")

    if positions is None:
        positions = np.arange(values.size, dtype=float)
    else:
        positions = np.asarray(positions, dtype=float)
        if positions.ndim != 1 or positions.size != values.size:
            raise ValueError("positions must have the same length as values")
        if not np.all(np.isfinite(positions)):
            raise ValueError("positions must contain only finite numbers")

    neutral = mpl.rcParams['axes.labelcolor']
    linewidth = mpl.rcParams['axes.linewidth']
    maximum = float(np.max(values))
    minimum = float(np.min(values))
    if reference_max is not None:
        reference_max = float(reference_max)
        if (not np.isfinite(reference_max) or reference_max <= 0
                or reference_max < maximum):
            raise ValueError(
                "reference_max must be finite, positive, and at least max(values)"
            )
        maximum = reference_max
        # A shared anchor should also provide a shared spacing scale across
        # panels, even when their observed values have different ranges.
        scale = reference_max
    else:
        scale = max(float(np.ptp(values)), float(np.max(np.abs(values))))
    if scale == 0:
        scale = 1.0

    # Keep all brackets above the tallest bar and stagger them to avoid
    # crossing the value labels or one another.  The returned ymax gives the
    # renderer enough data-coordinate headroom after it sets the final ylim.
    bracket_gap = 0.18 * scale
    bracket_step = 0.18 * scale
    bracket_tick = 0.06 * scale
    label_gap = 0.06 * scale
    bracket_tops = maximum + bracket_gap + bracket_step * np.arange(
        values.size - 1,
        dtype=float,
    )

    value_labels = []
    for position, value in zip(positions, values):
        value_labels.append(
            ax.annotate(
                _format_bar_value(value),
                xy=(position, value),
                xytext=(0, 4),
                textcoords='offset points',
                ha='center',
                va='bottom',
                color=neutral,
                annotation_clip=False,
            )
        )

    step_labels = []
    brackets = []
    for index, (module, bracket_y) in enumerate(zip(module_labels, bracket_tops)):
        left = positions[index]
        right = positions[index + 1]
        horizontal = ax.plot(
            (left, right),
            (bracket_y, bracket_y),
            color=neutral,
            linewidth=linewidth,
            clip_on=False,
        )[0]
        left_tick = ax.plot(
            (left, left),
            (bracket_y - bracket_tick, bracket_y),
            color=neutral,
            linewidth=linewidth,
            clip_on=False,
        )[0]
        right_tick = ax.plot(
            (right, right),
            (bracket_y - bracket_tick, bracket_y),
            color=neutral,
            linewidth=linewidth,
            clip_on=False,
        )[0]
        brackets.append((horizontal, left_tick, right_tick))
        step_labels.append(
            ax.annotate(
                "+{}\n{}".format(
                    module,
                    _format_relative_change(values[index], values[index + 1]),
                ),
                xy=((left + right) / 2.0, bracket_y + label_gap),
                ha='center',
                va='bottom',
                color=neutral,
                annotation_clip=False,
            )
        )

    # The labels have two lines and use the current style's font size.  Keep
    # a generous data-coordinate margin above the last bracket so the text
    # remains visible when the caller applies this suggested upper limit.
    ymax = float(bracket_tops[-1] + label_gap + 0.30 * scale)
    return {
        'ymin': min(0.0, minimum),
        'ymax': ymax,
        'value_labels': tuple(value_labels),
        'step_labels': tuple(step_labels),
        'brackets': tuple(brackets),
    }


# dashstyles = (
#     (2, 0),
#     (2, 2),
#     (0.1, 2),
#     (2, 2, 0.1, 2),
#     (2, 2, 0.1, 1.5, 0.1, 2),
# )

dashstyles = (
    {
        'dashes': (2, 0),
    },
    {
        'dashes': (2, 2),
    },
    {
        'dashes': (0.1, 2),
        'linewidth': 5,
    },
    {
        'dashes': (2, 2, 0.1, 2),
    },
    {
        'dashes': (2, 2, 0.1, 1.5, 0.1, 2),
    },
)

# Section 6.1 phase and bandwidth labels; legends retain paper.mplstyle.
TESTBED_ANNOTATION_FONT_SIZE = 28


def testbed_yellow_callout_style():
    """Shared text, box, and arrow styling for testbed event callouts."""
    return {
        "fontsize": TESTBED_ANNOTATION_FONT_SIZE,
        "color": "#806000",
        "bbox": {
            "boxstyle": "round,pad=0.25",
            "facecolor": "#FFF2B2",
            "edgecolor": "#FFB700",
            "linewidth": 1.1,
            "alpha": 0.90,
        },
        "arrowprops": {
            "arrowstyle": "->",
            "color": "#806000",
            "linewidth": 1.4,
        },
    }

style_fname = 'paper.mplstyle'
fixed_canvas_margins = {
    'left': 0.20,
    'right': 0.94,
    'bottom': 0.20,
    'top': 0.95,
}

# This legacy name is retained for scenario adapters and their tests.  It
# mirrors the figure.figsize entry in paper.mplstyle; panel renderers inherit
# the style itself and do not apply a separate panel profile.
PAPER_PANEL_FIGSIZE = tuple(
    mpl.rc_params_from_file(
        os.path.join(os.path.dirname(os.path.realpath(__file__)), style_fname),
        use_default_template=False,
    )['figure.figsize']
)


@contextmanager
def paper_panel_context(enabled=True):
    """Temporarily load the repository's shared paper style.

    The context is retained for compatibility with scenario adapters.  It
    applies no panel-specific values: all rc settings come from
    ``paper.mplstyle`` and are restored when the renderer returns.
    """

    if not enabled:
        yield
        return

    cur_dir = os.path.dirname(os.path.realpath(__file__))
    with mpl.rc_context():
        plt.style.use(os.path.join(cur_dir, style_fname))
        yield


def paper_panel(func):
    """Decorate one renderer with a scoped copy of ``paper.mplstyle``."""

    @wraps(func)
    def render_with_paper_panel(*args, **kwargs):
        with paper_panel_context():
            return func(*args, **kwargs)

    return render_with_paper_panel


def paper_grid(nrows=2, ncols=2):
    """Create a grid with one shared-style canvas per panel.

    Call inside paper_panel_context; sizes scale from paper.mplstyle.
    Constrained layout keeps labels and titles separate without local margins.
    """
    width, height = mpl.rcParams['figure.figsize']
    return plt.subplots(nrows, ncols, squeeze=False,
                        figsize=(width * ncols, height * nrows),
                        layout='constrained')


def wrap_legend_labels(ax, *, width_fraction=1.0):
    """Wrap long additive labels to the shared fixed-canvas plotting width.

    Preserve inherited legend typography and placement, and break before plus
    signs so component names remain intact at publication size.
    """
    legend = ax.get_legend()
    if legend is None:
        return
    ax.figure.canvas.draw()
    renderer = ax.figure.canvas.get_renderer()
    texts = legend.get_texts()
    if not texts:
        return
    overhead = legend.get_window_extent(renderer).width - max(
        text.get_window_extent(renderer).width for text in texts)
    canvas_width = ax.figure.bbox.width * (
        fixed_canvas_margins['right'] - fixed_canvas_margins['left'])
    available = min(ax.get_window_extent(renderer).width, canvas_width) * width_fraction - overhead
    for text in texts:
        label = text.get_text()
        parts = label.split('+')
        lines = [parts[0]]
        for part in parts[1:]:
            candidate = lines[-1] + '+' + part
            width, _, _ = renderer.get_text_width_height_descent(
                candidate, text.get_fontproperties(), ismath=False)
            if width > available:
                lines.append('+' + part)
            else:
                lines[-1] = candidate
        text.set_text('\n'.join(lines))



def comparison_legend(ax, *, handles=None, labels=None, fit_inside=False):
    """Lay out short comparison labels in columns without local overrides.

    Typography, placement, spacing and frame remain inherited from the paper
    style. Long labels retain the default single-column layout.
    """
    if handles is None or labels is None:
        handles, labels = ax.get_legend_handles_labels()
    columns = 2 if len(labels) > 2 else 1
    legend = ax.legend(handles, labels, ncols=columns)
    if fit_inside:
        # Keep the inherited font size; compact handles and spacing to fit.
        for handle_length, column_spacing in ((1.2, 1.0), (0.8, 0.6)):
            legend = ax.legend(handles, labels, ncols=columns, loc="upper center",
                               handlelength=handle_length, columnspacing=column_spacing)
            ax.figure.canvas.draw()
            renderer = ax.figure.canvas.get_renderer()
            if legend.get_window_extent(renderer).width <= ax.get_window_extent(renderer).width * 0.98:
                break
        else:
            legend = ax.legend(handles, labels, ncols=1, loc="upper center")
        return legend
    if columns == 2:
        ax.figure.canvas.draw()
        renderer = ax.figure.canvas.get_renderer()
        if legend.get_window_extent(renderer).width > ax.get_window_extent(renderer).width:
            # Shorten sample lines before falling back to a tall single column.
            legend = ax.legend(handles, labels, ncols=2, handlelength=1.2)
            ax.figure.canvas.draw()
            if legend.get_window_extent(renderer).width > ax.get_window_extent(renderer).width:
                legend = ax.legend(handles, labels, ncols=1)
    return legend


def inside_bar_comparison_legend(ax):
    """Choose one or two legend columns inside axes with minimal bar headroom.

    Preserve row-major method order and inherited typography. Only raise the
    zero-based y limit when a bar beneath the legend needs additional clearance.
    """
    ax.figure.subplots_adjust(**fixed_canvas_margins)
    handles, labels = ax.get_legend_handles_labels()
    bars = [bar for container in ax.containers for bar in container
            if hasattr(bar, 'get_height')]
    maximum = max((bar.get_height() for bar in bars), default=0)
    baseline_upper = maximum * 1.15 if maximum else 1

    def place(columns):
        order = [i for column in range(columns)
                 for i in range(column, len(labels), columns)]
        return ax.legend(
            [handles[i] for i in order], [labels[i] for i in order],
            ncols=columns, loc="upper right", handlelength=1.2,
            columnspacing=0.8, labelspacing=0.3,
        )

    choices = []
    for columns in (1, 2):
        ax.set_ylim(0, baseline_upper)
        legend = place(columns)
        ax.figure.canvas.draw()
        renderer = ax.figure.canvas.get_renderer()
        box = legend.get_window_extent(renderer)
        axes_box = ax.get_window_extent(renderer)
        if box.x0 < axes_box.x0 or box.y0 <= axes_box.y0:
            continue
        fraction = (box.y0 - axes_box.y0) / axes_box.height - 0.025
        under_legend = [bar.get_height() for bar in bars
                        if bar.get_window_extent(renderer).x1 >= box.x0 - 3
                        and bar.get_window_extent(renderer).x0 <= box.x1 + 3]
        upper = max(baseline_upper, max(under_legend, default=0) / fraction)
        choices.append((upper, columns))
    upper, columns = min(choices)
    ax.set_ylim(0, upper)
    return place(columns)


def compact_line_legend(ax):
    """Wrap additive method labels into a compact legend over sparse curves.

    Keep the shared legend typography and automatic placement; wrapping to
    two thirds of the axes leaves space for high values at the right edge.
    """
    wrap_legend_labels(ax, width_fraction=0.65)
    for text in ax.get_legend().get_texts():
        text.set_text(text.get_text().replace(" (", "\n("))


# A context-local export batch never changes unrelated callers or rcParams.
_ALIGNED_EXPORTS = ContextVar("aligned_exports", default=None)


def _pdf_content_bbox(fig, bbox_extra_artists=None):
    """Measure content with PDF font metrics in the original figure coordinates."""
    original_dpi = fig.dpi
    pdf = PdfFile(io.BytesIO())
    try:
        width, height = fig.get_size_inches()
        fig.set_dpi(72)
        pdf.newPage(width, height)
        renderer = RendererPdf(pdf, original_dpi, height, width)
        fig.draw(renderer)
        return fig.get_tightbbox(renderer, bbox_extra_artists=bbox_extra_artists).frozen()
    finally:
        fig.set_dpi(original_dpi)
        pdf.close()


@contextmanager
def aligned_exports(groups, *, fixed_canvas=True):
    """Batch PDF basenames into groups sharing axes geometry and tight bounds.

    Existing renderers may close their figures after calling ``savefig``; the
    batch retains figure references and the export-time style until flush.
    Unlisted files keep the normal independent crop. Each group must be complete.
    Set fixed_canvas=False to preserve the shared style's native subplot
    geometry, as used by the Motivation renderers.
    """
    groups = tuple(tuple(group) for group in groups)
    names = [name for group in groups for name in group]
    if not groups or any(len(group) < 2 for group in groups):
        raise ValueError("each aligned group needs at least two PDF names")
    if len(names) != len(set(names)) or any(Path(n).suffix.lower() != '.pdf' for n in names):
        raise ValueError("aligned groups require unique PDF basenames")
    if _ALIGNED_EXPORTS.get() is not None:
        raise ValueError("aligned export contexts cannot be nested")
    pending = {}
    token = _ALIGNED_EXPORTS.set((set(names), pending))
    try:
        yield
        missing = set(names) - pending.keys()
        if missing:
            raise ValueError("incomplete aligned export group: " + ', '.join(sorted(missing)))
        exports = []
        for group in groups:
            bounds = []
            geometry = None
            for name in group:
                fig, output, kwargs, rc = pending[name]
                with mpl.rc_context(rc):
                    if fixed_canvas:
                        fig.subplots_adjust(**fixed_canvas_margins)
                    box = _pdf_content_bbox(fig, kwargs.get("bbox_extra_artists"))
                    current = (tuple(fig.get_size_inches()),
                               tuple(tuple(ax.get_position().bounds) for ax in fig.axes))
                    if geometry is not None and current != geometry:
                        raise ValueError("aligned panels require identical canvas and axes geometry")
                    geometry = current
                    bounds.append(box)
            shared = Bbox.union(bounds)
            exports.extend((pending[name], shared) for name in group)
        for (fig, output, kwargs, rc), shared in exports:
            with mpl.rc_context(rc):
                fig.savefig(str(output), **dict(kwargs, bbox_inches=shared, pad_inches=0))
    finally:
        _ALIGNED_EXPORTS.reset(token)


def savefig(fig, output, fixed_canvas=False, **kwargs):
    """Export all visible content with no added outer padding.

    ``fixed_canvas`` retains the shared subplot layout for existing callers,
    but the exported page is always cropped to content.  Panel page dimensions
    may therefore differ when their labels or legends have different extents.
    Additional backend options (e.g. preview DPI) do not override cropping.
    """
    if fixed_canvas:
        fig.subplots_adjust(**fixed_canvas_margins)

    batch = _ALIGNED_EXPORTS.get()
    if batch is not None and isinstance(output, (str, os.PathLike)) and Path(output).name in batch[0]:
        name = Path(output).name
        if name in batch[1]:
            raise ValueError("duplicate aligned export: " + name)
        batch[1][name] = (fig, output, dict(kwargs), copy.deepcopy(dict(mpl.rcParams)))
        return
    kwargs.update(bbox_inches='tight', pad_inches=0)
    fig.savefig(os.fspath(output) if isinstance(output, (str, os.PathLike)) else output, **kwargs)


def check_style_file():
    ''' Check whether the contents of the matplotlib style file are the same
    as that in this repo.

    Returns:
        True if the contents are identical.
    '''
    cur_dir = os.path.dirname(os.path.realpath(__file__))
    style_dir = os.path.join(
        matplotlib.get_configdir(),
        'stylelib'
    )
    style_file_system = os.path.join(style_dir, style_fname)
    style_file = os.path.join(cur_dir, style_fname)
    if not os.path.exists(style_file_system):
        print('WARN: "%s" not exists.' % style_file_system)
        print('INFO: Try to fix this by linking "%s" to "%s".' % (
            style_file, style_file_system
        ))
        # if not os.path.exists(style_dir):
        #     os.mkdir(style_dir)
        # os.symlink(style_file, style_file_system)
        return False
    if not filecmp.cmp(style_file, style_file_system):
        print(
            'WARN: "%s" has different contents from "%s".' % (
                style_file_system, style_file
            )
        )
        print('INFO: Try to fix this by linking "%s" to "%s".' % (
            style_file, style_file_system
        ))
        return False
    return True


class Plot(object):
    ''' Plot figures with matplotlib

    Attributes:
        fig, ax: Figure and Axes objects of matplotlib
    '''

    def __init__(self, nplots=1):
        cur_dir = os.path.dirname(os.path.realpath(__file__))
        plt.style.use(
            os.path.join(cur_dir, style_fname)
        )
        self.fig, axes = plt.subplots(nrows=nplots, ncols=1, sharex=True)
        if nplots == 1:
            self.axes = (axes, )
        else:
            self.axes = axes
        self.ax = self.axes[0]
        self.set_ax_style()

    def set_ax_style(self):
        for ax in self.axes:
            ax.minorticks_on()
            ax.grid(
                visible=True, axis='both', which='major',
                ls=(0, (0.2, 2)),
                linewidth=mpl.rcParams['grid.linewidth'],
                alpha=0.8,
            )
            # ax.grid(
            #     visible=True, axis='both', which='minor',
            #     linestyle=(0, (0.5, 1.5)), linewidth=1.5, alpha=0.3,
            # )
            # # for axis in (ax.xaxis, ax.yaxis):
            #     lines = itertools.chain(
            #         axis.get_majorticklines(),
            #         axis.get_minorticklines(),
            #     )
            #     for line in lines:
            #         line._marker._capstyle = 'round'
            #         line._marker._joinstyle = 'round'

    def get_plot_args(self, axid=0):
        return {'zorder': 100}

    def set_matplotlibrc(self, param, value):
        mpl.rcParams[param] = value


class LinePlot(Plot):
    ''' Plot lines

    Attributes:
        n_lines: # of plotted lines
        colors: A list of line colors
    '''

    def __init__(self, nplots=1):
        super().__init__(nplots)
        self.n_lines = [0] * len(self.axes)
        self.colors = copy.deepcopy(colors)

    def get_plot_args(self, axid=0):
        ''' Get plotting arguments
        '''
        plot_args = super().get_plot_args(axid)
        if self.n_lines[axid] < len(self.colors):
            plot_args['color'] = self.colors[self.n_lines[axid]]
        return plot_args

    def plot(self, x, y, axid=0, **kwargs):
        ''' Plot data

        Args:
            x, y: A list of values for plotting
        '''
        plot_args = self.get_plot_args(axid)
        plot_args.update(kwargs)
        lines = self.axes[axid].plot(x, y, **plot_args)
        self.n_lines[axid] += 1
        if 'label' in plot_args:
            self.axes[axid].legend()
        return lines

    def set_colors(self, colors):
        self.colors = copy.deepcopy(colors)


class LinePointPlot(LinePlot):
    ''' Plot data with line points

    Attributes:
        markerstyles:
            A list of marker styles.
            Each item is a dictionary representing the marker-style-related
            arguments passed to the plot function.
    '''

    def __init__(self, nplots=1):
        super().__init__(nplots)
        self.markerstyles = copy.deepcopy(markerstyles)

    def get_plot_args(self, axid=0):
        ''' Get plotting arguments
        '''
        plot_args = super().get_plot_args(axid)
        if self.n_lines[axid] < len(self.markerstyles):
            plot_args.update(self.markerstyles[self.n_lines[axid]])
        return plot_args

    def set_markerstyles(self, markerstyles):
        self.markerstyles = copy.deepcopy(markerstyles)


class LineDashPlot(LinePlot):
    ''' Plot data with dotted lines

    Attributes:
        dashstyles: A list of dash patterns.
    '''

    def __init__(self, nplots=1):
        super().__init__(nplots)
        self.dashstyles = copy.deepcopy(dashstyles)

    def get_plot_args(self, axid=0):
        ''' Get plotting arguments
        '''
        plot_args = super().get_plot_args(axid)
        if self.n_lines[axid] < len(self.dashstyles):
            plot_args.update(self.dashstyles[self.n_lines[axid]])
        return plot_args

    def set_dashstyles(self, dashstyles):
        self.dashstyles = copy.deepcopy(dashstyles)


class CDFPlot(LineDashPlot):
    ''' Plotting CDF
    '''

    def __init__(self):
        super().__init__()

    def set_ax_style(self, axid=0):
        super().set_ax_style()
        self.axes[axid].set_ylim([0, 1])
        self.axes[axid].set_ylabel('CDF')

    def get_plot_args(self, axid=0):
        ''' Get plotting arguments
        '''
        plot_args = super().get_plot_args(axid)
        plot_args['where'] = 'post'
        if self.n_lines[axid] < len(self.dashstyles):
            plot_args.update(self.dashstyles[self.n_lines[axid]])
        return plot_args

    def plot(self, data, cdf=None, axid=0, **kwargs):
        ''' Plot CDF (Cumulative Distribution Function)

        Args:
            data: A list of data for plotting CDF
            kwargs: Other arguments for matplotlib.axes.Axes.step
        '''
        if cdf is None:
            if mystat is None:
                raise RuntimeError(
                    "CDFPlot requires the optional scripts.lib.py.utils.stat "
                    "module when cdf values are not supplied"
                )
            x_values, cdf = mystat.get_cdf(data)
        else:
            x_values = data
        plot_args = self.get_plot_args(axid)
        plot_args.update(kwargs)
        lines = self.axes[axid].step(x_values, cdf, **plot_args)
        self.n_lines[axid] += 1
        if 'label' in plot_args:
            self.axes[axid].legend()
        self.axes[axid].set_ylim(0, 1)
        self.axes[axid].yaxis.set_major_locator(mpl.ticker.MultipleLocator(0.2))
        return lines


class PiePlot(Plot):
    def __init__(self):
        super().__init__()

    def plot(self, data, labels, axid=0, **kwargs):
        ''' Plot pie chart

        Args:
            data: an array of wedge sizes
            label: a list containing labels of all wedges
        '''
        plot_args = {}
        if len(colors) < len(data) and 'colors' not in kwargs:
            print(
                'Need to provide the color argument.'
                'Build-in color types are too few.',
            )
            return
        plot_args['colors'] = colors[:len(data)]
        plot_args.update(kwargs)
        ret = self.axes[axid].pie(data, labels=labels, **plot_args)
        return ret


class StackPlot(Plot):
    def __init__(self):
        super().__init__()

    def plot(self, x, *ys, labels=(), axid=0, **kwargs):
        plot_args = {}
        if len(colors) < len(ys) and 'colors' not in kwargs:
            print(
                '[Warning] It\'s better to provide the color argument.'
                'Build-in color types are too few.',
            )
        plot_args['colors'] = colors[:len(ys)]
        plot_args['alpha'] = 0.8
        plot_args.update(kwargs)
        stacks = self.axes[axid].stackplot(
            x, *ys,
            labels=labels,
            **plot_args,
        )
        yval = (0, ) * len(ys[0])
        for y, color in zip(ys, plot_args['colors']):
            yval = np.sum((yval, y), axis=0)
            self.axes[axid].plot(x, yval, color=color)
        self.ax.legend()
        return stacks


class StackBarPlot(Plot):
    ''' Plot stacked bars

    Attributes:
        n_groups: # of bars
        n_bars: # of bars (# of xvals)
        yvals: A list of y values
    '''

    def __init__(self):
        super().__init__()
        self.n_groups = 0
        self.n_bars = -1
        self.yvals = []
        self.plot_args = []
        self.bar_width = 1

    def get_plot_args(self):
        ''' Get plotting arguments
        '''
        plot_args = super().get_plot_args(0)
        plot_args.update(fillstyles[self.n_groups])
        plot_args['capstyle'] = 'round'
        plot_args['joinstyle'] = 'round'
        return plot_args

    def insert_yvals(self, yvals, **plot_kwargs):
        ''' Insert y values (bar heights)
        This does not actually plot.

        Args:
            yvals: A list of y values
            plot_kwargs: args for plotting
        '''
        self.yvals.append(yvals)
        plot_args = self.get_plot_args()
        plot_args.update(plot_kwargs)
        self.plot_args.append(plot_args)
        self.n_groups += 1
        if self.n_bars < 0:
            self.n_bars = len(yvals)
        if self.n_bars != len(yvals):
            print('ERROR: Number of y values does not consistent.')

    def plot(self, xlabels=None, **kwargs):
        ''' Plotting data

        Args:
            xlabels: A list of labels to show on x axis
            kwargs: global plotting args
        '''
        barcontainers = []
        xval = np.arange(self.n_bars)
        prev_yval = (0,) * self.n_bars
        for idx in range(0, self.n_groups):
            yval = self.yvals[idx]
            plot_args = {
                'bottom': prev_yval,
                'width': 0.8*self.bar_width,
            }
            plot_args.update(self.plot_args[idx])
            plot_args.update(kwargs)
            container = self.ax.bar(xval, yval, **plot_args)
            barcontainers.append(container)
            prev_yval = yval
            if 'label' in plot_args:
                self.ax.legend()
        if xlabels is not None:
            self.set_xticklabels(xlabels)
        return barcontainers

    def set_xticklabels(self, labels, **kwargs):
        ''' Plotting data

        Args:
            labels: A list of labels to show on x axis
            kwargs: other arguments
        '''
        xval = np.arange(len(labels))
        locs = xval
        self.ax.set_xticks(locs, labels, **kwargs)


class BarPlot(Plot):
    ''' Plot bars

    Attributes:
        n_groups: # of groups
        yvals: A list of y values
        n_bars: # of bars per group (# of xvals)
    '''

    def __init__(self):
        super().__init__(1)
        self.n_groups = 0
        self.yvals = []
        self.plot_args = []
        self.n_bars = -1
        self.total_bar_width = 0.8

    def get_plot_args(self):
        ''' Get plotting arguments
        '''
        plot_args = super().get_plot_args(0)
        plot_args.update(fillstyles[self.n_groups])
        plot_args['capstyle'] = 'round'
        plot_args['joinstyle'] = 'round'
        return plot_args

    def insert_yvals(self, yvals, **plot_kwargs):
        ''' Insert y values (bar heights)
        This does not actually plot.
        As plotting needs to know the number of groups

        Args:
            yvals: A list of y values
            plot_kwargs: args for plotting
        '''
        self.yvals.append(yvals)
        plot_args = self.get_plot_args()
        plot_args.update(plot_kwargs)
        self.plot_args.append(plot_args)
        self.n_groups += 1
        if self.n_bars < 0:
            self.n_bars = len(yvals)
        if self.n_bars != len(yvals):
            print('ERROR: Number of y values does not consistent.')

    def plot(self, xlabels=None, **kwargs):
        ''' Plotting data

        Args:
            xlabels: A list of labels to show on x axis
            kwargs: global plotting args
        '''
        barcontainers = []
        self.bar_width = self.total_bar_width / self.n_groups
        xval = np.arange(self.n_bars)
        for idx in range(0, self.n_groups):
            yval = self.yvals[idx]
            plot_args = self.plot_args[idx]
            plot_args.update(kwargs)
            container = self.ax.bar(
                xval+idx*self.bar_width, yval,
                width=0.8*self.bar_width,
                **plot_args,
            )
            barcontainers.append(container)
            if 'label' in plot_args:
                self.ax.legend()
        if xlabels is not None:
            self.set_xticklabels(xlabels)
        return barcontainers

    def set_xticklabels(self, labels, **kwargs):
        ''' Plotting data

        Args:
            labels: A list of labels to show on x axis
            kwargs: other arguments
        '''
        xval = np.arange(len(labels))
        locs = xval + (self.n_groups - 1) * self.bar_width / 2
        self.ax.set_xticks(locs, labels, **kwargs)


class BoxPlot(Plot):
    ''' Plot a box

    Attributes:
        n_groups: # of groups
        vals: A list of values for boxplot
        names: the name of each group
    '''
    def __init__(self):
        super().__init__(1)
        self.vals = []
        self.names = []
        self.n_groups = 0

    def insert_vals(self, x, name=None):
        ''' Insert a group of values into the box
        '''
        self.vals.append(x)
        if name is not None:
            self.names.append(name)
        self.n_groups += 1

    def set_names(self, names):
        ''' Set group names
        '''
        self.names = names

    def plot(self, **kwargs):
        self.ax.boxplot(self.vals, **kwargs)

        # ensure # of names = # of groups
        if len(self.names) < self.n_groups:
            n_residue = self.n_groups - len(self.names)
            self.names = list(self.names).extend(range(
                self.n_groups, n_residue + self.n_groups,
            ))
        elif len(self.names) > self.n_groups:
            self.names = self.names[:self.n_groups]

        self.ax.set_xticks(range(1, self.n_groups + 1), self.names)


def main():
    lp = LineDashPlot()
    x = np.linspace(0, 20, 100)
    y = np.sin(x)
    z = np.cos(x)
    lp.plot(x, y)
    lp.plot(x, z)
    plt.show()


if __name__ == '__main__':
    main()


def window_average_overlay_styles():
    """Shared black connector and circular markers for bar overlays."""
    return {
        "line": {"color": "black", "linestyle": "-",
                 "linewidth": mpl.rcParams["lines.linewidth"], "zorder": 101},
        "point": {"marker": "o", "linestyle": "None",
                  "markersize": mpl.rcParams["lines.markersize"],
                  "markeredgecolor": "black", "markerfacecolor": "white",
                  "markeredgewidth": mpl.rcParams["lines.markeredgewidth"], "zorder": 102},
    }
