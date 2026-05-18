# Single-Switch AI Workload Design

## Summary

Add a new single-switch AI workload path for a 256-host experiment using the existing `StarSim` topology family instead of the current `16x16x16` leaf-spine Clos topology.

The new work should:

- model one switch with 256 attached hosts
- reuse the existing AI workload generator, scheduler, and tracker stack
- preserve RDMA-based AI workload execution semantics
- expose a dedicated experiment entrypoint for single-switch AI workload runs

## Goals

- Provide a topology-correct replacement for the oversized `16x16x16` AI workload experiment when the desired scenario is a single switch with 256 ports.
- Base the new experiment on the existing single-switch `StarSim` implementation style used by `star-sim-test-03-matrix.cc`.
- Reuse the existing AI workload abstractions:
  - `AiWorkloadHelper`
  - `AiWorkloadScenario`
  - `AiWorkloadConfig`
  - `WorkloadTracker`
- Preserve RDMA completion tracing so the new single-switch path emits both FCT and JCT outputs.
- Keep the new implementation isolated from leaf-spine-specific topology code.

## Non-Goals

- No new RDMA single-flow single-switch experiment in this change.
- No attempt to refactor `LeafSpineSimHelper` into a topology-agnostic RDMA helper.
- No change to the existing `16x16x16` leaf-spine experiment behavior.
- No change to matrix-driven UDP single-switch experiments.
- No broad unification of all `StarSim` and `LeafSpineSimHelper` traffic-installation paths.

## Existing Context

The repository already has the two ingredients needed for this feature, but they are split across different topology families:

- Single-switch topology support exists in the `StarSim` hierarchy:
  - `StarSimBase`
  - `StarSimHelper`
  - `MatrixStarSimHelper`
- AI workload support currently exists only in `LeafSpineSimHelper`, which already:
  - installs RDMA host behavior
  - wires `QpComplete` tracing to both FCT logging and `WorkloadTracker`
  - builds `AiWorkloadTopologyContext`
  - invokes `AiWorkloadHelper::Install`

The gap is that `StarSim` has the correct topology for a single 256-port switch, but it does not yet expose the RDMA and AI-workload installation path needed by the AI workload runtime.

## Design

### Recommended Approach

Add a dedicated `StarSim`-based helper for RDMA-backed AI workloads rather than trying to deform `LeafSpineSimHelper` into representing a single switch.

This keeps topology semantics clean:

- `LeafSpineSimHelper` remains a Clos helper
- the new helper owns single-switch semantics
- the experiment entrypoint becomes explicit about which topology is being tested

### New Helper

Add a new helper under `examples/hybrid-buffer/helper/`:

- `ai-workload-star-sim-helper.h`
- `ai-workload-star-sim-helper.cc`

Recommended inheritance:

- derive from `StarSimHelper`

Rationale:

- `StarSimHelper` already provides the correct one-switch topology and host wiring
- the new helper can add only the missing RDMA and AI workload responsibilities
- this avoids polluting the base `StarSim` classes with feature-specific state

### Helper Responsibilities

The new helper should provide the minimal surface needed by the new experiment:

- `SetAiWorkloadConfig(const AiWorkloadConfig&)`
- `SetAiWorkloadScenario(const AiWorkloadScenario&)`
- `SetAiWorkloadJctOutputFile(const std::string&)`
- `SetRdmaWindow(uint32_t)`
- `SetRdmaInitialRate(const DataRate&)`

It should also own the single-switch equivalents of the AI workload installation flow currently implemented in `LeafSpineSimHelper`:

- install RDMA-capable host stack on all star hosts
- maintain per-host address and port mapping
- connect `QpComplete` tracing for:
  - `rdma-fct-<sim>.csv`
  - `WorkloadTracker::OnFlowComplete`
- build `AiWorkloadTopologyContext`
- call `AiWorkloadHelper::Install(context)`

### RDMA Installation Strategy

The new helper should copy only the RDMA/AI-workload-specific logic that is topology-independent in practice, while replacing leaf-spine-specific node and address accessors with star-topology equivalents.

Expected context mapping:

- `context.allNodes` = all star hosts
- `context.addresses` = per-host interface addresses from the star topology
- `context.sportMap` and `context.dportMap` = deterministic per-host RDMA port bases, matching the pattern already used by `LeafSpineSimHelper`
- `context.pg` = default RDMA priority group used for AI workload traffic
- `context.window` = explicit RDMA window if provided, otherwise helper default BDP
- `context.rtt` = `GetRtt().GetNanoSeconds()` from the star topology
- `context.stopTime` = simulation stop time

