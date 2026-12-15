# The Network Simulator, Version 3

## Table of Contents

1) [An overview](#an-open-source-project)
2) [Building ns-3](#building-ns-3)
3) [Running ns-3](#running-ns-3)
4) [Getting access to the ns-3 documentation](#getting-access-to-the-ns-3-documentation)
5) [Working with the development version of ns-3](#working-with-the-development-version-of-ns-3)

> **NOTE**: Much more substantial information about ns-3 can be found at
<https://www.nsnam.org>

## An Open Source project

ns-3 is a free open source project aiming to build a discrete-event
network simulator targeted for simulation research and education.
This is a collaborative project; we hope that
the missing pieces of the models we have not yet implemented
will be contributed by the community in an open collaboration
process.

The process of contributing to the ns-3 project varies with
the people involved, the amount of time they can invest
and the type of model they want to work on, but the current
process that the project tries to follow is described here:
<https://www.nsnam.org/developers/contributing-code/>

This README excerpts some details from a more extensive
tutorial that is maintained at:
<https://www.nsnam.org/documentation/latest/>

## Building ns-3

This branch uses the Ramulator submodule in `third-party/ramulator`.
Clone with `--recurse-submodules` or run the following command from the
repository root before configuring ns-3. The submodule uses GitHub SSH access.

```shell
git submodule update --init --recursive -- third-party/ramulator
```

The code for the framework and the default models provided
by ns-3 is built as a set of libraries. User simulations
are expected to be written as simple programs that make
use of these ns-3 libraries.

To build the set of default libraries and the example
programs included in this package, you need to use the
tool 'ns3'. Detailed information on how to use ns3 is
included in the file doc/build.txt

However, the real quick and dirty way to get started is to
type the command

```shell
./ns3 configure --enable-examples
```

followed by

```shell
./ns3
```

in the directory which contains this README file. The files
built will be copied in the build/ directory.

The current codebase is expected to build and run on the
set of platforms listed in the [release notes](RELEASE_NOTES.md)
file.

Other platforms may or may not work: we welcome patches to
improve the portability of the code to these other platforms.

## Running ns-3

On recent Linux systems, once you have built ns-3 (with examples
enabled), it should be easy to run the sample programs with the
following command, such as:

```shell
./ns3 run simple-global-routing
```

That program should generate a `simple-global-routing.tr` text
trace file and a set of `simple-global-routing-xx-xx.pcap` binary
pcap trace files, which can be read by `tcpdump -tt -r filename.pcap`
The program source can be found in the examples/routing directory.

## Hybrid-Buffer AI Workload Smoke Tests

This tree also includes a leaf-spine AI workload target at
`examples/hybrid-buffer/leaf-spine-ai-workload/hybrid-buffer-test-leaf-spine-ai-workload.cc`.
It supports `alltoall`, `alltoallv`, and `ring` workloads and writes:

- `rdma-fct-<SimName>.csv` for flow completion times
- `ai-jct-<SimName>.csv` for group-level workload completion times

Build and run:

```shell
./ns3 build
./ns3 run "hybrid-buffer-test-leaf-spine-ai-workload --SelfTest=0 --Workload=alltoallv --bm=dt-sram --NumRounds=1 --StopTimeMs=1000"
```

Useful options:

- `--TopologyYaml=<path>` defaults to `examples/hybrid-buffer/leaf-spine-ai-workload/scenarios/topology400GLeafSpine8x16x8.yaml`
- `--Workload=alltoall|alltoallv|ring`
- `--GroupMode=stride|stride16|contiguous<N>|leaf-balanced<N>` where `leaf-balanced<N>` creates groups of size `N` with the same number of servers from every leaf
- `--bm=dt-sram|dt|bbm|occamy|pushout|dt-spill|themis` sets the default scheme for both leaf and spine
- `--LeafBm=<bm>` and `--SpineBm=<bm>` optionally override the leaf or spine scheme independently
- `--NumRounds=<round count>`
- `--MessageSizeBytes=<bytes>`
- `--StopTimeMs=<simulation stop time in ms>`
- `--EnableTracing=0|1` controls per-MMU statistics tracing and defaults to `1`
- `--RdmaWindowBdps=<positive integer>` defaults to `1`; `2` means a `2 * BDP` RDMA window
- `--RdmaInitialRate=<rate string>` such as `1Gbps`
- `--RdmaRtoUs=<microseconds>` defaults to `40000`

Examples:

```shell
./run-leaf-spine-ai-workload-16x8x16-400g.sh --list-bms
./run-leaf-spine-ai-workload-16x8x16-400g.sh \
  --bms "dt bbm-reactive themis-sbm-o4-i0p125" --workloads alltoallv \
  --group-mode-list "leaf-balanced16 leaf-balanced32 leaf-balanced64" --message-size-mb "2 4"
./run-leaf-spine-ai-workload-16x8x16-400g.sh \
  --leaf-bms dt-sram --spine-bms "dt-spill themis-sbm-o8-i0p5" \
  --workloads alltoallv --group-mode leaf-balanced16 --message-size-mb 2
./run-leaf-spine-ai-workload-8x16x8-400g.sh \
  --bms "dt-sram themis" --workloads alltoallv --group-mode leaf-balanced16 --message-size-mb 2
```

Select algorithms directly with `--bms`; omitting it and the `BMS` environment
variable runs `dt-sram`. The list can mix base algorithms, DT/BBM variants, and
`themis-sbm-o<out>-i<in>` names, where `p` represents a decimal point and
`out > in > 0` (for example, `themis-sbm-o8-i0p75`). Use `--list-bms` to see the
supported names. Command-line options override their environment variables.

Both scripts accept `--enable-tracing 0` to disable per-MMU statistics CSV output,
or `--enable-tracing 1` to enable it (the default). `ENABLE_TRACING` is the matching
environment variable. FCT/JCT results, AI flow descriptions, and drop diagnostics
are still written when MMU tracing is disabled. Existing trace files in reused
output directories are not deleted.

The root leaf-spine AI workload scripts sweep every
`WORKLOADS x BMS x GROUP_MODE_LIST x MESSAGE_SIZE_MB` combination by default, where `BMS`
keeps leaf and spine on the same scheme. Set `LEAF_BMS` and/or `SPINE_BMS` to
sweep `WORKLOADS x LEAF_BMS x SPINE_BMS x GROUP_MODE_LIST x MESSAGE_SIZE_MB` instead. By default,
`GROUP_MODE_LIST` uses topology-appropriate `leaf-balanced<N>` modes. `MESSAGE_SIZE_MB`
is the power-of-two sequence from 2 MiB to 512 MiB, stored as MB values for
readability. Set `GROUP_MODE` to run one explicit legacy group mode instead of
the `GROUP_MODE_LIST` sweep. Set `RDMA_WINDOW_BDPS` to run with an RDMA window
of one or more BDPs.

## Getting access to the ns-3 documentation

Once you have verified that your build of ns-3 works by running
the simple-point-to-point example as outlined in 3) above, it is
quite likely that you will want to get started on reading
some ns-3 documentation.

All of that documentation should always be available from
the ns-3 website: <https://www.nsnam.org/documentation/>.

This documentation includes:

- a tutorial
- a reference manual
- models in the ns-3 model library
- a wiki for user-contributed tips: <https://www.nsnam.org/wiki/>
- API documentation generated using doxygen: this is
  a reference manual, most likely not very well suited
  as introductory text:
  <https://www.nsnam.org/doxygen/index.html>

## Working with the development version of ns-3

If you want to download and use the development version of ns-3, you
need to use the tool `git`. A quick and dirty cheat sheet is included
in the manual, but reading through the git
tutorials found in the Internet is usually a good idea if you are not
familiar with it.

If you have successfully installed git, you can get
a copy of the development version with the following command:

```shell
git clone https://gitlab.com/nsnam/ns-3-dev.git
```

However, we recommend to follow the Gitlab guidelines for starters,
that includes creating a Gitlab account, forking the ns-3-dev project
under the new account's name, and then cloning the forked repository.
You can find more information in the [manual](https://www.nsnam.org/docs/manual/html/working-with-git.html).
