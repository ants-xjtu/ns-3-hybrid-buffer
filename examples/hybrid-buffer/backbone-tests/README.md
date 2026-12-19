# Backbone UDP Traffic Matrix

## Reproduce the archived workloads

The [workload archive](../star-sim-backbone-tests/workload-archive/) contains
the simulator inputs for eight loads from 20% to 90%. Each load uses 128 ports
at 50 Gbps and a 400 µs traffic window. The artifact's `run.py` selects this
archive for the main evaluation, ablation and Themis sweep.

After configuring ns-3 with examples enabled, run these examples from the
ns-3 repository root to replay DT at 20% load.

```bash
archive=examples/hybrid-buffer/star-sim-backbone-tests/workload-archive
./run-star-sim-backbone-pcap-trace.sh --baseline-bm dt --start-load-percent 20 \
  --end-load-percent 20 --trace-root "$archive/mawi-trace" --skip-generate 1
./run-star-sim-backbone-traffic-matrix.sh --baseline-bm dt --loads 20 \
  --precomputed-matrix-dir "$archive/sndlib"
```

The MAWI runner reads 128 per-port CSVs for each load. The SNDlib runner
reads `50G-<load>%/matrix.txt` directly and skips XML selection and conversion.

## Run with local inputs

Without these archive options, the standalone scripts use local data under
`examples/hybrid-buffer/`. Git ignores the working directories and conversion cache.

- **MAWI** reads 128 per-port CSVs per load from
  `star-sim-backbone-tests/traces/50G-400us-400us/prefix-ecmp-8way-timeslice-400us/<load>%/`.
  Use `--trace-root DIR` to select another trace tree.
- **SNDlib** reads hourly XML files from `sndlib/directed-brain-1hour-over-375day/`.
  For September 2012, supply 720 consecutive hours starting at midnight on September 1.
  The runner caches converted matrices under `star-sim-backbone-tests/traffic-matrix/`.

After configuring ns-3 with examples enabled, run either workload from the ns-3
repository root. These examples run DT at 20% load.

```bash
./run-star-sim-backbone-pcap-trace.sh --baseline-bm dt --start-load-percent 20 --end-load-percent 20
brain=examples/hybrid-buffer/sndlib/directed-brain-1hour-over-375day
./run-star-sim-backbone-traffic-matrix.sh --baseline-bm dt --loads 20 \
  --epoch-xml "$brain/demandMatrix_1min_20120901-0000_brain.xml"
```

Both runners support eight loads from 20% to 90% in steps of 10 percentage points.
They share a 128-port, 50 Gbps topology and a 400 µs traffic window.

## What This Adds

This directory contains a file-driven backbone traffic-matrix workflow for single-switch UDP experiments.

The workflow has two parts:

1. An offline generator that writes a multi-epoch `N x N` traffic matrix file.
2. An ns-3 example that reads that file and expands each non-zero `M[i][j]` entry into a UDP flow active during that epoch.

This was added for backbone experiments where:

- the number of ports is configurable
- each epoch duration is configurable
- traffic is described as a sequence of bandwidth matrices rather than handwritten per-flow entries

## Files Added Or Changed

The implementation introduced these files:

- `examples/hybrid-buffer/CMakeLists.txt`
  - adds the `backbone-tests` subdirectory to the example build
- `examples/hybrid-buffer/backbone-tests/CMakeLists.txt`
  - builds the backbone matrix example with the reusable matrix parser/helper sources
- `examples/hybrid-buffer/applications/traffic-matrix-scenario.h`
  - reusable matrix data model and parser API
- `examples/hybrid-buffer/applications/traffic-matrix-scenario.cc`
  - parser and validator for the multi-epoch matrix file format
- `examples/hybrid-buffer/applications/traffic-matrix-app-helper.h`
  - reusable matrix-to-UDP-flow install helper
- `examples/hybrid-buffer/applications/traffic-matrix-app-helper.cc`
  - expands each non-zero matrix entry into `AddFlow(...)` calls
- `examples/hybrid-buffer/helper/matrix-star-sim-helper.h`
  - reusable star helper that owns a traffic-matrix scenario
- `examples/hybrid-buffer/helper/matrix-star-sim-helper.cc`
  - loads or accepts a scenario and installs matrix traffic in `CreateTraffic()`
- `examples/hybrid-buffer/backbone-tests/hybrid-buffer-test-backbone-matrix-udp.cc`
  - self-test path and smoke-run path using the reusable matrix helper stack
- `examples/hybrid-buffer/backbone-tests/matrix-sample-valid-4x4.txt`
  - valid sample input
- `examples/hybrid-buffer/backbone-tests/matrix-sample-invalid-diagonal.txt`
  - invalid sample for diagonal validation
