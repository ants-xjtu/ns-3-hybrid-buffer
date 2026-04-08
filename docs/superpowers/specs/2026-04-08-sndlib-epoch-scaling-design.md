# SNDlib Epoch Scaling Design

## Goal

Extend the existing SNDlib XML to backbone matrix conversion workflow so that each input XML epoch is scaled to a configurable fraction of the backbone switch's aggregate sending capacity before being written to the multi-epoch matrix format consumed by `hybrid-buffer-test-backbone-matrix-udp`.

## Context

The repository already supports:

- converting a directory of SNDlib XML demand matrices into one or more backbone matrix files
- running a single-switch UDP backbone experiment where each switch port corresponds to one matrix index
- writing one output file per fixed number of epochs, with zero-padding for the final partial group

The missing piece is workload normalization. Raw SNDlib demand values are much smaller than the intended experimental line rate of `100G` per switch port, so the converter must scale each epoch upward to a user-selected switch load while preserving the relative per-pair demand structure as much as possible.

## Input And Output

### Input

- a directory of SNDlib XML files, one file per traffic-matrix epoch
- node order inferred from the XML files
- demand values read from `<demandValue>`
- line rate per sending port, defaulting to `100 Gbps`
- target switch load ratio in `(0, 1]`
- output grouping size, defaulting to `100` epochs per file

### Output

The converter continues to emit the existing plain-text multi-epoch matrix format:

- `num_ports`
- `port_rate_gbps`
- `num_epochs`
- `epoch_duration_ms`
- `mode`
- `epoch k` blocks containing an `N x N` matrix in `Gbps`

This preserves compatibility with `hybrid-buffer-test-backbone-matrix-udp` and avoids any changes to the ns-3 reader.

## Scaling Semantics

For each epoch matrix `M`:

1. Compute the raw total demand:
   - `raw_total = sum(M[i][j])`
2. Compute the target total demand:
   - `target_total = target_switch_load * num_ports * port_rate_gbps`
3. If `raw_total == 0`, emit the all-zero epoch unchanged.
4. Otherwise scale the entire matrix by:
   - `alpha = target_total / raw_total`
5. After the global scale, enforce only sending-port limits:
   - each row sum must satisfy `sum_j M[i][j] <= port_rate_gbps`
6. Do not constrain receiving-port totals:
   - column sums may exceed `port_rate_gbps`

This matches the existing matrix mode `oversubscribed_dst`, where source ports are line-rate-limited but destination ports may be oversubscribed.

## Capacity Enforcement Algorithm

The converter will use iterative row normalization after the global scale:

1. Compute row sums.
2. For every row whose sum exceeds `port_rate_gbps`, scale that row by:
   - `row_factor = port_rate_gbps / row_sum`
3. Recompute row sums and repeat until all rows satisfy the limit or no meaningful change remains.

Because only row constraints are enforced, one full pass is mathematically sufficient once the matrix has been globally scaled, but the implementation may keep the loop structure for clarity and future extensibility.

The algorithm deliberately does not attempt to preserve the exact target total once rows are clipped. If the requested switch load cannot be achieved without violating source-port limits, the emitted epoch should represent the closest row-feasible scaled matrix produced by proportional row reduction.

## Mode And Defaults

The XML converter should default to the experiment's intended behavior:

- `port_rate_gbps = 100`
- `mode = oversubscribed_dst`
- one output file per `100` epochs
- final group padded with all-zero epochs

The user may still override `port_rate_gbps`, `epochs_per_output`, or `mode` if needed, but the primary path should require minimal flags for the common `100G` backbone experiment.

## Metadata And Observability

The converter should print a concise summary to stdout so that generated datasets are auditable without opening the files manually. The summary should include:

- input directory
- output directory
- number of ports
- number of XML epochs discovered
- `port_rate_gbps`
- `target_switch_load`
- `mode`
- output file path and covered epoch range for each emitted part

The matrix file format itself does not need new header keys for scaling provenance.

## Error Handling

The converter should fail fast when:

- the input directory does not exist
- no XML files are found
- node ordering differs across XML files
- XML granularity differs across files
- `target_switch_load` is outside `(0, 1]`
- `port_rate_gbps <= 0`
- parsed demand values are negative

Self-demands should be forced to zero in the emitted matrices even if the XML contains them.

## Testing

Validation should cover:

- a small synthetic epoch where scaling reaches the target load exactly
- an epoch where one or more rows exceed `port_rate_gbps` after global scaling and must be reduced
- zero-demand epochs
- grouped output with final zero-padding
- compatibility with the existing backbone matrix reader and smoke-run path

The implementation should keep the existing conversion path intact for datasets that do not request switch-load normalization.
