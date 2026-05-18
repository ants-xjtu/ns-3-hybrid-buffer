# Matrix Star Helper Design

## Summary

Turn the existing file-driven backbone traffic-matrix workflow into a reusable helper stack that can be plugged into star simulations with one call.

The current repository already has the core pieces in working form:

- a matrix file format with multiple epochs
- a parser and validator embedded in the backbone matrix example
- a UDP flow expansion path that converts each non-zero `M[i][j]` entry into one scheduled flow
- a `StarSimHelper` base that already installs UDP `OnOffHelper` senders and `PacketSinkHelper` receivers through `AddFlow(...)`

This change reorganizes those capabilities into reusable modules so that matrix traffic becomes a first-class helper rather than logic trapped inside one example file.

## Goal

Support the following user experience:

```cpp
MatrixStarSimHelper sim("matrix-star", Seconds(0), stopTime);
sim.ConfigTopology(numPorts, DataRate("100Gbps"), DataRate("100Gbps"), MicroSeconds(1));
sim.SetMTU(1000);
sim.LoadTrafficMatrixFile(matrixFile);
sim.Run();
```

The helper should automatically parse the matrix file, validate it, and install all UDP applications for all epochs without the caller manually expanding flows.

## Non-Goals

- No RDMA matrix traffic in this change.
- No new matrix file format beyond the existing plain-text multi-epoch format.
- No change to the current traffic semantics: matrix entries still map to UDP `OnOff` senders and UDP `PacketSink` receivers.
- No attempt to make the low-level `StarSimHelper` itself understand matrix files directly.
- No topology-general traffic installer in the first version beyond what is needed for star simulations.

## Existing Constraints

### Current Traffic Path

`StarSimHelper::CreateTraffic()` already supports two traffic classes:

- TCP: `BulkSendHelper` plus `PacketSinkHelper`
- UDP: `OnOffHelper` plus `PacketSinkHelper`

The matrix workflow uses the UDP branch. Each expanded matrix flow already has:

- `srcId`
- `dstId`
- `startTime`
- `stopTime`
- `rate`
- `onTime`
- `offTime`
- `pktSize`

This means the existing `AddFlow(...)` path is already the correct installation mechanism for matrix traffic.

### Current Matrix Example

`examples/hybrid-buffer/backbone-tests/hybrid-buffer-test-backbone-matrix-udp.cc` currently owns three responsibilities at once:

1. matrix data model and parser
2. matrix-to-flow expansion
3. simulation wiring and smoke-test entrypoint

That layout was good for the first end-to-end prototype, but it is not a clean reuse boundary for other star simulations.

## Design

### Recommended Architecture

Split the current functionality into three modules.

#### 1. `traffic-matrix-scenario`

Location:

- `examples/hybrid-buffer/applications/traffic-matrix-scenario.h`
- `examples/hybrid-buffer/applications/traffic-matrix-scenario.cc`

Responsibility:

- own `TrafficMatrixEpoch`
- own `TrafficMatrixScenario`
- parse matrix files
- validate header fields and epoch contents

This module is pure matrix data logic. It should not know anything about star topology construction or application installation.

Primary API:

```cpp
TrafficMatrixScenario LoadTrafficMatrixScenario(const std::string& path);
void ValidateTrafficMatrixScenario(const TrafficMatrixScenario& scenario,
                                   const std::string& sourcePath);
```

#### 2. `traffic-matrix-app-helper`

Location:

- `examples/hybrid-buffer/applications/traffic-matrix-app-helper.h`
- `examples/hybrid-buffer/applications/traffic-matrix-app-helper.cc`

Responsibility:

- expand a `TrafficMatrixScenario` into explicit flow installs
- reuse the existing `StarSimHelper::AddFlow(...)` interface
- centralize the mapping from matrix entry to UDP application behavior

Primary API:

```cpp
void InstallUdpMatrixTraffic(StarSimHelper& sim,
                             const TrafficMatrixScenario& scenario,
                             uint32_t pktSize);
```

This helper should not create topology or call `Run()`. It only translates matrix epochs into the flow records that `StarSimHelper` already knows how to realize.

#### 3. `matrix-star-sim-helper`

Location:

- `examples/hybrid-buffer/helper/matrix-star-sim-helper.h`
- `examples/hybrid-buffer/helper/matrix-star-sim-helper.cc`

Responsibility:

- expose a reusable star-simulation helper that is matrix-aware
- hold a `TrafficMatrixScenario`
- load matrix data from file or accept an already-built scenario
- override `CreateTraffic()` and delegate flow installation to `traffic-matrix-app-helper`

Primary API:

```cpp
class MatrixStarSimHelper : public StarSimHelper
{
  public:
    MatrixStarSimHelper(std::string simName,
                        Time start = Seconds(0),
                        Time stop = Seconds(1));

    void LoadTrafficMatrixFile(const std::string& path);
    void SetTrafficMatrixScenario(const TrafficMatrixScenario& scenario);
    void SetPktSize(uint32_t size);
    void CreateTraffic() override;
};
```

