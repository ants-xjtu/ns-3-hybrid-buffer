"""Shared renderer for source-matched hardware/software experiment traces."""
import hashlib
import json
from pathlib import Path
import matplotlib.pyplot as plt
from matplotlib.ticker import MaxNLocator
import numpy as np
import scripts.lib.py.plot.plot as myplot
from scripts.hybrid_buffer.exp import crosscheck_data as reader
from scripts.hybrid_buffer.exp.crosscheck_config import (
    CROSSCHECK_METHODS, CROSSCHECK_IMPLEMENTATIONS, CROSSCHECK_METRICS,
)


def render_crosscheck(fpga_dir, ns3_dir, output_dir, aux_dir=None,
                      origin_us=None, *, config):
    origin_us = config["origin_us"] if origin_us is None else origin_us
    window_us = config["window_us"]
    prefix = config["name"]
    bin_us = config.get("bin_us", 5)
    output_dir = Path(output_dir)
    if aux_dir is not None:
        aux_dir = Path(aux_dir).resolve()
        for publication in (output_dir.resolve(), Path('figures').resolve()):
            if aux_dir == publication or publication in aux_dir.parents:
                raise ValueError('auxiliary outputs must be outside publication directory')
        aux_dir.mkdir(parents=True, exist_ok=True)
    datasets, all_sources = {}, []
    for method in CROSSCHECK_METHODS:
        datasets[method], sources = reader.load_method(fpga_dir, ns3_dir, method, origin_us, config["number"], window_us, bin_us)
        all_sources.extend(sources)
    output_dir.mkdir(parents=True, exist_ok=True)
    # Explicit user request: hardware/software use the first two shared colors.
    styles = myplot.comparison_line_styles(('hw', 'sw'), skip_first_color=False)
    limits = {}
    for metric, _, _ in CROSSCHECK_METRICS:
        peak = max(data[(metric, impl)].value.max() for data in datasets.values() for impl, _, _ in CROSSCHECK_IMPLEMENTATIONS)
        step = 0.5 if metric in ('sram', 'dram') else 100
        limits[metric] = max(step, np.ceil(peak * 1.12 / step) * step)
    outputs, panels = [], []
    # Match Evaluation's aligned exports: individual tight crops change the
    # scale of equal-width LaTeX panels when tick-label extents differ.
    panel_names = tuple(
        f'{prefix}-crosscheck-{method}-'
        + (f'{metric}-occupancy' if metric in ('sram', 'dram')
           else f'dram-{metric}-bandwidth') + '.pdf'
        for method in CROSSCHECK_METHODS
        for metric, _, _ in CROSSCHECK_METRICS
        if metric != 'total'
    )
    with myplot.paper_panel_context(), myplot.aligned_exports((panel_names,), fixed_canvas=False):
        for method in CROSSCHECK_METHODS:
            for metric, _, ylabel in CROSSCHECK_METRICS:
                plot = myplot.LinePlot()
                fig, ax = plot.fig, plot.ax
                for implementation, linestyle, suffix in CROSSCHECK_IMPLEMENTATIONS:
                    data = datasets[method][(metric, implementation)]
                    time, values = data.time_us.to_numpy(), data.value.to_numpy()
                    if metric in ('read', 'write', 'total'):
                        time, values = np.append(time, window_us), np.append(values, values[-1])
                    ax.step(time, values, where='post', color=styles[implementation]['color'],
                            linestyle=linestyle, label=method.upper() + suffix)
                    if aux_dir is not None:
                        data.to_csv(aux_dir / f'{method}-{implementation}-{metric}.csv', index=False)
                ax.set(xlim=(0, window_us), ylim=(0, limits[metric]),
                       xlabel=r'Time ($\mu$s)', ylabel=ylabel)
                ax.set_xticks(config["ticks_us"])
                if config.get('compact_ticks', False):
                    if metric in ('sram', 'dram'):
                        ax.yaxis.set_major_locator(MaxNLocator(nbins=4, integer=True))
                    else:
                        ax.ticklabel_format(axis='y', style='sci', scilimits=(2, 2),
                                            useMathText=True, useOffset=False)
                ax.legend()
                suffix = f'{metric}-occupancy' if metric in ('sram', 'dram') else f'dram-{metric}-bandwidth'
                output = output_dir / f'{prefix}-crosscheck-{method}-{suffix}.pdf'
                panels.append({'figure_id':f'{prefix}-crosscheck-{method}-{metric}',
                               'metric':metric, 'method':method,
                               'outputs':[str(output.resolve())],
                               'script':'scripts/hybrid_buffer/exp/plotting/crosscheck.py'})
                myplot.savefig(fig, output)
                if aux_dir is not None:
                    myplot.savefig(fig, aux_dir / f'{output.stem}.png')
                outputs.append(output)
                plt.close(fig)
    if aux_dir is not None:
        record = {
            'figures': panels, 'outputs': [str(p.resolve()) for p in outputs],
            'scenario_number': config['number'], 'scenario': prefix,
            'alignment_notes': config.get('notes', ''),
            'window_us': [0, window_us], 'software_origin_us': origin_us,
            'hardware_origin': 'ILA capture start; not fitted to software',
            'bandwidth_bin_us': bin_us,
            'total_bandwidth': 'Sum of read and write completed-transfer rates in each aligned display bin; hardware dram_total_throughput.csv is not used.',
            'occupancy': 'Allocated memory bytes / 1,000,000 (MB); native timestamp steps; duplicate timestamp keeps last event; empty before first allocation; no interpolation. Sparse software tails require completed run.log coverage.',
            'bandwidth': 'Completed-transfer intervals, duration-weighted 5-us means; omitted software no-transfer intervals are zero per source aggregation notes.',
            'limitations': 'Single runs; packet/cell and allocation granularity differ. No error threshold or equivalence claim is assumed. Only the first burst/off cycle is shown.',
            'colors': {impl: style['color'] for impl, style in styles.items()}, 'line_styles': dict((i,s) for i,s,_ in CROSSCHECK_IMPLEMENTATIONS),
            'sources': [{'path':str(p.resolve()),'sha256':hashlib.sha256(p.read_bytes()).hexdigest()} for p in all_sources],
        }
        (aux_dir / 'crosscheck-provenance.json').write_text(json.dumps(record, indent=2)+'\n')
    return outputs