- `examples/hybrid-buffer/backbone-tests/matrix-sample-invalid-feasible.txt`
  - invalid sample for feasible-mode row/column capacity validation
- `examples/hybrid-buffer/tools/generate-backbone-traffic-matrix.py`
  - offline matrix generator
- `examples/hybrid-buffer/tools/convert-sndlib-xml-to-backbone-matrix.py`
  - converts SNDlib XML epochs into backbone matrix files and can scale each epoch to a target switch load

## Matrix File Format

The matrix file is plain text. Example:

```text
num_ports 4
port_rate_gbps 100
num_epochs 2
epoch_duration_us 1000
mode feasible

epoch 0
0 10 20 0
5 0 0 15
0 10 0 5
0 0 10 0

epoch 1
0 0 30 10
10 0 0 20
5 5 0 0
15 0 5 0
```

Meaning:

- `num_ports`: switch port count
- `port_rate_gbps`: per-port line rate
- `num_epochs`: number of matrix epochs
- `epoch_duration_us`: duration of each epoch
- `mode`:
  - `feasible`: every row sum and every column sum must be `<= port_rate_gbps`
  - `oversubscribed_dst`: every row sum must be `<= port_rate_gbps`, column sums may exceed it

Each `epoch k` block must contain exactly `num_ports` rows and each row must contain exactly `num_ports` values.

Rules:

- unit is always `Gbps`
- diagonal entries must be `0`
- negative values are rejected

## How To Build

If examples are not enabled yet:

```bash
./ns3 configure --enable-examples
```

Build the example:

```bash
./ns3 build hybrid-buffer-test-backbone-matrix-udp
```

## How To Verify Quickly

Run the parser self-test:

```bash
./ns3 run "hybrid-buffer-test-backbone-matrix-udp --SelfTest=1 --MatrixFile=examples/hybrid-buffer/backbone-tests/matrix-sample-valid-4x4.txt --InvalidDiagonalFile=examples/hybrid-buffer/backbone-tests/matrix-sample-invalid-diagonal.txt --InvalidFeasibleFile=examples/hybrid-buffer/backbone-tests/matrix-sample-invalid-feasible.txt"
```

Expected result:

- exit code `0`

You can also verify the invalid files individually:

```bash
./ns3 run "hybrid-buffer-test-backbone-matrix-udp --ExpectFailureFile=examples/hybrid-buffer/backbone-tests/matrix-sample-invalid-diagonal.txt"
./ns3 run "hybrid-buffer-test-backbone-matrix-udp --ExpectFailureFile=examples/hybrid-buffer/backbone-tests/matrix-sample-invalid-feasible.txt"
```

Expected result:

- both commands fail by design

## How To Generate A Matrix File

Example:

```bash
python3 examples/hybrid-buffer/tools/generate-backbone-traffic-matrix.py \
  --num-ports 8 \
  --num-epochs 3 \
  --epoch-duration-us 2000 \
  --port-rate-gbps 100 \
  --mode feasible \
  --seed 11 \
  --load 0.6 \
  --output /tmp/backbone-matrix-8x8.txt
```

Required generator arguments:

- `--num-ports`
- `--num-epochs`
- `--epoch-duration-us`
- `--port-rate-gbps`
- `--mode`
- `--seed`
- `--load`
- `--output`

## How To Convert SNDlib XML Datasets

If you have SNDlib XML demand-matrix directories such as:

- `examples/hybrid-buffer/sndlib/directed-geant-uhlig-15min-over-4months-ALL`
- `examples/hybrid-buffer/sndlib/directed-germany50-DFN-aggregated-5min-over-1day`

use:

```bash
python3 examples/hybrid-buffer/tools/convert-sndlib-xml-to-backbone-matrix.py \
  --input-dir examples/hybrid-buffer/sndlib/directed-germany50-DFN-aggregated-5min-over-1day \
  --output-dir /tmp/germany50-scaled \
  --epoch-duration-us 15000 \
  --target-switch-load 0.7
```

Behavior:

- reads all XML files in sorted filename order
- keeps the node order from the XML files
- converts each XML file to one `N x N` epoch
- defaults to `port_rate_gbps = 100`
- defaults to `mode = oversubscribed_dst`
- lets you override the emitted epoch duration with `--epoch-duration-us`
- if `--target-switch-load` is provided, scales each epoch independently so that:
  - `sum(M[i][j])` moves toward `target_switch_load * num_ports * port_rate_gbps`
  - each source row remains `<= port_rate_gbps`
  - destination columns may exceed `port_rate_gbps`
