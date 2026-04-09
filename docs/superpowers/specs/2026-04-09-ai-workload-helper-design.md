# AI Workload Helper Design

## Summary

Add a topology-agnostic AI workload layer for the hybrid-buffer examples so AI communication patterns become reusable workloads rather than logic embedded in a specific simulation helper.

The first target is RDMA-based collective traffic with support for:

- explicit message-size matrices
- high-level pattern-driven generation
- direct integration with topology helpers such as `LeafSpineSimHelper`

The first high-level pattern to support is `zipfian_incast`, which should generate an `AllToAllV`-style message matrix.

## Goals

- Make AI traffic a first-class workload that can be attached to existing topology helpers.
- Support two user input styles:
  - high-level workload config such as `zipfian_incast`
  - explicit per-round, per-group message-size matrices
- Keep workload generation separate from topology construction.
- Reuse the existing RDMA client path already used by current AI workload code.
- Preserve room for future collective types such as ring and tree all-reduce.

## Non-Goals

- No new topology-specific AI sim helper classes in this change.
- No attempt to unify RDMA and UDP workload installation in one abstraction.
- No change to unrelated topology wiring, queueing, or tracing behavior.
- No requirement that every topology helper must support AI workloads immediately.

## Existing Context

The repository already contains two relevant patterns:

- reusable traffic helper layering for matrix-driven UDP traffic:
  - `traffic-matrix-scenario`
  - `traffic-matrix-app-helper`
  - `matrix-star-sim-helper`
- early AI workload runtime logic:
  - `ai-workload-scheduler`
  - `ai-workload-tracker`

The matrix helper stack demonstrates the desired ownership boundary: traffic description and installation should be reusable modules, while topology helpers should only provide environment context.

The current AI workload code does not yet have that separation. Scheduler and tracker logic are usable, but workload generation and installation need to be pulled into a cleaner helper interface.

## Design

### Recommended Architecture

Introduce a single public entry point, `AiWorkloadHelper`, backed by internal scenario, generator, installer, scheduler, and tracker modules.

Public surface:

- `AiWorkloadHelper`
- `AiWorkloadScenario`
- `AiWorkloadConfig`

Internal implementation details:

- `AiWorkloadGenerator`
- `AiWorkloadInstaller`
- `AiWorkloadScheduler`
- `AiWorkloadTracker`

This keeps topology helpers simple while still exposing a convenient user-facing workload interface.

## Data Model

### Workload Types

Define workload types as runtime semantics, not generation patterns.

Example enum:

```cpp
enum class AiWorkloadType
{
    AllToAllV,
    AllToAll,
    RingAllReduce,
    TreeAllReduce,
    TreeAllReduceChunked
};
```

### Pattern Types

High-level generation patterns are separate from workload types.

Example enum:

```cpp
enum class AiPatternType
{
    None,
    ZipfianIncast
};
```

### Unified Internal Representation

Regardless of input source, all workloads should normalize into the same scenario representation.

```cpp
struct AiWorkloadRound
{
    uint32_t roundIndex;
    std::vector<std::vector<std::vector<uint64_t>>> groupMatrices;
};

struct AiWorkloadScenario
{
    AiWorkloadType workloadType;
    std::vector<std::vector<uint32_t>> groups;
    std::vector<AiWorkloadRound> rounds;
};
```

Interpretation:

- `groups[g]` is the node-id list for group `g`
- `groupMatrices[g]` is an `N x N` matrix for that group
- `matrix[i][j]` is the byte count sent from local group position `i` to local group position `j`
- diagonal entries must be zero

This means:

- high-level patterns are converted into matrices before runtime
- explicit matrix inputs are already in the target representation
- scheduler and tracker logic do not need to care how the scenario was created

### Config Model

Add a config object for pattern-driven generation.

```cpp
struct ZipfianIncastParams
{
    double alpha;
    uint64_t baseSizeBytes;
};

struct AiWorkloadConfig
{
    AiWorkloadType workloadType;
    AiPatternType patternType;
    uint32_t numRounds;
    std::vector<std::vector<uint32_t>> groups;
    ZipfianIncastParams zipfianIncast;
};
```

The first supported config path is:

- `workloadType = AllToAllV`
- `patternType = ZipfianIncast`

## Zipfian Incast Semantics

`zipfian_incast` is not a new workload type. It is a generator for `AllToAllV`.

For each group:

1. generate receiver weights from a Zipf distribution
2. scale receiver totals so the hottest receiver gets exactly `baseSizeBytes`
3. evenly divide each receiver total across all other senders
4. fix integer rounding error per receiver column
5. materialize the final `N x N` byte matrix with zero diagonal

This preserves the semantics of the original Python logic while placing it inside the common workload framework.

## Module Responsibilities

### 1. `ai-workload-scenario`

Location:

- `examples/hybrid-buffer/applications/ai-workload-scenario.h`
- `examples/hybrid-buffer/applications/ai-workload-scenario.cc`

Responsibility:

- define the normalized workload data structures
- validate structural invariants
- provide helpers for building scenarios from explicit matrices

This layer owns no simulation runtime behavior.

### 2. `ai-workload-generator`

Location:

- `examples/hybrid-buffer/applications/ai-workload-generator.h`
- `examples/hybrid-buffer/applications/ai-workload-generator.cc`

Responsibility:

- convert `AiWorkloadConfig` into `AiWorkloadScenario`
- implement `zipfian_incast`
- centralize validation of config-driven workload generation

This layer knows how to build matrices, but not how to install applications.

### 3. `ai-workload-installer`

Location:

- `examples/hybrid-buffer/applications/ai-workload-installer.h`
- `examples/hybrid-buffer/applications/ai-workload-installer.cc`

Responsibility:

