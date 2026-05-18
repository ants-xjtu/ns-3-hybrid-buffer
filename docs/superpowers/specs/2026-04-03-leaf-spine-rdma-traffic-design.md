# Leaf-Spine RDMA Traffic Helper Design

## Summary

Extend `LeafSpineSimHelper` so it can generate explicit RDMA traffic from a CSV file, alongside its existing TCP/UDP and CDF-based traffic generation paths.

The first version only supports file-driven explicit flows. Each RDMA flow is described by source server, destination server, payload size, and start time. All other RDMA parameters use helper-level defaults derived from the current topology unless explicitly configured later.

## Goals

- Add RDMA traffic generation to `LeafSpineSimHelper`.
- Keep RDMA traffic integrated into the helper's existing traffic lifecycle.
- Support loading explicit RDMA flows from a CSV file.
- Minimize required user input for each flow record.
- Fail fast on malformed or inconsistent RDMA flow input.

## Non-Goals

- No random RDMA flow generation from CDF in this change.
- No mixed per-flow RDMA tuning in the CSV file.
- No refactor of existing TCP/UDP/CDF traffic code beyond the minimum needed to add RDMA cleanly.
- No standalone RDMA-only helper outside `LeafSpineSimHelper`.

## User-Facing Design

### New Helper API

Add a new configuration entry point to `LeafSpineSimHelper`:

```cpp
void ConfigRdmaTraffic(const std::string& rdmaFlowFile);
```

Add a new traffic creation routine:

```cpp
void CreateRdmaTraffic();
```

The new API follows the same pattern already used by the helper for CDF-driven traffic: configuration happens first, then `CreateTraffic()` dispatches the concrete traffic creation logic during simulation setup.

### CSV Format

The RDMA flow input file uses CSV with a required header row:

```text
src_server_id,dst_server_id,size_bytes,start_time_ns
```

Each subsequent row defines one RDMA flow:

- `src_server_id`: zero-based source server index
- `dst_server_id`: zero-based destination server index
- `size_bytes`: total bytes written by the RDMA flow
- `start_time_ns`: flow start time in integer nanoseconds

No optional columns are supported in the first version. This keeps parsing deterministic and matches the agreed minimal flow model.

## Internal Design

### Data Model

Add a dedicated RDMA flow record to `LeafSpineSimHelper`, for example:

```cpp
struct RdmaFlowSpec
{
    uint32_t srcServerId;
    uint32_t dstServerId;
    uint64_t sizeBytes;
    uint64_t startTimeNs;
};
```

Add helper state for RDMA traffic:

- `std::string m_rdmaFlowFile`
- `std::vector<RdmaFlowSpec> m_rdmaFlows`
- `bool m_enableRdmaTraffic`
- `uint16_t m_rdmaDefaultPg`
- `uint32_t m_rdmaDefaultWindow`
- `Time m_rdmaDefaultBaseRtt`
- `Time m_rdmaDefaultStopTime`

These defaults are helper-wide, not per-flow.

### Configuration Flow

`ConfigRdmaTraffic()` is responsible for:

1. Storing the CSV path.
2. Parsing and validating the file.
3. Populating `m_rdmaFlows`.
4. Enabling the RDMA traffic path only when parsing succeeds.

Parsing should be implemented in a private helper such as:

```cpp
void LoadRdmaFlowsFromCsv(const std::string& path);
```

Keeping parsing separate makes `ConfigRdmaTraffic()` small and keeps file-format logic isolated from public API code.

### Traffic Creation Flow

`CreateTraffic()` remains the single orchestration entry point, but it should only invoke traffic generators whose configuration is present.

RDMA traffic should be created by calling `CreateRdmaTraffic()` when:

- `m_enableRdmaTraffic` is true, and
- `m_rdmaFlows` is not empty.

`CreateRdmaTraffic()` should:

1. Iterate over `m_rdmaFlows`.
2. Validate source and destination indices against `GetServerCount()`.
3. Resolve source and destination IPv4 addresses from `m_serverInterfaces`.
4. Allocate a source and destination port for the flow from a helper-managed RDMA port counter.
5. Construct `RdmaClientHelper` with helper-level defaults plus flow-specific fields.
6. Install the application on the source server node.
7. Set application `StartTime` to `NanoSeconds(startTimeNs)`.
8. Set application `StopTime` to the helper RDMA default stop time.

Unlike the TCP path, RDMA flow creation does not create a `PacketSink` application. The existing `RdmaClient` implementation delegates flow setup to the node-local `RdmaDriver` in `StartApplication()`, so the helper only needs to install RDMA client applications on source nodes.

## Default Behavior

Use helper-level defaults that match the current leaf-spine topology:

- `pg = 0`
- `window = GetBdp()`
- `baseRtt = GetRtt()`
- `stopTime = m_stopTime`

This keeps the first version easy to use while still producing topology-consistent RDMA flows.

## Validation Rules

The CSV parser should reject the file unless all of the following hold:

- The file can be opened.
- The first row exactly matches `src_server_id,dst_server_id,size_bytes,start_time_ns`.
- Every data row has exactly 4 fields.
- Every field parses as an unsigned integer.
- `size_bytes > 0`.
- `src_server_id < GetServerCount()`.
- `dst_server_id < GetServerCount()`.
- `src_server_id != dst_server_id`.

All validation failures should terminate configuration with `NS_FATAL_ERROR` and include the file path and row number.

## Error Handling

In addition to CSV validation, `CreateRdmaTraffic()` should verify that each source node has an attached `RdmaDriver` before installing or starting RDMA applications. If a node is missing the driver, fail immediately with a clear fatal error instead of allowing the issue to surface later from deep inside `RdmaClient::StartApplication()`.

The design intentionally prefers strict failure over silent skipping because traffic input files are generated artifacts and should be corrected at the source.

## Testing Strategy

The minimum verification scope for implementation is:

1. A single valid RDMA flow from one server to another.
2. Multiple valid RDMA flows with different `start_time_ns` values to confirm staggered launch.
3. Invalid CSV cases:
   - bad header
   - out-of-range server id
   - identical source and destination
   - zero size
   - missing or non-numeric field

Validation is successful when valid inputs run to completion and invalid inputs fail with direct, file-and-line-oriented diagnostics.

## Implementation Notes

- Keep RDMA-specific state and parsing logic separate from the existing `m_flows` path used by socket traffic.
- Do not overload the existing flow structure with RDMA-only semantics.
- Preserve current helper behavior for non-RDMA traffic.
- Prefer small private helpers over expanding `CreateTraffic()` into a large conditional block.

## Risks

- `GetBdp()` returns `uint64_t`, while the RDMA helper constructor currently expects a `uint32_t` window. The implementation must choose a safe conversion strategy and fail or clamp explicitly if the topology-derived BDP exceeds the RDMA window type.
- Current worktree state already contains untracked RDMA-related files. The implementation should not assume those files are finalized and should avoid broad refactors while integrating the helper.

## Recommended Next Step

Write an implementation plan focused on:

1. Header and state additions in `LeafSpineSimHelper`.
2. CSV parsing and validation helpers.
3. RDMA traffic creation and `CreateTraffic()` integration.
4. Targeted verification with one valid and several invalid flow files.