This is the user-facing helper that gives the desired one-call integration behavior.

## Why Not Put Everything Into `StarSimHelper`

That approach would work mechanically, but it is the wrong ownership boundary.

`StarSimHelper` is a generic star-topology simulation helper. It should keep owning:

- topology wiring
- transport defaults
- general flow installation path
- tracing and simulator lifecycle

It should not also own:

- traffic-matrix file parsing
- matrix validation rules
- matrix-specific epoch semantics

Putting matrix logic directly in `StarSimHelper` would make the base helper accumulate unrelated policy and make future maintenance harder.

## Why Put Matrix Components Under `applications/`

The repository already uses `applications/` for reusable traffic/application installation helpers such as `fullmesh-helper`.

Placing `traffic-matrix-scenario` and `traffic-matrix-app-helper` there keeps the layering clean:

- `applications/` contains reusable traffic/application-facing logic
- `helper/` contains sim-orchestration helpers

The parser is not itself an ns-3 `Application`, but it belongs with the matrix traffic support stack because it defines the reusable traffic input contract.

## Traffic Semantics

The new helper stack keeps the current matrix semantics unchanged.

For every epoch and every non-zero matrix entry where `src != dst`:

- source host is the host attached to port `src`
- destination host is the host attached to port `dst`
- send rate is `M[src][dst]` in `Gbps`
- start time is `epochIndex * epochDuration`
- stop time is `start + epochDuration`
- traffic is installed through the UDP branch of `StarSimHelper::CreateTraffic()`

Concretely, that means:

- sink side uses `PacketSinkHelper("ns3::UdpSocketFactory", ...)`
- source side uses `OnOffHelper("ns3::UdpSocketFactory", ...)`
- `SetConstantRate(...)` is used for rate control
- `OnTime` and `OffTime` keep using the existing defaults unless overridden later

This is important because the helperization is a packaging change, not a traffic-model change.

## Matrix File Compatibility

The helper stack continues to consume the current text format with:

- `num_ports`
- `port_rate_gbps`
- `num_epochs`
- `epoch_duration_us`
- `mode`
- repeated `epoch k` sections

Supported modes remain:

- `feasible`
- `oversubscribed_dst`

Validation rules remain unchanged:

- non-negative matrix values
- zero diagonal
- row sums always `<= port_rate_gbps`
- column sums `<= port_rate_gbps` only in `feasible`

This preserves compatibility with:

- the offline random matrix generator
- the SNDlib XML converter
- existing sample matrix files

## Example Refactor

After the new reusable modules exist, the current backbone example should be simplified so it becomes an example of using the new helper instead of owning the entire implementation.

`hybrid-buffer-test-backbone-matrix-udp.cc` should keep:

- command-line parsing
- self-test entrypoints
- smoke-run entrypoint

It should stop owning:

- the matrix parser implementation
- the matrix install loop

Instead, it should call into:

- `LoadTrafficMatrixScenario(...)`
- `MatrixStarSimHelper`

This keeps the example useful while removing duplication.

## Error Handling

The reusable parser and helper should continue the current strict-failure behavior.

- malformed header: fail fast
- wrong dimensions: fail fast
- unsupported mode: fail fast
- negative entry: fail fast
- non-zero diagonal: fail fast
- row overflow: fail fast
- feasible-mode column overflow: fail fast

`MatrixStarSimHelper::CreateTraffic()` should also fail fast if no scenario was loaded before `Run()` reaches traffic creation.

## Testing Strategy

### Parser Validation

Retain the current parser self-test coverage using the existing sample files:

- valid `4x4` scenario
- invalid diagonal scenario
- invalid feasible-mode scenario

This verifies that the extracted parser remains behaviorally identical after the refactor.

### Helper Smoke Test

The backbone matrix example should run through the new helper stack and still pass the existing smoke-run path:

- load a valid matrix file
- build the star topology
- install matrix traffic through `MatrixStarSimHelper`
- finish the simulation
- emit the flow monitor XML

### Converter Compatibility

At least one matrix file produced by:

- `generate-backbone-traffic-matrix.py`
- `convert-sndlib-xml-to-backbone-matrix.py`

should be used as a smoke-run input after the refactor to confirm that helperization did not break the producer-consumer pipeline.

## Migration Path For Other Users

After this refactor, there are three supported integration levels:

1. simplest: use `MatrixStarSimHelper` directly
2. intermediate: parse a file into `TrafficMatrixScenario` and pass it into `MatrixStarSimHelper`
3. advanced: reuse `TrafficMatrixScenario` and `traffic-matrix-app-helper` in a different simulation helper

This gives other developers a stable entry point without forcing everyone to use the exact same simulation wrapper.
