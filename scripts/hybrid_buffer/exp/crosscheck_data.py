"""Source-specific readers for measured hardware/software trace comparisons."""
from pathlib import Path
import re
import numpy as np
import pandas as pd
from scripts.hybrid_buffer.exp import fpga


def unique_source(directory, pattern):
    paths = sorted(Path(directory).glob(pattern))
    if len(paths) != 1:
        raise ValueError(f'expected one {pattern} in {directory}, found {len(paths)}')
    return paths[0]


def checked(time, values):
    data = pd.DataFrame({'time_us': np.asarray(time, dtype=float),
                         'value': np.asarray(values, dtype=float)})
    if data.empty or not np.isfinite(data.to_numpy()).all():
        raise ValueError('empty or nonfinite source trace')
    if (data.value < 0).any() or (data.time_us.diff().dropna() < 0).any():
        raise ValueError('negative values or unordered timestamps')
    # Events at the same timestamp retain the last recorded allocation state.
    return data.drop_duplicates('time_us', keep='last').reset_index(drop=True)


def hardware_occupancy(directory, memory):
    reader = {'sram': fpga.read_sram_usage, 'dram': fpga.read_dram_usage}[memory]
    raw = reader(directory)
    return checked(raw.time * 1e6, raw.usage / 1_000_000)


def software_occupancy(path, memory, origin_us):
    raw = pd.read_csv(path, usecols=['time', f'allocated_{memory}_bytes'])
    return checked(raw.time * 1e6 - origin_us, raw[f'allocated_{memory}_bytes'] / 1_000_000)


def window_occupancy(data, end_us, coverage_end_us=None):
    """Clip event states, preserving their zero-order hold, never interpolating."""
    before = data.loc[data.time_us <= 0]
    inside = data.loc[(data.time_us > 0) & (data.time_us < end_us)]
    if max(data.time_us.iloc[-1], coverage_end_us or -np.inf) < end_us:
        raise ValueError('occupancy source ends before comparison window')
    # Buffer allocation begins empty; pre-first-event state is zero.
    first = 0.0 if before.empty else float(before.value.iloc[-1])
    prior_end = data.loc[data.time_us <= end_us]
    last = first if prior_end.empty else float(prior_end.value.iloc[-1])
    return pd.concat([pd.DataFrame({'time_us': [0.0], 'value': [first]}), inside,
                      pd.DataFrame({'time_us': [end_us], 'value': [last]})], ignore_index=True)


def hardware_intervals(path):
    raw = pd.read_csv(path)
    if not np.allclose(raw.throughput_gbps, raw.completed_ops * 4096 / 1000):
        raise ValueError(f'completed-transfer counter mismatch: {path}')
    return raw.time.to_numpy(float), raw.time.to_numpy(float) + 1, raw.throughput_gbps.to_numpy(float)


def software_intervals(path, operation, origin_us):
    raw = pd.read_csv(path)
    return (raw.start.to_numpy(float) * 1e6 - origin_us,
            raw.end.to_numpy(float) * 1e6 - origin_us,
            raw[f'{operation}_rate'].to_numpy(float) / 1e9)


def bin_bandwidth(intervals, end_us=240.0, bin_us=5.0, coverage_end_us=None):
    """Duration-weighted rates; sparse no-transfer gaps contribute zero.

    Integrates recorded rate intervals. No point interpolation or smoothing.
    """
    start, end, rate = (np.asarray(a, dtype=float) for a in intervals)
    if not len(start) or not all(np.isfinite(a).all() for a in (start, end, rate)):
        raise ValueError('empty or nonfinite bandwidth trace')
    if (end <= start).any() or (rate < 0).any() or (start[1:] < end[:-1] - 1e-6).any():
        raise ValueError('invalid or overlapping bandwidth intervals')
    if max(end[-1], coverage_end_us or -np.inf) < end_us:
        raise ValueError('bandwidth source ends before comparison window')
    edges = np.arange(0, end_us + bin_us / 2, bin_us)
    if not np.isclose(edges[-1], end_us):
        raise ValueError('comparison window must contain whole bins')
    values = []
    for left, right in zip(edges[:-1], edges[1:]):
        overlap = np.maximum(0, np.minimum(end, right) - np.maximum(start, left))
        values.append(float(np.dot(overlap, rate) / (right-left)))
    return pd.DataFrame({'time_us': edges[:-1], 'value': values})


def load_method(fpga_dir, ns3_dir, method, origin_us, scenario_number, window_us, bin_us=5):
    hardware = Path(fpga_dir) / f'motivation_{scenario_number}' / method
    software = Path(ns3_dir) / 'motivation' / f'star-sim-motivation-{scenario_number:02d}' / method
    run_log = software / 'run.log'
    completed = re.search(r'Simulation Done at sim time:\s*([\d.]+)\s*(ns|us|ms|s)\b', run_log.read_text())
    if completed is None:
        raise ValueError(f'cannot verify completed software capture: {run_log}')
    coverage_us = float(completed[1]) * {'ns': .001, 'us': 1, 'ms': 1000, 's': 1e6}[completed[2]] - origin_us
    if coverage_us < window_us:
        raise ValueError('software simulation ends before comparison window')
    sources, result = [run_log], {}
    for memory in ('sram', 'dram'):
        hwpath = hardware / f'{memory}_usage.csv'
        swpath = unique_source(software / memory, f'{memory}-buffer-usage-*.csv')
        result[(memory, 'hw')] = window_occupancy(hardware_occupancy(hardware, memory), window_us)
        result[(memory, 'sw')] = window_occupancy(software_occupancy(swpath, memory, origin_us), window_us, coverage_us)
        sources.extend((hwpath, swpath))
    swpath = unique_source(software / 'dram', 'dram-throughput-*.csv')
    sources.append(swpath)
    for operation in ('read', 'write'):
        hwpath = hardware / f'dram_{operation}_throughput.csv'
        sources.append(hwpath)
        result[(operation, 'hw')] = bin_bandwidth(hardware_intervals(hwpath), window_us, bin_us)
        result[(operation, 'sw')] = bin_bandwidth(software_intervals(swpath, operation, origin_us), window_us, bin_us, coverage_us)
    for implementation in ('hw', 'sw'):
        read = result[('read', implementation)]
        write = result[('write', implementation)]
        if not np.array_equal(read.time_us, write.time_us):
            raise ValueError('read/write bandwidth bins are not aligned')
        total = read.copy()
        total['value'] = read.value.to_numpy() + write.value.to_numpy()
        result[('total', implementation)] = total
    return result, sources