- accept topology-provided RDMA execution context
- instantiate runtime scheduler/tracker objects
- start the first round of the workload

The installer is the bridge from topology helpers to runtime AI workload behavior.

### 4. `ai-workload-scheduler`

Existing files:

- `examples/hybrid-buffer/applications/ai-workload-scheduler.h`
- `examples/hybrid-buffer/applications/ai-workload-scheduler.cc`

Responsibility after refactor:

- schedule concrete RDMA flows for the current workload state
- expand one round or one step into `RdmaClientHelper` installs

The current flow launch logic can stay here, but it should be refactored from global free functions into a class-oriented API that consumes normalized scenario data and runtime context.

### 5. `ai-workload-tracker`

Existing files:

- `examples/hybrid-buffer/applications/ai-workload-tracker.h`
- `examples/hybrid-buffer/applications/ai-workload-tracker.cc`

Responsibility after refactor:

- track workload runtime state
- react to flow completion
- decide when to advance round, step, reduce phase, or broadcast phase

Tracker should no longer own workload generation concerns.

## Unified Public Helper

### `AiWorkloadHelper`

Location:

- `examples/hybrid-buffer/applications/ai-workload-helper.h`
- `examples/hybrid-buffer/applications/ai-workload-helper.cc`

This is the single public workload interface for topology helpers and examples.

Recommended API:

```cpp
class AiWorkloadHelper
{
  public:
    void SetScenario(const AiWorkloadScenario& scenario);
    void SetConfig(const AiWorkloadConfig& config);
    void Install(const AiWorkloadTopologyContext& context);
};
```

Behavior:

- `SetScenario(...)` stores an explicit normalized workload
- `SetConfig(...)` stores a high-level generation request
- `Install(...)` generates a scenario if needed, then wires scheduler and tracker into the current topology context

The helper should reject ambiguous or incomplete states, such as:

- neither scenario nor config is set
- both are set but contradict each other
- scenario groups do not match topology expectations

### Topology Context

Provide one explicit context object so topology helpers can pass runtime state without exposing workload internals.

```cpp
struct AiWorkloadTopologyContext
{
    NodeContainer allNodes;
    std::vector<Ipv4Address> addresses;
    std::unordered_map<uint32_t, uint16_t> sportMap;
    std::unordered_map<uint32_t, uint16_t> dportMap;
    uint32_t window;
    uint64_t rtt;
};
```

This keeps the boundary clear:

- topology helpers own context construction
- workload helper owns workload installation and progression

## Topology Helper Integration

### `LeafSpineSimHelper`

The first intended consumer is `LeafSpineSimHelper`.

Add a thin integration surface:

```cpp
void SetAiWorkloadConfig(const AiWorkloadConfig& config);
void SetAiWorkloadScenario(const AiWorkloadScenario& scenario);
```

Internally, `LeafSpineSimHelper` should maintain:

- an `AiWorkloadHelper`
- a boolean flag indicating whether AI workload mode is active

In `CreateTraffic()`:

- if no AI workload is configured, keep the existing traffic path
- if AI workload is configured, build `AiWorkloadTopologyContext` and call `AiWorkloadHelper::Install(...)`

This preserves the topology helper's role:

- it builds nodes, addresses, and RDMA parameters
- it does not understand Zipf generation, matrix normalization, or collective runtime logic

### Other Topology Helpers

The same pattern can later be reused for:

- `StarSimHelper`
- other RDMA-capable topology helpers

No new topology-specific AI helper subclasses are needed in the first version.

## Runtime Behavior

### For `AllToAllV`

Runtime semantics should be:

- each round selects the corresponding normalized group matrices
- scheduler expands every non-zero off-diagonal matrix entry into one RDMA flow
- tracker counts completed flows and advances once the round is done

This makes `zipfian_incast` immediately usable because it already normalizes to `AllToAllV`.

### For Existing Collective Types

Existing ring and tree runtime logic should continue to live in scheduler and tracker, but should consume scenario-derived runtime data rather than bespoke initialization paths.

The first version does not need to fully redesign those algorithms. It only needs to move ownership boundaries so they fit behind the helper abstraction.

## Error Handling

Fail fast on:

- empty groups
- inconsistent group sizes for matrix-driven workloads
- non-square matrices
- non-zero diagonal entries
- unsupported config combinations
- zero or missing message sizes where a positive size is required
- invalid topology context such as missing node addresses

Do not silently repair malformed workload definitions.

## Testing Strategy

Minimum verification scope:

1. scenario validation tests
   - reject empty groups
   - reject mismatched matrix dimensions
   - reject non-zero diagonal
2. generator tests
   - generate a valid `zipfian_incast` matrix for a small group
   - verify hottest receiver total equals `baseSizeBytes`
   - verify diagonal remains zero
3. helper normalization tests
   - config path and explicit scenario path both reach the same normalized internal form
4. integration smoke test
   - attach an AI workload to `LeafSpineSimHelper`
   - confirm the simulation installs and starts RDMA flows without manual scheduler wiring

## Migration Plan

Implementation should proceed in this order:

1. add normalized scenario types and validation
2. implement generator for `zipfian_incast`
3. add `AiWorkloadHelper` and installer
4. refactor existing scheduler/tracker behind the new helper boundary
5. add `LeafSpineSimHelper` integration
6. add tests and a small smoke example if needed

## Why This Design

This design keeps workload definition, workload generation, runtime scheduling, and topology setup in separate modules with clear ownership.

That directly matches the intended user model:

- topology helpers provide the environment
- AI workloads provide the communication behavior
- the same workload can later be attached to multiple topologies

It also avoids repeating the matrix-helper mistake in reverse: the workload should not be hidden inside a specific sim helper when the actual reusable unit is the workload itself.
