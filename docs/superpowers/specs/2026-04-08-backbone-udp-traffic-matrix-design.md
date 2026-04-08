# Backbone UDP Traffic Matrix Generator Design

## Summary

Add a file-driven backbone UDP traffic-matrix workflow for single-switch experiments.

The first version has two pieces:

- an offline generator that writes multiple traffic-matrix epochs into one text file
- a new ns-3 example that reads that file and expands each non-zero matrix entry into a UDP flow active during the corresponding epoch

The design supports configurable port count, configurable epoch duration, and two matrix-generation modes:

- `feasible`: each source row sum and destination column sum must not exceed the port line rate
- `oversubscribed_dst`: each source row sum must not exceed the port line rate, while destination column sums may exceed it

## Goals

- Support backbone experiments with configurable `N`-port single-switch topologies instead of hard-coding `32` ports.
- Support multiple time epochs, each with its own `N x N` bandwidth matrix.
- Keep the matrix workflow file-driven so experiments are reproducible and easy to regenerate.
- Reuse the repository's existing UDP socket traffic path wherever possible.
- Fail fast on malformed matrix files and impossible inputs.

## Non-Goals

- No JSON or YAML dependency for the first version.
- No runtime matrix generation inside the ns-3 example.
- No dynamic in-place rate reconfiguration of already-running applications.
- No refactor of existing `StarSimHelper` or `FullmeshStarSimHelper` beyond the minimum needed for clean reuse.
- No RDMA integration in this change.

## User-Facing Design

### Workflow

The user workflow is:

1. Run a matrix generator tool to create one text file containing multiple epochs.
2. Pass that file to a new backbone UDP example.
3. The example reads the file, validates it, and schedules UDP flows for each epoch.

This separates data generation from simulation and matches the requested workflow.

### Generator Inputs

The generator should accept at least these parameters:

- `--num-ports`
- `--num-epochs`
- `--epoch-duration-ms`
- `--port-rate-gbps`
- `--mode={feasible|oversubscribed_dst}`
- `--seed`
- `--load`

Optional later parameters such as sparsity or specific traffic patterns can be added without changing the file format.

### Simulation Inputs

The new example should accept at least these parameters:

- `--MatrixFile`
- `--EnableTracing`
- `--PortRate`
- `--LinkDelayUs`
- `--PktSize`
- `--SocketType=udp`

The first version should treat UDP as the only supported socket type in practice, even if the command-line surface leaves room for future extension.

## File Format

The matrix file uses a simple plain-text format:

```text
num_ports 32
port_rate_gbps 100
num_epochs 3
epoch_duration_ms 10
mode feasible

epoch 0
0 10 0 5
8 0 2 0
0 3 0 7
1 0 4 0

epoch 1
0 0 12 4
6 0 0 2
0 5 0 1
3 0 7 0
```

Rules:

- exactly one global header section
- exactly `num_epochs` epoch sections
- each epoch contains exactly `num_ports` rows
- each row contains exactly `num_ports` numeric entries
- unit is `Gbps`
- diagonal entries must be `0`

The parser should ignore blank lines but should not silently accept malformed records.

## Internal Design

### Data Model

Add a dedicated matrix-epoch representation, for example:

```cpp
struct TrafficMatrixEpoch
{
    uint32_t epochIndex;
    Time startTime;
    Time stopTime;
    std::vector<std::vector<double>> rateGbps;
};
```

Add a file-level representation, for example:

```cpp
struct TrafficMatrixScenario
{
    uint32_t numPorts;
    double portRateGbps;
    uint32_t numEpochs;
    Time epochDuration;
    std::string mode;
    std::vector<TrafficMatrixEpoch> epochs;
};
```

This state should stay separate from any existing per-flow helper structures so the matrix workflow remains clear and testable.

### Generator Placement

Implement the generator as a standalone repository tool, placed near the hybrid-buffer examples and utilities. The generator does not need to be part of the simulation binary itself.

The generator is responsible for:

1. Constructing `num_epochs` matrices.
2. Enforcing the selected mode's capacity rules.
3. Writing the file in the agreed text format.