- packs every `100` epochs into one output file
- pads the final output file with all-zero epochs until it also has `100` epochs
- auto-derives `epoch_duration_us` from XML `granularity`
- prints a short conversion summary including input/output paths and emitted epoch ranges

To derive each source port's traffic distribution from SNDlib demands, use `zipf_incast`:

```bash
python3 examples/hybrid-buffer/tools/convert-sndlib-xml-to-backbone-matrix.py \
  --input-dir examples/hybrid-buffer/sndlib/directed-germany50-DFN-aggregated-5min-over-1day \
  --output-dir /tmp/germany50-zipf \
  --mode zipf_incast \
  --target-switch-load 0.7
```

For every source port, the converter sorts all non-self destinations by their SNDlib demand in
descending bandwidth order (missing demands are zero; destination index breaks ties), assigns Zipf
weights to that order, and normalizes every source row to
`target_switch_load * port_rate_gbps`. `--zipf-alpha` defaults to `0.8`.

To preserve each source port's original SNDlib demand proportions while fixing its offered load, use `demand_weighted`:

```bash
python3 examples/hybrid-buffer/tools/convert-sndlib-xml-to-backbone-matrix.py \
  --input-dir examples/hybrid-buffer/sndlib/directed-germany50-DFN-aggregated-5min-over-1day \
  --output-dir /tmp/germany50-demand-weighted \
  --mode demand_weighted \
  --port-rate-gbps 200 \
  --target-switch-load 0.7
```

For source `i` and destination `j`, this emits
`M[i][j] = target_switch_load * port_rate_gbps * D[i][j] / sum_j(D[i][j])`.
Thus every source row sums to the requested load while its non-zero OD demand ratios are unchanged.
If a source has no non-self demand in an epoch, its requested load is divided uniformly over the
other destinations.

`demand_weighted` can smooth this distribution with one parameter:
`p' = (1 - uniform_mix) * p + uniform_mix / (num_ports - 1)`.
`--uniform-mix` defaults to `0`, which preserves the raw demand proportions. Use
`--uniform-mix 0.5` for an equal blend of raw demand proportions and uniform traffic.

To rebuild the September 2012 BRAIN matrices, place the 720 hourly XML files in
the directory below. The `group_weighted` mode aggregates the raw OD matrix
by the alphabetic node-name prefix, assigns independent logical ports to each prefix group, and
hashes raw OD flows onto the source and destination groups' logical ports:

```bash
brain=examples/hybrid-buffer/sndlib/directed-brain-1hour-over-375day
./run-star-sim-backbone-traffic-matrix.sh --kind brain --prepare-only 1 \
  --epoch-xml "$brain/demandMatrix_1min_20120901-0000_brain.xml"
```

Group-to-group and group-internal totals are preserved, every source port remains at or below its
line rate, the diagonal remains zero, and destination ports are deliberately not capacity-capped.
The generated `group-port-map.csv` records `logical_port,prefix,group_port_index`. Groups with
positive internal traffic receive at least two ports; generation fails instead of silently dropping
traffic when the requested port count cannot satisfy a group's source capacity. Heatmaps project
raw prefix-block demand to the group map's logical-port resolution and compare it with the unchanged
converted matrix, while the hotspot plot continues to show the converted logical ports.

By default, `--group-hash-mode direct` processes each epoch's non-zero raw ODs from small to large.
For a source prefix group with scaled outgoing demand `S_g` and `K_g` assigned logical source ports,
the converter uses the per-epoch soft cap `T_g = S_g / K_g`. It hashes each OD to a preferred
logical port in that source group. If the preferred port has enough remaining `T_g` budget, the
complete scaled OD is placed there. Otherwise, the OD is split only across ports in the same source
group, using a deterministic hash-derived pseudo-random order until all of its traffic is assigned;
an OD never spills to another source prefix group. Each resulting source-port/raw-OD fragment is
then hashed to one logical port in the destination prefix group using the source group prefix and
both original node IDs. Cross-group fragments of the same raw OD therefore share one destination
port. Intra-group fragments still exclude their own logical source port from the destination
candidates to keep the matrix diagonal zero. This makes source-port totals within each source group
equal up to numeric rounding; it does not promise equal totals across different groups.
Destination ports remain deliberately uncapped. Use `--group-hash-mode buckets
--group-hash-buckets N` for the optional smoothing mode; `N` is the exact bucket count for each
source-port/destination-group flow. The bucket mode and all direct variants are deterministic from
their structural keys and do not use a configurable hash seed. The existing `direct`,
`direct-no-source-prefix`, and `buckets` modes remain unchanged; this adds another
source-prefix-aware direct variant.

