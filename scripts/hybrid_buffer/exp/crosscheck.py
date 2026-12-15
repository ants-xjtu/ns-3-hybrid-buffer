"""Shared CLI for a scenario's independent software/hardware comparison figures."""
import argparse
from pathlib import Path
from scripts.hybrid_buffer.exp.plotting.crosscheck import render_crosscheck


def main(config, argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--data-dir', type=Path, default=Path('fpga-results'))
    parser.add_argument('--ns3-data-dir', type=Path, default=Path('ns3-results'))
    parser.add_argument('--output-dir', type=Path, default=Path('figures'))
    parser.add_argument('--aux-dir', type=Path)
    parser.add_argument('--ns3-origin-us', type=float, default=config['origin_us'])
    args = parser.parse_args(argv)
    try:
        outputs = render_crosscheck(args.data_dir, args.ns3_data_dir,
                                   args.output_dir, args.aux_dir,
                                   args.ns3_origin_us, config=config)
    except (OSError, ValueError, KeyError) as error:
        parser.error(str(error))
    for output in outputs:
        print(output)
    return 0