For `feasible`, the generated matrix must satisfy:

- for every source `i`, `sum_j M[i][j] <= port_rate_gbps`
- for every destination `j`, `sum_i M[i][j] <= port_rate_gbps`

For `oversubscribed_dst`, the generated matrix must satisfy:

- for every source `i`, `sum_j M[i][j] <= port_rate_gbps`

Column sums may exceed port rate in that mode.

### Simulation Placement

Add a new example under a dedicated backbone test area, for example:

`examples/hybrid-buffer/backbone-tests/hybrid-buffer-test-backbone-matrix-udp.cc`

This example should build a single-switch topology with `N` host-facing ports and then:

1. Parse the matrix file.
2. Validate the global metadata against the command-line parameters where applicable.
3. Expand each non-zero `M[i][j]` entry into one UDP flow active during that epoch.
4. Schedule all flows before simulation start.

### Traffic Mapping

For each epoch and each matrix entry where `i != j` and `M[i][j] > 0`:

- source host: host attached to switch port `i`
- destination host: host attached to switch port `j`
- flow rate: `DataRate(std::to_string(M[i][j]) + "Gbps")`
- flow start time: `epochIndex * epochDuration`
- flow stop time: `(epochIndex + 1) * epochDuration`

The implementation should reuse the existing UDP flow path in the star helper family by converting matrix entries into the same explicit flow records already consumed by `CreateTraffic()`.

This avoids introducing a new custom application in the first version.

## Validation Rules

The matrix parser should reject the input unless all of the following hold:

- the file can be opened
- all required global keys are present exactly once
- `num_ports > 0`
- `port_rate_gbps > 0`
- `num_epochs > 0`
- `epoch_duration_ms > 0`
- the number of epoch blocks equals `num_epochs`
- every matrix dimension is exactly `num_ports x num_ports`
- every matrix entry parses as a non-negative number
- every diagonal entry is `0`
- in `feasible` mode, every row sum and column sum is `<= port_rate_gbps`
- in `oversubscribed_dst` mode, every row sum is `<= port_rate_gbps`

All validation failures should terminate with clear diagnostics including file path and epoch index where applicable.

## Error Handling

Prefer strict failure over silent correction.

Specifically:

- do not auto-clamp rates that exceed the allowed mode constraints
- do not auto-fill missing rows or columns
- do not auto-fix non-zero diagonal entries
- do not ignore unknown global keys without an explicit decision in code

The matrix file is a generated artifact, so invalid input should be fixed at the source rather than papered over inside the simulator.

## Testing Strategy

The implementation should be developed with test-first coverage around the parser and generator behavior.

Minimum verification scope:

1. Generator smoke test:
   - generate a small `4 x 4`, `2` epoch file
   - verify the file contains the expected headers and epoch count
2. Parser success case:
   - parse a valid `4 x 4`, `2` epoch file
   - verify metadata, epoch duration, and one or two concrete matrix values
3. Parser failure cases:
   - missing header key
   - wrong matrix dimensions
   - non-zero diagonal entry
   - negative or non-numeric value
   - row sum above port rate
   - column sum above port rate in `feasible`
4. End-to-end ns-3 smoke test:
   - run a tiny backbone experiment using a valid matrix file
   - confirm the simulation completes and installs UDP flows for multiple epochs

## Architecture Notes

- Keep matrix parsing and validation isolated from topology and application installation code.
- Keep generator logic separate from simulator logic.
- Prefer a small parsing helper and small validation helpers over a single large function.
- Preserve the existing behavior of unrelated helper classes.

## Risks

- Large `N` and large epoch counts can create many individual UDP applications because this first version expands matrix entries into explicit flows.
- Floating-point text parsing of `Gbps` values should be handled carefully to avoid inconsistent validation near the port-rate boundary.
- Existing worktree state already contains unrelated untracked docs; implementation should avoid touching them.

## Recommended Next Step

Write an implementation plan focused on:

1. matrix file generator and its output format
2. parser and validator helpers
3. new backbone UDP example wired into the existing helper flow path
4. small matrix test inputs and smoke verification