Use `--group-hash-mode direct-no-source-prefix` to keep the complete `direct` source-port
assignment, per-group soft caps, and deterministic spill behavior while changing only the
destination-port hash key. The existing `direct` key is
`source_prefix|source_node_id|destination_node_id`; the new mode uses
`source_node_id|destination_node_id`. Its spill ordering uses
`sourceNode|destinationNode|sourcePort`, with neither the literal `spill` label nor
`sourcePrefix`; the existing `direct` mode continues to use
`spill|sourceNode|destinationNode|sourcePort`. BRAIN source node IDs already contain their
alphabetic prefix, so the new mode remains source-aware, but it deliberately produces a different
concrete destination-port permutation. The changed spill key is recorded as mapping version v2,
with its own matrix-cache identity. Its cache and result feature directories also carry a
`direct-no-source-prefix` suffix, so running it does not replace the existing `direct` artifacts.

Use `--group-hash-mode direct-source-prefix` to keep the `direct` OD processing order, per-group
soft caps, and same-group spill behavior while also including the source prefix in the preferred
source-port hash. The preferred source-port key is
`sourcePrefix|sourceNode|destinationNode`. Its spill ordering uses
`sourcePrefix|sourceNode|destinationNode|sourcePort`, deliberately omitting only the literal
`spill` purpose label. The existing `direct` mode continues to use
`spill|sourceNode|destinationNode|sourcePort`; `direct-no-source-prefix` uses its separate
no-prefix, no-label spill key, so neither existing mode's spill behavior is changed. The
destination-port key in the new mode is the same as `direct`,
`sourcePrefix|sourceNode|destinationNode`. Thus this mode changes the deterministic source-port
permutation without allowing an OD to spill across source groups or providing a stronger
load-balancing guarantee. BRAIN source node IDs already include their alphabetic prefix, so the
added field is primarily an explicit group-aware input rather than new node identity. The changed
spill key is recorded as mapping version v2, with its own matrix-cache identity and
`direct-source-prefix` suffix in cache and result feature directories; the three existing modes
and their artifacts are not replaced.

`demand_fitted` uses iterative proportional fitting (IPF/RAS). It fixes every source port's
outgoing traffic at `target_switch_load * port_rate_gbps`, preserves the original demand's
global destination shares, and fits the KL-closest OD matrix to that prior. This retains the
overall demand structure more closely than independent row normalization:

```bash
python3 examples/hybrid-buffer/tools/convert-sndlib-xml-to-backbone-matrix.py \
  --input-dir examples/hybrid-buffer/sndlib/directed-germany50-DFN-aggregated-5min-over-1day \
  --output-dir /tmp/germany50-demand-fitted \
  --mode demand_fitted \
  --port-rate-gbps 200 \
  --target-switch-load 0.7
```

For this mode, `--uniform-mix` blends the OD-fitting prior with global uniform off-diagonal
traffic. A positive value gives every OD pair support when a sparse raw matrix would otherwise
make IPF infeasible.

`--destination-uniform-mix` independently smooths the IPF destination targets. For raw
column shares `q_j`, it uses `q'_j = (1 - lambda) * q_j + lambda / num_ports`.
It defaults to `0`; use `0.5` to blend each original destination share equally with a uniform
share. This reduces destination hotspots while preserving every source port's offered load.

The traffic-matrix runner also accepts `--flow-start-mode load-aware`. For each
load, it reads the generated sampled matrix and computes the total idle budget as
`num_epochs * epoch_duration_us * (1 - load_percent / 100)`, then passes that
numeric value with `FlowStartMode=load-aware`. For each destination/output link,
the C++ helper counts its flows as `N_dst`, uses `mean_gap = total_idle / N_dst`, includes
the first gap, randomly permutes those flows, and accumulates each generated gap in that
random order. The permutation is reproducible through ns-3 `RngSeed`/`RngRun`; it is not
derived from source-port order.
For example, `--epoch-duration-us 400 --epoch-sample-count 1 --loads 80`
produces an `80us` total idle budget, not a per-flow mean. This mode requires
`--flow-start-mean-us auto` and loads below `100%`; `auto` is resolved by the
wrapper before passing numeric arguments to C++. `random` and `zero` retain their
existing behavior.

`--flow-start-mode load-aware-incast` is a single-batch, safe-window incast model. For each
destination, let `B_dst` be the sum of the wire bytes of all flows targeting that destination.
`B_dst` determines the source and destination-egress drain constraints. Define

`reserved_dst = max(max_i(8 * B_i / C_source_app), 8 * B_dst / C_out)`

