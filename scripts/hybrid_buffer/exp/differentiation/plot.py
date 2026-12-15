"""Scenario 2 standalone software/hardware comparison figures."""
import sys

from scripts.hybrid_buffer.exp.crosscheck import main as render_main
from scripts.hybrid_buffer.exp.differentiation.config import (
    CROSSCHECK_CONFIG,
    PORT_UTILIZATION_CONFIG,
)


def _port_utilization_argv(argv):
    args = list(sys.argv[1:] if argv is None else argv)
    for index, argument in enumerate(args):
        if argument == "--figure" and index + 1 < len(args):
            if args[index + 1] == "port-utilization":
                return args[:index] + args[index + 2:]
        elif argument == "--figure=port-utilization":
            return args[:index] + args[index + 1:]
    return None


def main(argv=None):
    port_argv = _port_utilization_argv(argv)
    if port_argv is not None:
        from scripts.hybrid_buffer.exp.port_utilization import main as render_port_utilization

        return render_port_utilization(PORT_UTILIZATION_CONFIG, port_argv)
    return render_main(CROSSCHECK_CONFIG, argv)


if __name__ == '__main__':
    raise SystemExit(main())