### Output Behavior

The single-switch AI workload path should emit the same output classes the current AI workload path relies on:

- `rdma-fct-<sim>.csv`
- `ai-jct-<sim>.csv`

The helper should resolve output paths using the same output-directory conventions already used by other helpers so the experiment remains scriptable.

## Experiment Entrypoint

Add a dedicated experiment program for the single-switch case.

Recommended location:

- `examples/hybrid-buffer/star-sim-backbone-tests/hybrid-buffer-test-single-switch-ai-workload-256.cc`

Rationale:

- the topology is single-switch and belongs with the `StarSim` family
- this avoids mixing star-topology experiments into `leaf-spine-tests`

### Program Parameters

Expose a CLI close to the existing AI workload program so users can switch experiments without relearning the interface:

- `SelfTest`
- `SimName`
- `Workload`
- `NumRounds`
- `NumHosts`
- `MessageSizeBytes`
- `StopTimeMs`
- `RdmaWindowBytes`
- `RdmaInitialRate`
- `bm`
- optional tracing controls such as `MeasureWindowUs`

Default values:

- `NumHosts = 256`
- link rate remains `100Gbps`
- one-way link delay remains `1us`

### Workload Semantics

The new program should preserve the same workload selection semantics already used by the AI workload tests:

- `alltoall`
- `alltoallv`
- `ring`
- `tree`

Host grouping for this experiment is intentionally simple:

- one group containing all hosts `[0..NumHosts-1]`

This matches the intended “single switch, 256 ports” experiment rather than the leaf-slot grouping used by the `16x16x16` Clos topology.

## Buffer-Management Configuration

The experiment should preserve the existing buffer-model choices already used in the RDMA and AI workload tests:

- `dt-evict`
- `bbm`
- `occamy`
- `dt-spill`

This configuration should be applied through the new star helper using the existing `StarSim` buffer-management setters:

- `SetBufferModel`
- `SetBMPolicy`
- `SetAdminPolicy`
- `SetSramBufferNum`

## Self-Test and Verification Strategy

### Self-Test

The new experiment should include a minimal built-in self-test that verifies:

- the helper default RDMA window resolves to one BDP when `RdmaWindowBytes=0`
- a `NumHosts=256` single group is built correctly
- a short AI workload run produces:
  - `rdma-fct-<sim>.csv`
  - `ai-jct-<sim>.csv`

The self-test does not need to prove performance quality. It only needs to prove that topology construction, workload installation, and tracing are wired correctly.

### Smoke Verification

After implementation, run a small non-self-test smoke case with reduced runtime and message size to confirm:

- the new program builds
- the program runs to completion
- expected output files are created

## File Changes

Expected new files:

- `examples/hybrid-buffer/helper/ai-workload-star-sim-helper.h`
- `examples/hybrid-buffer/helper/ai-workload-star-sim-helper.cc`
- `examples/hybrid-buffer/star-sim-backbone-tests/hybrid-buffer-test-single-switch-ai-workload-256.cc`
- `docs/superpowers/specs/2026-04-12-single-switch-ai-workload-design.md`

Expected touched files:

- `examples/hybrid-buffer/star-sim-backbone-tests/CMakeLists.txt`
  or the relevant `CMakeLists.txt` that builds the new star experiment target

## Risks and Mitigations

### Risk: RDMA setup logic is currently concentrated in `LeafSpineSimHelper`

Mitigation:

- copy only the minimum necessary RDMA/AI workload path into the new star helper
- keep the copied logic narrow and topology-facing
- avoid unrelated cleanup in the same change

### Risk: `StarSim` host stack may differ from the assumptions made by AI workload runtime

Mitigation:

- verify that every host gets the required RDMA driver and address mapping before workload install
- fail fast with `NS_ABORT_MSG` or `NS_FATAL_ERROR` if the new helper cannot satisfy those assumptions

### Risk: output and tracing paths diverge from current AI workload tooling

Mitigation:

- preserve current file naming for FCT and JCT artifacts
- reuse existing output-path helpers where possible

## Open Questions Resolved

- Should this be implemented as another leaf-spine variant?
  - No. The target experiment is explicitly single-switch and should use `StarSim`.
- Should this change also add a single-switch RDMA single-flow experiment?
  - No. This change is scoped to the AI workload experiment only.
- Should the new topology be approximated with a degenerate Clos configuration?
  - No. That would preserve the wrong topology semantics and make future maintenance harder.