where `B_i` is one source flow's wire bytes, `C_source_app` is its application sending rate, and
`C_out` is the physical egress rate of the destination. Here `W_available` is the matrix traffic
window (the matrix duration); the simulation drain guard is not part of the random start budget.
The safe sampling window is `W_safe = W_available - reserved_dst`. The helper uses a
fixed `p = 0.95`, sets the nominal exponential mean to
`mean_dst = -W_safe / ln(1 - p)`, approximately `W_safe / 3`, and sets `Bound = W_safe`.
It samples once per destination and assigns that exact start time to every flow in the batch;
destination streams are independent and reproducible through ns-3 `RngSeed`/`RngRun`. If
`W_safe == 0`, the batch starts immediately; if `W_safe < 0`, configuration fails. Because ns-3
truncates exponential samples at `Bound`, the actual bounded mean is smaller than the nominal
mean. This is a single-batch model; it does not generate the repeated batch arrivals of the full
CDF symmetric helper.

```bash
./run-star-sim-backbone-traffic-matrix.sh --enable-baseline --loads 80 \
  --epoch-duration-us 400 --epoch-sample-count 1 --flow-start-mode load-aware
```

Pass `--enable-baseline-plot` (or the corresponding ablation/Themis-varients
plot switch) to render summary figures for that BM view. Add
`--enable-traffic-analysis-plot` to generate flow-size CDF, traffic-demand
heatmap, and destination-hotspot figures. The output is kept separate from
the simulation data:

```text
<scenario-output>/
  data/runs/<bm>/<load>/
  data/summary/by-load/<load>/*.csv
  data/summary/across-load/*.csv
  plots/<algorithm-view>/per-load/<load>/*.{png,pdf}
  plots/<algorithm-view>/across-load/*.{png,pdf}
  plots/traffic-analysis/per-load/<load>/*.{png,pdf}
  logs/summary/
```

Traffic-analysis figures are generated once below
`plots/traffic-analysis/per-load/`, independently of the enabled algorithm
views. Their stage logs are `logs/summary/plot-traffic-analysis-flow-size-cdf.log`
and `logs/summary/plot-traffic-analysis-heatmap.log`. The plot switches can be
used with `--plot-only` to regenerate figures from existing summary CSVs;
there are no `--auto-*` or manual ablation-group switches.

Example for GEANT:

```bash
python3 examples/hybrid-buffer/tools/convert-sndlib-xml-to-backbone-matrix.py \
  --input-dir examples/hybrid-buffer/sndlib/directed-geant-uhlig-15min-over-4months-ALL \
  --output-dir /tmp/geant-scaled \
  --epoch-duration-us 15000 \
  --target-switch-load 0.7
```

Example outputs:

- `/tmp/germany50-scaled/part-000.txt`
- `/tmp/germany50-scaled/part-001.txt`
- `/tmp/germany50-scaled/part-002.txt`

Each completed traffic-matrix case records its effective configuration in
`reproducibility-config.txt`. A matching case is reused automatically. A
completed case with a different configuration is removed and rerun in place;
an incomplete case still requires `--force-rerun` before it is replaced.

## Shared MAWI and SNDlib summaries and plots

Both runners use the same two tools in `examples/hybrid-buffer/tools/`.
`process_backbone_summary_data.py` scans all algorithms and loads in the
scenario's `data/runs/`, including earlier batches. It reads the final
`sram_dropped_pkts` and `dram_dropped_pkts` counters from each run's
`tm-stats` CSV. The common BM summary includes the numeric load and the
original load label, such as `20%` for MAWI or `50G-20%` for SNDlib.
MAWI derives the traffic matrix from generated flows. SNDlib retains the
matrix and epoch metadata for the selected samples.

To rebuild summaries from existing runs, set `scenario` to the directory
containing `data/runs/` and run the appropriate command from the repository
root. For a MAWI trace, supply the total trace duration, bin width, link
rate and port count for that scenario. This example uses one 400 µs segment.

```bash
python3 examples/hybrid-buffer/tools/process_backbone_summary_data.py \
  --results-root "$scenario/data/runs" --output-dir "$scenario/data/summary" \
  --segment-us 400 --input-bin-us 400 --link-gbps 50 --port-count 128
```

For SNDlib the matrix files supply the timing and rate information.

```bash
python3 examples/hybrid-buffer/tools/process_backbone_summary_data.py \
  --results-root "$scenario/data/runs" --output-dir "$scenario/data/summary"
```

`plot_backbone_summary_outputs.py` reads the per-load CSVs. The plot view
selects the algorithms to display. The following command works for either
scenario.

```bash
python3 examples/hybrid-buffer/tools/plot_backbone_summary_outputs.py \
  --data-dir "$scenario/data/summary/by-load" --image-root "$scenario/plots/baseline" \
  --group baseline --bm bbm,dt --stage across-load
```

The runners generate congested VOQ plots for each selected algorithm view.
Use `--stage buffer-usage` with the plotting tool to render the larger buffer
time series separately. The runner option `--plot-only` reuses the current
CSVs. Rebuild older summaries first to include all algorithms and refresh
the SNDlib SRAM and DRAM drop counters.

## PCAP experiment options

The PCAP workflow is launched with `run-star-sim-backbone-pcap-trace.sh`.

Flow start offsets are selected with `--flow-start-mode`:

- `random` samples an exponential offset using `--flow-start-mean-us` (`auto`
  retains the simulator's existing automatic mean).
- `load-aware` computes the total idle budget separately for each load as
  `segment-us * segments-per-trace * (1 - load-percent / 100)`, then passes it
  with `FlowStartMode=load-aware`. For each destination/output link, C++ counts
  its flows as `N_dst`, uses `mean_gap = total_idle / N_dst`, includes the first gap, and accumulates
  the generated gaps in a seed-controlled random flow order. Aggregate flows are shuffled
  across sources; non-aggregate traces preserve trace-time order while shuffling flows from
  different sources within the same timestamp. Keep `--flow-start-mean-us auto`; for
  one `400us` segment at `80%`, the total idle budget is `80us`, not a per-flow
  mean. `auto` is resolved by the wrapper; `random` and `zero` are unchanged.
- `load-aware-incast` is the single-batch, safe-window variant. For destination `dst`, `B_dst` is
  the sum of the wire bytes of every flow/event targeting `dst`; it determines both source and
  destination-egress drain constraints. With `B_i` denoting one source flow's bytes,
  `C_source_app` its application sending rate, and `C_out` the physical destination-egress rate,
  the reserved time is
  `reserved_dst = max(max_i(8 * B_i / C_source_app), 8 * B_dst / C_out)`. For a normal PCAP,
  `W_available` is the original trace traffic window; the simulation drain guard is not part of
  the random start budget. A single-timestamp trace instead falls back to the simulation/drain
  window. Then `W_safe = W_available - reserved_dst`. The helper fixes `p = 0.95`,
  uses nominal exponential mean `mean_dst = -W_safe / ln(1 - p)`, approximately `W_safe / 3`,
  and sets `Bound = W_safe`. One offset is sampled per destination and shared by every flow in
  that batch; different destinations use independent ns-3 random streams. `W_safe == 0` starts
  the batch immediately, while `W_safe < 0` fails configuration. The bounded distribution's
  actual mean is smaller than its nominal mean because ns-3 truncates samples at `Bound`.
  Aggregate and non-aggregate PCAP modes have the same `B_dst`: aggregate mode combines events
  per source/destination, while non-aggregate mode keeps one flow per event but intentionally
  folds the original event `time_us` values into one shared destination start. This is a
  single-batch model, not the repeated-batch CDF symmetric generator.
- `zero` disables randomized start offsets.

- Summary CSV data is generated by default after simulation. Use
  `--no-summary-data` only when this processing must be skipped.
- `--topology-yaml FILE` directly selects the topology description passed to
  the scenario. Its default is
  `scenarios/topologyBackBoneStar128x50G.yaml`. For the default profile,
  configuration directories are created directly below `--run-root` without
  an additional topology-named scenario directory.
- `--enable-baseline`, `--enable-ablation`, and
  `--enable-themis-varients` select the BM sets to simulate. Their lists are
  configured with `--baseline-bm`, `--ablation-bm`, and
  `--themis-varients-bm`, respectively.
- `--enable-baseline-plot`, `--enable-ablation-plot`, and
  `--enable-themis-varients-plot` independently enable the regular plots for
  those three BM sets. Enabling the ablation view also generates the six
  four-BM module-order comparison groups described below.
- `--enable-traffic-analysis-plot` enables flow-size CDF, traffic-heatmap,
  and hotspot-distribution plots below the independent
  `plots/traffic-analysis/` tree. These stages run once rather than being
  duplicated into each algorithm comparison view.
- `--plot-only` skips all simulation and renders the enabled plot views from
  existing `data/summary/by-load` CSVs.

For the complete three-module ablation cube, `--enable-ablation-plot`
automatically writes six module-order comparisons below
`<scenario-output>/plots/ablation/ablation-comparisons/<module-order>/`.
Each group follows one complete module-addition path: the zero-module `dt`,
the corresponding one-module BM, the corresponding two-module BM, and the
three-module `bbm`. For example, `spill-bandwidth-aware-proactive` compares
`dt`, `dt-spill`, `bbm-reactive`, and `bbm` in that order. Every figure is an
ordinary four-line chart with load on the x-axis and the original metric and
units on the y-axis. Pairwise off/on groups and filled stacked-area figures
are no longer generated.

Baseline, ablation, and Themis-varients are plotting views rather than
simulation namespaces. When multiple `--enable-*` data sets are selected,
their ordered BM union runs each `(BM, load)` only once. Shared output uses
this layout:

```text
<scenario-output>/
  data/runs/<bm>/<load>/
  data/summary/by-load/<load>/*.csv
  data/summary/across-load/bm-summary.csv
  plots/<algorithm-view>/per-load/<load>/*.{png,pdf}
  plots/<algorithm-view>/across-load/*.{png,pdf}
  plots/traffic-analysis/per-load/<load>/*.{png,pdf}
  plots/ablation/ablation-comparisons/<module-order>/*.{png,pdf}
  logs/simulation/<bm>/<load>.log
  logs/summary/*.log
```

Each `bm-summary.csv` reports `worst_port_sram_hit_rate` as a fraction from 0 to 1.
For each policy and load, the postprocessor sums final dequeue counters by
output port across priorities and sampled epochs. It uses the policy's SRAM
hit-rate formula and takes the minimum over active ports. If the counters
are incomplete or no port is active, the value is `NaN`.

The runner-facing name for the portwise Themis SBM variant includes both DT
thresholds: `themis-sbm-o<swap-out-alpha>-i<swap-in-alpha>`. Decimal points use
`p` so the value is safe in directory names; for example, the default portwise
configuration is `themis-sbm-o4-i0p125`. The C++ scenario receives this same BM
name and reads both alpha values directly from it. Explicit alpha arguments,
when supplied, must match the values encoded in the BM name.
User-facing BM lists, result directories, summary CSVs, and plot labels accept
only the canonical `themis-sbm-*` names; the earlier `themis-portwise` and
`pw-o*-i*` names are not accepted as aliases.

The default baseline set is `bbm`, `dt`, `occamy`, `pushout`, `themis`, and
`themis-sbm-o4-i0p125`. The default ablation set contains the eight DT/BBM
ablation modes. The default Themis-varients set contains `themis` and all 16 parameterized
`themis-sbm-*` cases. Because all three sets share `data/runs/`, the default
portwise case is reused when baseline and Themis-varients are enabled together
or in separate invocations with the same configuration signature.

After all selected BM/load simulations finish, the runner uses separate summary phases:

1. The parallel per-load data phase processes `(load, BM)` pairs, bounded by
   `--summary-parallel` (default `2`). It writes by-load and across-load CSV
   files below `<scenario-output>/data/summary/`.
2. After every data worker finishes, all requested plot substages start
   concurrently: flow-size CDF, traffic heatmap/hotspot, drop rate by BM,
   congested VOQ, across-load metrics, and (when the ablation view is enabled) the six
   four-BM module-order comparisons. Each substage uses `--plot-parallel`
   (default `2`) for its own load/metric workers.
3. Each `<scenario-output>/plots/<view>/` tree contains PNG/PDF files only.
   Buffer usage remains in the data CSVs and is not plotted per load.

Each plot substage writes a separate log below
`<scenario-output>/logs/summary/`:

- `plot-traffic-analysis-flow-size-cdf.log`
- `plot-traffic-analysis-heatmap.log`
- `plot-<view>-drop-rate-by-bm.log`
- `plot-<view>-congested-voq.log`
- `plot-<view>-across-load.log`
- `plot-ablation-comparisons.log` when the ablation view is enabled

Every completed or failed stage prints its wall-clock duration to the terminal
as `elapsed_s=<seconds>`, with millisecond precision. Concurrent plot
substages report their own durations independently.

Each completed run records a configuration signature in `run-complete.json`.
Matching runs are reused automatically. A completed run with a mismatched
configuration is removed and rerun in place. An incomplete directory or one
with an invalid completion marker is rejected unless `--force-rerun` is supplied.

Use `--parallel` to set the number of simulation workers and `--summary-parallel`
to set the number of workers generating summary CSVs. Each concurrent plot
substage uses `--plot-parallel` workers.
For example:

```bash
./run-star-sim-backbone-pcap-trace.sh \
  --enable-baseline \
  --enable-ablation \
  --enable-baseline-plot \
  --enable-ablation-plot \
  --enable-traffic-analysis-plot \
  --summary-parallel 8 \
  --plot-parallel 2
```

## How To Run A Backbone Experiment

Example:

```bash
./ns3 run "hybrid-buffer-test-backbone-matrix-udp --SmokeRun=1 --MatrixFile=/tmp/backbone-matrix-8x8.txt --PortRate=100 --LinkDelayUs=1 --PktSize=1000 --Mtu=1500 --EnableTracing=0"
```

Important runtime parameters:

- `--MatrixFile`
  - input matrix file
- `--SmokeRun=1`
  - enables the actual simulation path
- `--PortRate`
  - must match `port_rate_gbps` in the matrix file
- `--LinkDelayUs`
  - one-way host-to-switch link delay
- `--PktSize`
  - packet size / MTU used for UDP sending
- `--EnableTracing`
  - set to `1` if you want the normal tracing path

The example writes the usual flow-monitor output:

- `flow-monitor-backbone-matrix-udp-smoke.xml`

## Reusable Helper

If another star-topology experiment wants to consume the same matrix format directly, use `MatrixStarSimHelper`:

```cpp
MatrixStarSimHelper sim("matrix-star", Seconds(0), stopTime);
sim.ConfigTopology(numPorts, DataRate("100Gbps"), DataRate("100Gbps"), MicroSeconds(1));
sim.SetMTU(1000);
sim.SetPktSize(1000);
sim.LoadTrafficMatrixFile(matrixFile);
sim.Run();
```

If the caller already has an in-memory scenario, it can bypass file I/O:

```cpp
TrafficMatrixScenario scenario = LoadTrafficMatrixScenario(matrixFile);

MatrixStarSimHelper sim("matrix-star", Seconds(0), stopTime);
sim.ConfigTopology(scenario.numPorts,
                   DataRate("100Gbps"),
                   DataRate("100Gbps"),
                   MicroSeconds(1));
sim.SetMTU(1000);
sim.SetPktSize(1000);
sim.SetTrafficMatrixScenario(scenario);
sim.Run();
```

## How It Is Connected Internally

The implementation intentionally reuses the existing star-helper flow path instead of introducing a new application type.

Data flow:

1. `generate-backbone-traffic-matrix.py`
   - writes a multi-epoch matrix file
2. `traffic-matrix-scenario.cc`
   - parses and validates the file
3. `MatrixStarSimHelper`
   - owns the scenario and invokes matrix traffic installation in `CreateTraffic()`
4. `traffic-matrix-app-helper.cc`
   - for each epoch and each non-zero `M[i][j]`, creates one UDP flow via `AddFlow(...)`
5. existing `StarSimHelper::CreateTraffic()`
   - installs `PacketSinkHelper` and `OnOffHelper`

That means the new feature is mostly a translation layer:

- matrix file -> explicit flow list -> existing UDP helper path

## If Someone Wants To Extend Or Integrate This Later

The cleanest extension points are:

### 1. Replace The Matrix Generator

If another team already has a matrix generator, they do not need to touch the C++ example as long as they emit the same text format.

Compatibility contract:

- same global header keys
- same `epoch k` block format
- values in `Gbps`
- diagonal zero

If another team already has traffic matrices from SNDlib or another source, they can also bypass the XML converter entirely and feed those matrices directly to `hybrid-buffer-test-backbone-matrix-udp` as long as they emit the same file format.

### 2. Keep The Parser, Change The Traffic Source

If someone wants to drive a different transport or a different application type:

- keep `LoadTrafficMatrixScenario(...)`
- replace `InstallMatrixTraffic(...)`

Right now `InstallMatrixTraffic(...)` is the single translation point from matrix epochs to ns-3 traffic objects.

### 3. Reuse The Parser In Another Topology

If someone later wants leaf-spine or multi-switch support, the reusable pieces are:

- `TrafficMatrixEpoch`
- `TrafficMatrixScenario`
- `LoadTrafficMatrixScenario(...)`
- `ValidateMatrixEpoch(...)`

The topology-specific part is only:

- how `src` / `dst` matrix indices are mapped to nodes
- what application/helper is installed for each non-zero entry

### 4. Add New Matrix Modes

If another capacity model is needed:

- extend generator mode handling in `generate-backbone-traffic-matrix.py`
- extend validation mode handling in `ValidateMatrixEpoch(...)`

Those two places are the current mode contract.

## Current Limitations

- only UDP is implemented in practice
- the matrix parser currently lives inside the example source, not a standalone helper library
- large `N` and many epochs create many explicit flows, because each non-zero matrix entry becomes one `AddFlow(...)`
- `--PortRate` is checked against the matrix file instead of auto-derived from it during smoke runs

## Recommended Handoff Advice

If someone else needs to connect to this later, point them to these files first:

1. `examples/hybrid-buffer/backbone-tests/hybrid-buffer-test-backbone-matrix-udp.cc`
2. `examples/hybrid-buffer/tools/generate-backbone-traffic-matrix.py`
3. `examples/hybrid-buffer/backbone-tests/matrix-sample-valid-4x4.txt`

That is enough to understand:

- the file format
- the parser and validation rules
- where matrix entries become UDP flows
