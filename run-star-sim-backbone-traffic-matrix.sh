#!/usr/bin/env bash

set -euo pipefail
shopt -s nullglob

REPO_ROOT=$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)
RUN_CWD=$(pwd -P)
TEST_NAME="star-sim-backbone-matrix"
GEANT22_TOPOLOGY_YAML="$REPO_ROOT/examples/hybrid-buffer/star-sim-backbone-tests/scenarios/topologyBackboneStarGeant22Port4MB.yaml"
GERMANY17_TOPOLOGY_YAML="$REPO_ROOT/examples/hybrid-buffer/star-sim-backbone-tests/scenarios/topologyBackboneStarGermany17Port4MB.yaml"
BRAIN_TOPOLOGY_YAML="$REPO_ROOT/examples/hybrid-buffer/star-sim-backbone-tests/scenarios/topologyBackboneStarBrain152Port4MB.yaml"
GERMANY50_TOPOLOGY_YAML="$REPO_ROOT/examples/hybrid-buffer/star-sim-backbone-tests/scenarios/topologyBackboneStarGermany50Port8MB.yaml"
RESULT_BASE="$REPO_ROOT/results/star-sim-backbone/traffic-matrix"
RUN_ROOT="$RESULT_BASE"
MATRIX_BASE="$REPO_ROOT/examples/hybrid-buffer/star-sim-backbone-tests/traffic-matrix"
OUTPUT_DIR=""
KIND="all"
COMPARISON_BMS="dt bbm occamy pushout themis themis-portwise"
ABLATION_BMS="dt dt-spill dt-bandwidth-aware dt-proactive bbm bbm-reactive bbm-pushout bbm-bandwidth-agnostic"
RUN_MODE="comparison"
ACTIVE_RUN_GROUP=""
TEST_BMS=""
# The sweep labels are result-directory identifiers.  They are deliberately
# kept separate from the simulator BM names: every portwise case runs the
# same ``themis-portwise`` implementation with explicit threshold overrides.
# The default sweep varies swap-in over {1, 0.5, 0.25, 0.125} for each
# fixed-out group.
THEMIS_FIXED_OUT_O8_CASES="8:1 8:0.5 8:0.25 8:0.125"
THEMIS_FIXED_OUT_O4_CASES="4:1 4:0.5 4:0.25 4:0.125"
THEMIS_FIXED_OUT_O2_CASES="2:1 2:0.5 2:0.25 2:0.125"
THEMIS_INCLUDE_LEGACY="1"
BM_PROFILES="dt-sram=dt-2,dt=dt-2,bbm=dt-2,bbm-reactive=dt-2,bbm-pushout=dt-2,bbm-bandwidth-agnostic=dt-2,bbm-no-bandwidth=dt-2,occamy=dt-8,pushout=dt-2,dt-spill=dt-2,dt-bandwidth-aware=dt-2,dt-proactive=dt-2,themis=dt-2,themis-portwise=dt-2"
LOADS="30 40 50 60 70 80 90"
PORT_RATE_GBPS="100"
PORT_COUNT="0"
EPOCH_DURATION_US="1000"
EPOCHS_PER_OUTPUT="1"
AGGREGATE_EPOCHS="0"
AGGREGATE_EPOCH_COUNT="1"
EPOCH_SAMPLE_COUNT="10"
EPOCH_SELECTION_STRATEGIES="random"
EPOCH_SEED="random"
EPOCH_SELECTION_FILE=""
EPOCH_XML_PATHS=()
RNG_SEED="1"
RNG_RUN="1"
FLOW_START_MODE="random"
FLOW_START_MEAN_US="auto"
MATRIX_MODE="oversubscribed_dst"
ZIPF_ALPHA="0.8"
GROUP_HASH_MODE="direct"
GROUP_HASH_BUCKETS="256"
GROUP_WEIGHTED_MAPPING_VERSION="raw-od-source-prefix-destination-hash-group-soft-cap-v5"
SPLIT_ALPHA="0.8"
SPLIT_SELECTION="heat"
SPLIT_METHOD="recursive-row-column-v1"
REDUCTION_METHOD="drop-coldest"
UNIFORM_MIX="0.0"
DESTINATION_UNIFORM_MIX="0.0"
MTU="1024"
OVERRIDE_MTU="0"
PKT_SIZE="996"
LINK_DELAY_US="1"
OVERRIDE_LINK_DELAY="0"
MEASURE_WINDOW_US="1"
TRACE_PORT_COUNT="auto"
ENABLE_TRACING="1"
PREPARE_ONLY="0"
AUTO_SUMMARY="0"
ABLATION_GROUPS="0"
ABLATION_STACKED_AREA="0"
AUTO_FLOW_SIZE_CDF="0"
AUTO_HEATMAP="0"
PARALLEL="2"
MATRIX_PREPARE_PARALLEL="2"
SUMMARY_PARALLEL="2"
HOST_QUEUE_MB="64"
OVERRIDE_HOST_QUEUE="0"
DRAIN_GUARD_US="10000"

GEANT22_INPUT_DIR="$REPO_ROOT/examples/hybrid-buffer/sndlib/directed-geant-uhlig-15min-over-4months-ALL"
GERMANY17_INPUT_DIR="$REPO_ROOT/examples/hybrid-buffer/sndlib/directed-nobel-germany-DFN-aggregated-5min-over-1day"
BRAIN_INPUT_DIR="$REPO_ROOT/examples/hybrid-buffer/sndlib/directed-brain-1hour-over-375day"
GERMANY50_INPUT_DIR="$REPO_ROOT/examples/hybrid-buffer/sndlib/directed-germany50-DFN-aggregated-5min-over-1day"

usage() {
  cat <<EOF
usage: $0 [options]

Options:
  --kind KIND               all, brain, geant22, germany17, or germany50. Default: $KIND
  --run-mode MODE           comparison, ablation, themis-sweep, or all. Default: $RUN_MODE
  --comparison-bm "BM..."    BMs for the normal comparison run. Default: "$COMPARISON_BMS"
  --ablation-bm "BM..."      BMs for the DT/BBM ablation run. Default: "$ABLATION_BMS"
  --themis-fixed-out-o8-cases "OUT:IN..."
                            Fixed-out-o8 sweep pairs. Default: "$THEMIS_FIXED_OUT_O8_CASES"
  --themis-fixed-out-o4-cases "OUT:IN..."
                            Fixed-out-o4 sweep pairs. Default: "$THEMIS_FIXED_OUT_O4_CASES"
  --themis-fixed-out-o2-cases "OUT:IN..."
                            Fixed-out-o2 sweep pairs. Default: "$THEMIS_FIXED_OUT_O2_CASES"
  --themis-include-legacy 0|1
                            Include the legacy themis reference in themis-sweep. Default: $THEMIS_INCLUDE_LEGACY
  --bm-profiles "MAP"       Per-BM traffic class profile map: bm=dt-8|dt-4|dt-2.
                            Default: "$BM_PROFILES"
  --loads "PERCENT..."      Space-separated target load percentages. Actual per-port bandwidth is port-rate-gbps × load / 100. Default: "$LOADS"
  --result-base DIR         Root for per-scenario outputs. Default: $RESULT_BASE
  --run-root DIR            Root for per-scenario simulation outputs. Default: $RUN_ROOT
  --output-dir DIR          Exact output dir for a single kind/load/bm run. Default: derived from --run-root
  --matrix-base DIR         Matrix cache root. Default: $MATRIX_BASE
  --port-rate-gbps RATE     Matrix port rate. Default: $PORT_RATE_GBPS
  --port-count N            Target logical-port count. Smaller values use --reduction-method; larger values split hot nodes. 0 keeps all original ports. Default: $PORT_COUNT
  --reduction-method MODE   drop-coldest removes the lowest-heat nodes; aggregate preserves the legacy communication-aware merge. Default: $REDUCTION_METHOD
  --epoch-duration-us US    Matrix epoch duration. Default: $EPOCH_DURATION_US
  --epochs-per-output N     XML epochs per converted matrix file. Default: $EPOCHS_PER_OUTPUT
  --aggregate-epochs        Sum consecutive raw OD demands and rescale each merged epoch. Disabled by default.
  --aggregate-epoch-count N Number of raw epochs summed per output matrix; requires --aggregate-epochs. Default: $AGGREGATE_EPOCH_COUNT
  --epoch-sample-count N    Number of random epoch samples per kind/strategy. With --aggregate-epochs,
                            each sample is built from a contiguous aggregate-epoch-count XML window. Default: $EPOCH_SAMPLE_COUNT
  --epoch-selection-strategy "NAME..."
                            Scenario epoch strategy label. Only random is supported; XML files are selected before conversion and shared by every load/scenario of a kind. Default: "$EPOCH_SELECTION_STRATEGIES"
  --epoch-seed N|random     Deterministic epoch-selection seed, or random for a new selection each run. Default: $EPOCH_SEED
  --epoch-selection-file FILE
                            Reuse newline-delimited XML paths instead of sampling; relative paths resolve from the script invocation directory. FILE may contain {kind}; with --kind all, use {kind} or a directory containing <kind>.txt.
  --epoch-xml PATH          Add one XML epoch directly. Repeatable; relative paths resolve from the script invocation directory. With --aggregate-epochs, each PATH is a contiguous-window start. Cannot be combined with --epoch-selection-file or --kind all.
  --rng-seed N              ns-3 global RNG seed. Default: $RNG_SEED
  --rng-run N               ns-3 global RNG run/substream. Default: $RNG_RUN
  --flow-start-mean-us US   Random-mode exponential mean or load-aware total idle budget in microseconds, or auto. Incast requires auto and passes 0 internally. Default: $FLOW_START_MEAN_US
  --flow-start-mode MODE    Flow start mode: random, load-aware, load-aware-incast, or zero.
                            load-aware uses sampled matrix duration times the idle fraction as the
                            total idle budget; load-aware-incast derives a safe-window mean, gives
                            every flow to one dst the same start time, and sets FlowStartMeanUs to
                            0 internally. Default: $FLOW_START_MODE
  --matrix-mode MODE        feasible, oversubscribed_dst, balanced_incast, demand_weighted,
                            demand_fitted, zipf_incast, or group_weighted. Default: $MATRIX_MODE
  --zipf-alpha A           Zipf alpha for zipf_incast. Default: $ZIPF_ALPHA
  --group-hash-mode MODE    direct processes each epoch's raw ODs from small to large. For each source
                            prefix group it uses the per-epoch soft cap T_g=group outgoing demand /
                            assigned group ports: a hashed preferred port keeps an OD whole when its
                            remaining T_g budget can hold it; otherwise traffic spills only within the
                            same group in deterministic hash order. buckets uses virtual buckets.
                            Default: $GROUP_HASH_MODE
  --group-hash-buckets N   Exact virtual bucket count per source-port/destination-group flow. Default: $GROUP_HASH_BUCKETS
  --split-alpha A          Top row/column share for each recursive split; the bottom pair receives the remainder. Must be in [0.5, 1]. Default: $SPLIT_ALPHA
  --split-selection MODE   Node ranking within the shallowest split level: heat uses send+receive traffic; receive uses receive traffic only. Default: $SPLIT_SELECTION
  --uniform-mix R          Uniform prior weight for demand_weighted and demand_fitted in [0, 1]. Default: $UNIFORM_MIX
  --destination-uniform-mix R
                            Destination-share smoothing weight for demand_fitted in [0, 1]. Default: $DESTINATION_UNIFORM_MIX
  --mtu BYTES               Link MTU. Default: $MTU
  --pkt-size BYTES          UDP payload size. Default: $PKT_SIZE
  --link-delay-us US        One-way link delay. Default: $LINK_DELAY_US
  --measure-window-us US    Trace measure window. Default: $MEASURE_WINDOW_US
  --trace-port-count N|auto Number of initial switch ports to trace. Default: $TRACE_PORT_COUNT
  --brain-topology-yaml FILE
                            Topology YAML for brain. Default: $BRAIN_TOPOLOGY_YAML
  --geant22-topology-yaml FILE
                            Topology YAML for geant22. Default: $GEANT22_TOPOLOGY_YAML
  --germany17-topology-yaml FILE
                            Topology YAML for germany17. Default: $GERMANY17_TOPOLOGY_YAML
  --germany50-topology-yaml FILE
                            Topology YAML for germany50. Default: $GERMANY50_TOPOLOGY_YAML
  --enable-tracing 0|1      Enable trace generation and plotting. Default: $ENABLE_TRACING
  --prepare-only 0|1        Generate missing matrix files without running ns-3. Default: $PREPARE_ONLY
  --auto-summary            Generate overall summary plots after successful runs.
  --ablation-groups         Add controlled 2^3 ablation-group plots to summary output.
  --ablation-stacked-area   Add incremental stacked-area ablation plots to summary output.
  --auto-flow-size-cdf      Generate flow-size CDF plots after successful runs.
  --auto-heatmap            Generate scenario traffic-matrix heatmaps and hotspot plots.
  --parallel N              Maximum concurrent ns-3 cases for the current kind across loads,
                            BMs, strategies, and run groups. Default: $PARALLEL
  --matrix-prepare-parallel N
                            Concurrent load conversions during matrix preparation. Default: $MATRIX_PREPARE_PARALLEL
  --summary-parallel N      Workers used inside summary data and plot tools. Default: $SUMMARY_PARALLEL
  --host-queue-mb MB        Sender host queue size in MiB. Default: $HOST_QUEUE_MB
  --drain-guard-us US       Extra drain time after the last traffic epoch. Default: $DRAIN_GUARD_US
  -h, --help                Show this help.
EOF
}

while [[ $# -gt 0 ]]; do
  case "$1" in
    --kind)
      KIND="$2"
      shift 2
      ;;
    --run-mode)
      RUN_MODE="$2"
      shift 2
      ;;
    --comparison-bm)
      COMPARISON_BMS="$2"
      shift 2
      ;;
    --ablation-bm)
      ABLATION_BMS="$2"
      shift 2
      ;;
    --themis-fixed-out-o8-cases)
      THEMIS_FIXED_OUT_O8_CASES="$2"
      shift 2
      ;;
    --themis-fixed-out-o4-cases)
      THEMIS_FIXED_OUT_O4_CASES="$2"
      shift 2
      ;;
    --themis-fixed-out-o2-cases)
      THEMIS_FIXED_OUT_O2_CASES="$2"
      shift 2
      ;;
    --themis-include-legacy)
      THEMIS_INCLUDE_LEGACY="$2"
      shift 2
      ;;
    --bm-profiles)
      BM_PROFILES="$2"
      shift 2
      ;;
    --loads)
      LOADS="$2"
      shift 2
      ;;
    --result-base)
      RESULT_BASE="$2"
      RUN_ROOT="$RESULT_BASE"
      shift 2
      ;;
    --run-root)
      RUN_ROOT="$2"
      shift 2
      ;;
    --output-dir)
      OUTPUT_DIR="$2"
      shift 2
      ;;
    --matrix-base)
      MATRIX_BASE="$2"
      shift 2
      ;;
    --port-rate-gbps)
      PORT_RATE_GBPS="$2"
      shift 2
      ;;
    --port-count)
      PORT_COUNT="$2"
      shift 2
      ;;
    --reduction-method)
      REDUCTION_METHOD="$2"
      shift 2
      ;;
    --epoch-duration-us)
      EPOCH_DURATION_US="$2"
      shift 2
      ;;
    --epochs-per-output)
      EPOCHS_PER_OUTPUT="$2"
      shift 2
      ;;
    --aggregate-epochs)
      AGGREGATE_EPOCHS="1"
      shift
      ;;
    --aggregate-epoch-count)
      AGGREGATE_EPOCH_COUNT="$2"
      shift 2
      ;;
    --epoch-sample-count)
      EPOCH_SAMPLE_COUNT="$2"
      shift 2
      ;;
    --epoch-selection-strategy)
      EPOCH_SELECTION_STRATEGIES="$2"
      shift 2
      ;;
    --epoch-seed)
      EPOCH_SEED="$2"
      shift 2
      ;;
    --epoch-selection-file)
      EPOCH_SELECTION_FILE="$2"
      shift 2
      ;;
    --epoch-xml)
      EPOCH_XML_PATHS+=("$2")
      shift 2
      ;;
    --rng-seed)
      RNG_SEED="$2"
      shift 2
      ;;
    --rng-run)
      RNG_RUN="$2"
      shift 2
      ;;
    --flow-start-mode)
      FLOW_START_MODE="$2"
      shift 2
      ;;
    --flow-start-mean-us)
      FLOW_START_MEAN_US="$2"
      shift 2
      ;;
    --matrix-mode)
      MATRIX_MODE="$2"
      shift 2
      ;;
    --zipf-alpha)
      ZIPF_ALPHA="$2"
      shift 2
      ;;
    --group-hash-mode)
      GROUP_HASH_MODE="$2"
      shift 2
      ;;
    --group-hash-buckets)
      GROUP_HASH_BUCKETS="$2"
      shift 2
      ;;
    --split-alpha)
      SPLIT_ALPHA="$2"
      shift 2
      ;;
    --split-selection)
      SPLIT_SELECTION="$2"
      shift 2
      ;;
    --uniform-mix)
      UNIFORM_MIX="$2"
      shift 2
      ;;
    --destination-uniform-mix)
      DESTINATION_UNIFORM_MIX="$2"
      shift 2
      ;;
    --mtu)
      MTU="$2"
      OVERRIDE_MTU="1"
      shift 2
      ;;
    --pkt-size)
      PKT_SIZE="$2"
      shift 2
      ;;
    --link-delay-us)
      LINK_DELAY_US="$2"
      OVERRIDE_LINK_DELAY="1"
      shift 2
      ;;
    --measure-window-us)
      MEASURE_WINDOW_US="$2"
      shift 2
      ;;
    --trace-port-count)
      TRACE_PORT_COUNT="$2"
      shift 2
      ;;
    --brain-topology-yaml)
      BRAIN_TOPOLOGY_YAML="$2"
      shift 2
      ;;
    --geant22-topology-yaml)
      GEANT22_TOPOLOGY_YAML="$2"
      shift 2
      ;;
    --germany17-topology-yaml)
      GERMANY17_TOPOLOGY_YAML="$2"
      shift 2
      ;;
    --germany50-topology-yaml)
      GERMANY50_TOPOLOGY_YAML="$2"
      shift 2
      ;;
    --enable-tracing)
      ENABLE_TRACING="$2"
      shift 2
      ;;
    --prepare-only)
      PREPARE_ONLY="$2"
      shift 2
      ;;
    --auto-summary)
      AUTO_SUMMARY="1"
      shift
      ;;
    --ablation-groups)
      ABLATION_GROUPS="1"
      shift
      ;;
    --ablation-stacked-area)
      ABLATION_STACKED_AREA="1"
      shift
      ;;
    --auto-flow-size-cdf)
      AUTO_FLOW_SIZE_CDF="1"
      shift
      ;;
    --auto-heatmap)
      AUTO_HEATMAP="1"
      shift
      ;;
    --parallel)
      PARALLEL="$2"
      shift 2
      ;;
    --matrix-prepare-parallel)
      MATRIX_PREPARE_PARALLEL="$2"
      shift 2
      ;;
    --summary-parallel)
      SUMMARY_PARALLEL="$2"
      shift 2
      ;;
    --host-queue-mb)
      HOST_QUEUE_MB="$2"
      OVERRIDE_HOST_QUEUE="1"
      shift 2
      ;;
    --drain-guard-us)
      DRAIN_GUARD_US="$2"
      shift 2
      ;;
    -h|--help)
      usage
      exit 0
      ;;
    *)
      echo "unknown parameter: $1" >&2
      usage >&2
      exit 1
      ;;
  esac
done

case "$RUN_MODE" in
  comparison)
    run_groups=(comparison)
    ;;
  ablation)
    run_groups=(ablation)
    ;;
  themis-sweep)
    run_groups=(themis-sweep)
    ;;
  all)
    run_groups=(comparison ablation)
    ;;
  *)
    echo "--run-mode must be comparison, ablation, themis-sweep, or all" >&2
    exit 1
    ;;
esac

if [[ "$ABLATION_GROUPS" == "1" && "$AUTO_SUMMARY" != "1" ]]; then
  echo "--ablation-groups requires --auto-summary" >&2
  exit 1
fi
if [[ "$ABLATION_GROUPS" == "1" && "$RUN_MODE" == "comparison" ]]; then
  echo "--ablation-groups requires --run-mode ablation or all" >&2
  exit 1
fi
if [[ "$ABLATION_STACKED_AREA" == "1" && "$AUTO_SUMMARY" != "1" ]]; then
  echo "--ablation-stacked-area requires --auto-summary" >&2
  exit 1
fi
if [[ "$ABLATION_STACKED_AREA" == "1" && "$RUN_MODE" == "comparison" ]]; then
  echo "--ablation-stacked-area requires --run-mode ablation or all" >&2
  exit 1
fi

case "$KIND" in
  all|brain|geant22|germany17|germany50) ;;
  *)
    echo "unsupported --kind: $KIND" >&2
    exit 1
    ;;
esac

validate_bm() {
  case "$1" in
    dt-sram|dt|bbm|bbm-reactive|bbm-pushout|bbm-bandwidth-agnostic|bbm-no-bandwidth|occamy|pushout|dt-spill|dt-bandwidth-aware|dt-proactive|themis|themis-portwise) ;;
    *)
      echo "unsupported buffer manager: $1" >&2
      exit 1
      ;;
  esac
}

validate_bm_profile() {
  case "$1" in
    dt-8|dt-4|dt-2) ;;
    *)
      echo "unsupported BM profile: $1" >&2
      exit 1
      ;;
  esac
}

traffic_class_for_bm_profile() {
  case "$1" in
    dt-8) echo 0 ;;
    dt-4) echo 3 ;;
    dt-2) echo 7 ;;
  esac
}

declare -A BM_PROFILE=()
IFS=',' read -r -a bm_profile_entries <<< "$BM_PROFILES"
for entry in "${bm_profile_entries[@]}"; do
  [[ -n "$entry" ]] || continue
  if [[ "$entry" != *=* ]]; then
    echo "--bm-profiles entries must use bm=profile: $entry" >&2
    exit 1
  fi
  bm_name="${entry%%=*}"
  bm_profile="${entry#*=}"
  validate_bm "$bm_name"
  validate_bm_profile "$bm_profile"
  BM_PROFILE["$bm_name"]="$bm_profile"
done

comparison_bms=()
for bm in $COMPARISON_BMS; do
  validate_bm "$bm"
  comparison_bms+=("$bm")
done

ablation_bms=()
for bm in $ABLATION_BMS; do
  validate_bm "$bm"
  ablation_bms+=("$bm")
done

if [[ ${#comparison_bms[@]} -eq 0 || ${#ablation_bms[@]} -eq 0 ]]; then
  echo "comparison and ablation BM lists must not be empty" >&2
  exit 1
fi

for bm in "${comparison_bms[@]}" "${ablation_bms[@]}"; do
  if [[ -z "${BM_PROFILE[$bm]+x}" ]]; then
    echo "--bm-profiles missing profile for selected BM: $bm" >&2
    exit 1
  fi
done

case "$ENABLE_TRACING" in
  0|1) ;;
  *)
    echo "--enable-tracing must be 0 or 1" >&2
    exit 1
    ;;
esac

case "$THEMIS_INCLUDE_LEGACY" in
  0|1) ;;
  *)
    echo "--themis-include-legacy must be 0 or 1" >&2
    exit 1
    ;;
esac

case "$PREPARE_ONLY" in
  0|1) ;;
  *)
    echo "--prepare-only must be 0 or 1" >&2
    exit 1
    ;;
esac

case "$AUTO_SUMMARY" in
  0|1) ;;
  *)
    echo "--auto-summary must be 0 or 1" >&2
    exit 1
    ;;
esac

case "$AUTO_FLOW_SIZE_CDF" in
  0|1) ;;
  *)
    echo "--auto-flow-size-cdf must be 0 or 1" >&2
    exit 1
    ;;
esac

case "$AUTO_HEATMAP" in
  0|1) ;;
  *)
    echo "--auto-heatmap must be 0 or 1" >&2
    exit 1
    ;;
esac

if [[ -n "$OUTPUT_DIR" &&
      ( "$AUTO_SUMMARY" == "1" || "$AUTO_FLOW_SIZE_CDF" == "1" ||
        "$AUTO_HEATMAP" == "1" ) ]]; then
  echo "automatic summary, flow-size CDF, and heatmap plots cannot be used with --output-dir" >&2
  exit 1
fi

if ! [[ "$PARALLEL" =~ ^[0-9]+$ ]] || [[ "$PARALLEL" -lt 1 ]]; then
  echo "--parallel must be a positive integer" >&2
  exit 1
fi

if ! [[ "$MATRIX_PREPARE_PARALLEL" =~ ^[0-9]+$ ]] ||
   [[ "$MATRIX_PREPARE_PARALLEL" -lt 1 ]]; then
  echo "--matrix-prepare-parallel must be a positive integer" >&2
  exit 1
fi

if ! [[ "$SUMMARY_PARALLEL" =~ ^[0-9]+$ ]] || [[ "$SUMMARY_PARALLEL" -lt 1 ]]; then
  echo "--summary-parallel must be a positive integer" >&2
  exit 1
fi

if ! [[ "$DRAIN_GUARD_US" =~ ^[0-9]+$ ]]; then
  echo "--drain-guard-us must be a non-negative integer" >&2
  exit 1
fi

if ! [[ "$EPOCHS_PER_OUTPUT" =~ ^[0-9]+$ ]] || [[ "$EPOCHS_PER_OUTPUT" -lt 1 ]]; then
  echo "--epochs-per-output must be a positive integer" >&2
  exit 1
fi

case "$AGGREGATE_EPOCHS" in
  0|1) ;;
  *)
    echo "--aggregate-epochs is a flag and cannot take a value" >&2
    exit 1
    ;;
esac

if ! [[ "$AGGREGATE_EPOCH_COUNT" =~ ^[0-9]+$ ]] || [[ "$AGGREGATE_EPOCH_COUNT" -lt 1 ]]; then
  echo "--aggregate-epoch-count must be a positive integer" >&2
  exit 1
fi

if [[ "$AGGREGATE_EPOCHS" == "1" && "$AGGREGATE_EPOCH_COUNT" -lt 2 ]]; then
  echo "--aggregate-epoch-count must be at least 2 with --aggregate-epochs" >&2
  exit 1
fi

if [[ "$AGGREGATE_EPOCHS" == "0" && "$AGGREGATE_EPOCH_COUNT" -ne 1 ]]; then
  echo "--aggregate-epoch-count requires --aggregate-epochs" >&2
  exit 1
fi

if ! [[ "$EPOCH_SAMPLE_COUNT" =~ ^[0-9]+$ ]] || [[ "$EPOCH_SAMPLE_COUNT" -lt 1 ]]; then
  echo "--epoch-sample-count must be a positive integer" >&2
  exit 1
fi

if [[ "$EPOCH_SEED" != "random" ]] && ! [[ "$EPOCH_SEED" =~ ^[0-9]+$ ]]; then
  echo "--epoch-seed must be random or a non-negative integer" >&2
  exit 1
fi

if ! [[ "$RNG_SEED" =~ ^[0-9]+$ ]]; then
  echo "--rng-seed must be a non-negative integer" >&2
  exit 1
fi

if ! [[ "$RNG_RUN" =~ ^[0-9]+$ ]]; then
  echo "--rng-run must be a non-negative integer" >&2
  exit 1
fi

case "$FLOW_START_MODE" in
  random|load-aware|load-aware-incast|zero) ;;
  *)
    echo "--flow-start-mode must be random, load-aware, load-aware-incast, or zero" >&2
    exit 1
    ;;
esac

FLOW_START_MEAN_US_VALUE="0"
if [[ "$FLOW_START_MEAN_US" != "auto" ]]; then
  if ! [[ "$FLOW_START_MEAN_US" =~ ^([0-9]+([.][0-9]*)?|[.][0-9]+)([eE][-+]?[0-9]+)?$ ]] ||
     ! awk -v mean="$FLOW_START_MEAN_US" 'BEGIN { exit !(mean > 0) }'; then
    echo "--flow-start-mean-us must be auto or a positive number" >&2
    exit 1
  fi
  FLOW_START_MEAN_US_VALUE="$FLOW_START_MEAN_US"
fi

if [[ "$FLOW_START_MODE" == "load-aware" || "$FLOW_START_MODE" == "load-aware-incast" ]] &&
   [[ "$FLOW_START_MEAN_US" != "auto" ]]; then
  echo "--flow-start-mean-us must be auto in load-aware modes" >&2
  exit 1
fi

if [[ -z "$EPOCH_SELECTION_STRATEGIES" ]]; then
  echo "--epoch-selection-strategy must not be empty" >&2
  exit 1
fi

for selection_strategy in $EPOCH_SELECTION_STRATEGIES; do
  case "$selection_strategy" in
    random) ;;
    *)
      echo "--epoch-selection-strategy must contain only random" >&2
      exit 1
      ;;
  esac
done

if [[ "$EPOCHS_PER_OUTPUT" -ne 1 ]]; then
  echo "--epochs-per-output must be 1 for per-epoch incast ranking" >&2
  exit 1
fi

if [[ "$TRACE_PORT_COUNT" != "auto" ]] && ! [[ "$TRACE_PORT_COUNT" =~ ^[0-9]+$ ]]; then
  echo "--trace-port-count must be auto or a non-negative integer" >&2
  exit 1
fi

if ! [[ "$PORT_COUNT" =~ ^[0-9]+$ ]]; then
  echo "--port-count must be a non-negative integer" >&2
  exit 1
fi

case "$MATRIX_MODE" in
  feasible|oversubscribed_dst|balanced_incast|demand_weighted|demand_fitted|zipf_incast|group_weighted)
    ;;
  *)
    echo "--matrix-mode must be feasible, oversubscribed_dst, balanced_incast, demand_weighted, demand_fitted, zipf_incast, or group_weighted" >&2
    exit 1
    ;;
esac

case "$GROUP_HASH_MODE" in
  direct|buckets)
    ;;
  *)
    echo "--group-hash-mode must be direct or buckets" >&2
    exit 1
    ;;
esac

if ! [[ "$GROUP_HASH_BUCKETS" =~ ^[0-9]+$ ]] || [[ "$GROUP_HASH_BUCKETS" -lt 1 ]]; then
  echo "--group-hash-buckets must be a positive integer" >&2
  exit 1
fi

case "$REDUCTION_METHOD" in
  drop-coldest|aggregate)
    ;;
  *)
    echo "--reduction-method must be drop-coldest or aggregate" >&2
    exit 1
    ;;
esac
case "$SPLIT_SELECTION" in
  heat|receive)
    ;;
  *)
    echo "--split-selection must be heat or receive" >&2
    exit 1
    ;;
esac

if ! [[ "$SPLIT_ALPHA" =~ ^([0-9]+([.][0-9]*)?|[.][0-9]+)([eE][-+]?[0-9]+)?$ ]] ||
   ! awk -v alpha="$SPLIT_ALPHA" 'BEGIN { exit !(alpha >= 0.5 && alpha <= 1) }'; then
  echo "--split-alpha must be a numeric value in [0.5, 1]" >&2
  exit 1
fi

if ! awk -v rate="$PORT_RATE_GBPS" 'BEGIN { exit !(rate > 0) }'; then
  echo "--port-rate-gbps must be positive" >&2
  exit 1
fi

declare -A seen_loads=()
for load in $LOADS; do
  if ! awk -v percent="$load" 'BEGIN { exit !(percent > 0 && percent <= 100) }'; then
    echo "--loads values must be percentages in (0, 100]: $load" >&2
    exit 1
  fi
  if [[ "$FLOW_START_MODE" == "load-aware" ]] &&
     ! awk -v percent="$load" 'BEGIN { exit !(percent < 100) }'; then
    echo "--flow-start-mode $FLOW_START_MODE requires load percentages below 100: $load" >&2
    exit 1
  fi
  load_key=$(awk -v percent="$load" 'BEGIN { printf "%.12g", percent }')
  if [[ -n "${seen_loads[$load_key]+x}" ]]; then
    echo "--loads must not contain duplicate percentages: $load" >&2
    exit 1
  fi
  seen_loads["$load_key"]=1
done
unset seen_loads
unset load_key

kinds_to_run=()
if [[ "$KIND" == "all" ]]; then
  kinds_to_run=(brain geant22 germany17 germany50)
else
  kinds_to_run=("$KIND")
fi

if [[ "${#EPOCH_XML_PATHS[@]}" -gt 0 && -n "$EPOCH_SELECTION_FILE" ]]; then
  echo "--epoch-xml cannot be combined with --epoch-selection-file" >&2
  exit 1
fi
if [[ "${#EPOCH_XML_PATHS[@]}" -gt 0 && "${#kinds_to_run[@]}" -ne 1 ]]; then
  echo "--epoch-xml requires a single --kind" >&2
  exit 1
fi

test_name_for_kind() {
  echo "$TEST_NAME"
}

format_number() {
  awk -v value="$1" 'BEGIN { printf "%g", value }'
}

themis_sweep_value_for_case() {
  local case_id="$1"
  local component="$2"
  if [[ "$component" == "out" ]]; then
    printf '%s\n' "${THEMIS_SWEEP_CASE_OUT[$case_id]-}"
  else
    printf '%s\n' "${THEMIS_SWEEP_CASE_IN[$case_id]-}"
  fi
}

themis_case_id() {
  local swap_out="$1"
  local swap_in="$2"
  local normalized_out
  local normalized_in

  normalized_out=$(format_number "$swap_out")
  normalized_in=$(format_number "$swap_in")
  normalized_out=${normalized_out//./p}
  normalized_in=${normalized_in//./p}
  printf 'pw-o%s-i%s\n' "$normalized_out" "$normalized_in"
}

validate_themis_sweep_pair() {
  local pair="$1"
  local swap_out
  local swap_in

  if [[ "$pair" != *:* || "$pair" == *:*:* ]]; then
    echo "Themis sweep pairs must use OUT:IN: $pair" >&2
    exit 1
  fi
  swap_out=${pair%%:*}
  swap_in=${pair#*:}
  if [[ -z "$swap_out" || -z "$swap_in" ]] ||
     ! [[ "$swap_out" =~ ^([0-9]+([.][0-9]*)?|[.][0-9]+)([eE][-+]?[0-9]+)?$ ]] ||
     ! [[ "$swap_in" =~ ^([0-9]+([.][0-9]*)?|[.][0-9]+)([eE][-+]?[0-9]+)?$ ]] ||
     ! awk -v swap_out="$swap_out" -v swap_in="$swap_in" \
       'BEGIN { exit !(swap_out > 0 && swap_in > 0 && swap_out > swap_in) }'; then
    echo "Themis sweep pairs require positive numeric OUT > IN values: $pair" >&2
    exit 1
  fi
}

add_themis_sweep_pair() {
  local group="$1"
  local pair="$2"
  local swap_out
  local swap_in
  local case_id
  local existing_group

  validate_themis_sweep_pair "$pair"
  swap_out=${pair%%:*}
  swap_in=${pair#*:}
  case_id=$(themis_case_id "$swap_out" "$swap_in")
  if [[ -z "${THEMIS_SWEEP_CASE_OUT[$case_id]+x}" ]]; then
    THEMIS_SWEEP_CASE_IDS+=("$case_id")
    THEMIS_SWEEP_CASE_OUT["$case_id"]=$(format_number "$swap_out")
    THEMIS_SWEEP_CASE_IN["$case_id"]=$(format_number "$swap_in")
  else
    existing_group="${THEMIS_SWEEP_CASE_GROUPS[$case_id]-}"
    if [[ -n "$existing_group" && ",$existing_group," != *",$group,"* ]]; then
      THEMIS_SWEEP_CASE_GROUPS["$case_id"]="$existing_group,$group"
    fi
    if [[ " ${THEMIS_SWEEP_GROUP_CASES[$group]-} " != *" $case_id "* ]]; then
      THEMIS_SWEEP_GROUP_CASES["$group"]="${THEMIS_SWEEP_GROUP_CASES[$group]-}${THEMIS_SWEEP_GROUP_CASES[$group]:+ }$case_id"
    fi
    return 0
  fi
  THEMIS_SWEEP_CASE_GROUPS["$case_id"]="$group"
  THEMIS_SWEEP_GROUP_CASES["$group"]="${THEMIS_SWEEP_GROUP_CASES[$group]-}${THEMIS_SWEEP_GROUP_CASES[$group]:+ }$case_id"
}

initialize_themis_sweep_cases() {
  local group
  local pair
  local -a pairs=()

  THEMIS_SWEEP_GROUP_NAMES=(fixed-out-o8 fixed-out-o4 fixed-out-o2)
  THEMIS_SWEEP_CASE_IDS=()
  THEMIS_SWEEP_CASE_OUT=()
  THEMIS_SWEEP_CASE_IN=()
  THEMIS_SWEEP_CASE_GROUPS=()
  THEMIS_SWEEP_GROUP_CASES=()

  for group in "${THEMIS_SWEEP_GROUP_NAMES[@]}"; do
    THEMIS_SWEEP_GROUP_CASES["$group"]=""
  done
  for group in fixed-out-o8 fixed-out-o4 fixed-out-o2; do
    case "$group" in
      fixed-out-o8) pairs=( $THEMIS_FIXED_OUT_O8_CASES ) ;;
      fixed-out-o4) pairs=( $THEMIS_FIXED_OUT_O4_CASES ) ;;
      fixed-out-o2) pairs=( $THEMIS_FIXED_OUT_O2_CASES ) ;;
    esac
    if [[ "${#pairs[@]}" -eq 0 ]]; then
      echo "Themis sweep group $group must contain at least one OUT:IN pair" >&2
      exit 1
    fi
    for pair in "${pairs[@]}"; do
      add_themis_sweep_pair "$group" "$pair"
    done
  done

  if [[ "$THEMIS_INCLUDE_LEGACY" == "1" ]]; then
    THEMIS_SWEEP_CASE_IDS+=(themis)
  fi
}

declare -a THEMIS_SWEEP_GROUP_NAMES=()
declare -a THEMIS_SWEEP_CASE_IDS=()
declare -A THEMIS_SWEEP_CASE_OUT=()
declare -A THEMIS_SWEEP_CASE_IN=()
declare -A THEMIS_SWEEP_CASE_GROUPS=()
declare -A THEMIS_SWEEP_GROUP_CASES=()
initialize_themis_sweep_cases

is_themis_portwise_case() {
  [[ "$1" != "themis" && -n "${THEMIS_SWEEP_CASE_OUT[$1]+x}" ]]
}

themis_case_bm() {
  if is_themis_portwise_case "$1"; then
    printf 'themis-portwise\n'
  else
    printf '%s\n' "$1"
  fi
}

stage_elapsed_s() {
  local started_at="$1"
  awk -v started_at="$started_at" -v finished_at="$EPOCHREALTIME" \
    'BEGIN { printf "%.3f", finished_at - started_at }'
}

join_csv() {
  local first=1
  local item

  for item in "$@"; do
    if [[ "$first" -eq 1 ]]; then
      printf '%s' "$item"
      first=0
    else
      printf ',%s' "$item"
    fi
  done
}

print_terminal_stage() {
  local stage="$1"
  local group="$2"
  local status="$3"
  local elapsed="${4:-}"

  if [[ -n "$elapsed" ]]; then
    printf '[stage:%s] group=%s status=%s elapsed_s=%s\n' "$stage" "$group" "$status" "$elapsed"
  else
    printf '[stage:%s] group=%s status=%s\n' "$stage" "$group" "$status"
  fi
}

print_experiment_info() {
  printf '[info] experiment=traffic-matrix run_mode=%s kinds=%s comparison_bms=%s ablation_bms=%s themis_fixed_out_o8_cases=%s themis_fixed_out_o4_cases=%s themis_fixed_out_o2_cases=%s themis_include_legacy=%s themis_sweep_cases=%s loads=%s port_rate_gbps=%s port_count=%s reduction_method=%s matrix_mode=%s group_hash_mode=%s group_hash_buckets=%s split_alpha=%s split_selection=%s epoch_duration_us=%s epochs_per_output=%s aggregate_epochs=%s aggregate_epoch_count=%s epoch_sample_count=%s epoch_selection_strategies=%s rng_seed=%s rng_run=%s flow_start_mode=%s flow_start_value_us=%s tracing=%s prepare_only=%s auto_summary=%s ablation_groups=%s ablation_stacked_area=%s auto_flow_size_cdf=%s auto_heatmap=%s parallel=%s matrix_prepare_parallel=%s summary_parallel=%s\n' \
    "$RUN_MODE" \
    "$(join_csv "${kinds_to_run[@]}")" \
    "$(join_csv "${comparison_bms[@]}")" \
    "$(join_csv "${ablation_bms[@]}")" \
    "$THEMIS_FIXED_OUT_O8_CASES" \
    "$THEMIS_FIXED_OUT_O4_CASES" \
    "$THEMIS_FIXED_OUT_O2_CASES" \
    "$THEMIS_INCLUDE_LEGACY" \
    "$(join_csv "${THEMIS_SWEEP_CASE_IDS[@]}")" \
    "$(join_csv $LOADS)" \
    "$PORT_RATE_GBPS" \
    "$PORT_COUNT" \
    "$REDUCTION_METHOD" \
    "$MATRIX_MODE" \
    "$GROUP_HASH_MODE" \
    "$GROUP_HASH_BUCKETS" \
    "$SPLIT_ALPHA" \
    "$SPLIT_SELECTION" \
    "$EPOCH_DURATION_US" \
    "$EPOCHS_PER_OUTPUT" \
    "$AGGREGATE_EPOCHS" \
    "$AGGREGATE_EPOCH_COUNT" \
    "$EPOCH_SAMPLE_COUNT" \
    "$(join_csv $EPOCH_SELECTION_STRATEGIES)" \
    "$RNG_SEED" \
    "$RNG_RUN" \
    "$FLOW_START_MODE" \
    "$FLOW_START_MEAN_US" \
    "$ENABLE_TRACING" \
    "$PREPARE_ONLY" \
    "$AUTO_SUMMARY" \
    "$ABLATION_GROUPS" \
    "$ABLATION_STACKED_AREA" \
    "$AUTO_FLOW_SIZE_CDF" \
    "$AUTO_HEATMAP" \
    "$PARALLEL" \
    "$MATRIX_PREPARE_PARALLEL" \
    "$SUMMARY_PARALLEL"
}

load_ratio() {
  awk -v percent="$1" 'BEGIN { printf "%.12g", percent / 100.0 }'
}

load_target_gbps() {
  awk -v rate="$PORT_RATE_GBPS" -v percent="$1" 'BEGIN { printf "%.12g", rate * percent / 100.0 }'
}

matrix_duration_us_for_file() {
  local matrix_file="$1"
  local duration_us

  if ! duration_us=$(awk '
    $1 == "num_epochs" { num_epochs = $2 }
    $1 == "epoch_duration_us" { epoch_duration_us = $2 }
    END {
      if (!(num_epochs > 0 && epoch_duration_us > 0)) exit 1
      printf "%.12g", num_epochs * epoch_duration_us
    }
  ' "$matrix_file"); then
    echo "cannot derive a positive matrix duration from $matrix_file" >&2
    return 1
  fi
  printf '%s\n' "$duration_us"
}

RESOLVED_FLOW_START_MODE=""
RESOLVED_FLOW_START_VALUE_US=""
RESOLVED_MATRIX_DURATION_US=""

resolve_flow_start_parameters() {
  local matrix_file="$1"
  local load_percent="$2"

  RESOLVED_MATRIX_DURATION_US=$(matrix_duration_us_for_file "$matrix_file")
  RESOLVED_FLOW_START_MODE="$FLOW_START_MODE"
  RESOLVED_FLOW_START_VALUE_US="$FLOW_START_MEAN_US_VALUE"
  if [[ "$FLOW_START_MODE" != "load-aware" && "$FLOW_START_MODE" != "load-aware-incast" ]]; then
    return 0
  fi

  RESOLVED_FLOW_START_MODE="$FLOW_START_MODE"
  if [[ "$FLOW_START_MODE" == "load-aware-incast" ]]; then
    RESOLVED_FLOW_START_VALUE_US="0"
    return 0
  fi
  if ! RESOLVED_FLOW_START_VALUE_US=$(
    awk -v duration="$RESOLVED_MATRIX_DURATION_US" -v percent="$load_percent" '
      BEGIN {
        total_idle = duration * (100.0 - percent) / 100.0
        if (!(total_idle > 0)) exit 1
        printf "%.12g", total_idle
      }
    '
  ); then
    echo "cannot derive a positive load-aware flow start value for load $load_percent%" >&2
    return 1
  fi
}

flow_start_value_label() {
  if [[ "$1" == "load-aware" ]]; then
    printf "total_idle_us"
  else
    printf "mean_us"
  fi
}

rate_load_dir_name() {
  printf '%sG-%s%%\n' "$(format_number "$PORT_RATE_GBPS")" "$(format_number "$1")"
}

reduction_method_suffix() {
  printf '%s\n' "-reduce-$REDUCTION_METHOD"
}

matrix_month_dir_name() {
  local input_file_list="$1"
  local xml_path
  local xml_name
  local joined
  local months=()
  declare -A seen_months=()

  if [[ ! -s "$input_file_list" ]]; then
    echo "cannot derive matrix month from empty XML file list: $input_file_list" >&2
    return 1
  fi
  while IFS= read -r xml_path; do
    [[ -z "$xml_path" ]] && continue
    xml_name=${xml_path##*/}
    if [[ "$xml_name" =~ ([0-9]{6})[0-9]{2}-[0-9]{4} ]]; then
      seen_months["${BASH_REMATCH[1]}"]=1
    else
      echo "cannot derive a YYYYMM month from XML path: $xml_path" >&2
      return 1
    fi
  done < "$input_file_list"
  mapfile -t months < <(printf '%s\n' "${!seen_months[@]}" | LC_ALL=C sort)
  if [[ "${#months[@]}" -eq 0 ]]; then
    echo "cannot derive matrix month from XML file list: $input_file_list" >&2
    return 1
  fi
  if [[ "${#months[@]}" -eq 1 ]]; then
    printf 'month-%s\n' "${months[0]}"
    return 0
  fi
  joined=$(IFS=-; printf '%s' "${months[*]}")
  printf 'months-%s\n' "$joined"
}


matrix_transform_dir_name() {
  local kind="$1"
  local original_port_count
  local target_port_count="$PORT_COUNT"
  local transform

  original_port_count=$(original_port_count_for_kind "$kind")
  if [[ "$target_port_count" == "0" ]]; then
    target_port_count="$original_port_count"
  fi
  transform="ports-$target_port_count"
  if [[ "$MATRIX_MODE" == "group_weighted" ]]; then
    transform+="-grouped"
  elif (( target_port_count < original_port_count )); then
    transform+="-reduce-$REDUCTION_METHOD"
  elif (( target_port_count > original_port_count )); then
    transform+="-split-a$(format_number "$SPLIT_ALPHA")"
    if [[ "$SPLIT_SELECTION" != "heat" ]]; then
      transform+="-split-$SPLIT_SELECTION"
    fi
  fi
  transform+="$(epoch_aggregation_suffix)"
  printf '%s\n' "$transform"
}

matrix_variant_dir_name() {
  local kind="$1"
  local input_file_list="$2"

  printf '%s/%s\n' \
    "$(matrix_month_dir_name "$input_file_list")" \
    "$(matrix_transform_dir_name "$kind")"
}

split_alpha_suffix() {
  printf '%s\n' "-split-a$(format_number "$SPLIT_ALPHA")"
}

split_selection_suffix() {
  if [[ "$SPLIT_SELECTION" != "heat" ]]; then
    printf '%s\n' "-split-$SPLIT_SELECTION"
  fi
}

matrix_variant_suffix() {
  local suffix=""
  if [[ "$MATRIX_MODE" == "group_weighted" ]]; then
    printf '%s\n' "-grouped"
    return
  fi
  if [[ "$MATRIX_MODE" == "zipf_incast" ]]; then
    suffix="-zipf-a$(format_number "$ZIPF_ALPHA")"
  elif [[ "$MATRIX_MODE" == "demand_weighted" ]]; then
    suffix="-m$(format_number "$UNIFORM_MIX")"
  elif [[ "$MATRIX_MODE" == "demand_fitted" ]]; then
    suffix="-m$(format_number "$UNIFORM_MIX")-d$(format_number "$DESTINATION_UNIFORM_MIX")"
  fi
  printf '%s%s%s%s\n' "$suffix" "$(reduction_method_suffix)" \
    "$(split_alpha_suffix)" "$(split_selection_suffix)"
}

epoch_aggregation_suffix() {
  if [[ "$AGGREGATE_EPOCHS" == "1" ]]; then
    printf "%s\n" "-epoch-sum-$AGGREGATE_EPOCH_COUNT"
  fi
}

epoch_duration_dir_name() {
  if (( EPOCH_DURATION_US % 1000000 == 0 )); then
    printf "%ss\n" "$((EPOCH_DURATION_US / 1000000))"
  elif (( EPOCH_DURATION_US % 1000 == 0 )); then
    printf "%sms\n" "$((EPOCH_DURATION_US / 1000))"
  else
    printf "%sus\n" "$EPOCH_DURATION_US"
  fi
}

epoch_selection_dir_name() {
  local selection_strategy="$1"
  local xml_name

  if [[ "${#EPOCH_XML_PATHS[@]}" -eq 0 ]]; then
    printf "%s\n" "$selection_strategy"
    return
  fi

  xml_name=$(basename -- "${EPOCH_XML_PATHS[0]}")
  if [[ "$xml_name" =~ ([0-9]{8}-[0-9]{4}) ]]; then
    printf "%s\n" "${BASH_REMATCH[1]}"
  else
    echo "cannot derive a YYYYMMDD-HHMM start time from --epoch-xml: ${EPOCH_XML_PATHS[0]}" >&2
    exit 1
  fi
}

scenario_name_for_kind() {
  echo "$1"
}

feature_name_for_strategy() {
  local selection_strategy="$1"

  local port_suffix=""
  if [[ "$PORT_COUNT" != "0" ]]; then
    port_suffix="-ports-${PORT_COUNT}"
  fi
  echo "$(epoch_selection_dir_name "$selection_strategy")-${MATRIX_MODE}$(matrix_variant_suffix)-$(format_number "$PORT_RATE_GBPS")G${port_suffix}$(epoch_aggregation_suffix)-epoch-$(epoch_duration_dir_name)"
}

input_dir_for_kind() {
  case "$1" in
    brain)
      echo "$BRAIN_INPUT_DIR"
      ;;
    geant22)
      echo "$GEANT22_INPUT_DIR"
      ;;
    germany17)
      echo "$GERMANY17_INPUT_DIR"
      ;;
    germany50)
      echo "$GERMANY50_INPUT_DIR"
      ;;
    *)
      echo "unsupported kind: $1" >&2
      exit 1
      ;;
  esac
}

host_node_id_regex_for_kind() {
  case "$1" in
    brain)
      echo ".*[0-9]+"
      ;;
    *)
      echo ".*"
      ;;
  esac
}

prefix_isolated_port_count_for_kind() {
  echo 0
}

original_port_count_for_kind() {
  case "$1" in
    brain)
      echo 152
      ;;
    geant22)
      echo 22
      ;;
    germany17)
      echo 17
      ;;
    germany50)
      echo 50
      ;;
    *)
      echo "unsupported kind: $1" >&2
      exit 1
      ;;
  esac
}

if [[ "$MATRIX_MODE" == "group_weighted" ]]; then
  for kind in "${kinds_to_run[@]}"; do
    if (( $(prefix_isolated_port_count_for_kind "$kind") > 0 )); then
      echo "--matrix-mode group_weighted is incompatible with prefix-isolated ports for kind $kind" >&2
      exit 1
    fi
  done
fi

matrix_kind_arg_for_kind() {
  local kind="$1"
  local original_port_count
  original_port_count=$(original_port_count_for_kind "$kind")
  if [[ "$PORT_COUNT" != "0" && "$PORT_COUNT" != "$original_port_count" ]]; then
    echo "auto"
    return 0
  fi

  case "$kind" in
    brain|germany17)
      echo "auto"
      ;;
    geant22)
      echo "geant22"
      ;;
    germany50)
      echo "germany50"
      ;;
    *)
      echo "unsupported kind: $kind" >&2
      exit 1
      ;;
  esac
}

trace_port_count_for_kind() {
  local kind="$1"
  if [[ "$TRACE_PORT_COUNT" != "auto" ]]; then
    echo "$TRACE_PORT_COUNT"
    return 0
  fi
  if [[ "$PORT_COUNT" != "0" ]]; then
    echo "$PORT_COUNT"
    return 0
  fi

  case "$kind" in
    brain)
      echo 152
      ;;
    geant22)
      echo 22
      ;;
    germany17)
      echo 17
      ;;
    germany50)
      echo 50
      ;;
    *)
      echo "unsupported kind: $kind" >&2
      exit 1
      ;;
  esac
}

topology_yaml_for_kind() {
  case "$1" in
    brain)
      echo "$BRAIN_TOPOLOGY_YAML"
      ;;
    geant22)
      echo "$GEANT22_TOPOLOGY_YAML"
      ;;
    germany17)
      echo "$GERMANY17_TOPOLOGY_YAML"
      ;;
    germany50)
      echo "$GERMANY50_TOPOLOGY_YAML"
      ;;
    *)
      echo "unsupported kind: $1" >&2
      exit 1
      ;;
  esac
}

resolve_binary() {
  local program="$1"
  local optimized="$REPO_ROOT/build/examples/hybrid-buffer/ns3.37-${program}-optimized"
  local default="$REPO_ROOT/build/examples/hybrid-buffer/ns3.37-${program}-default"

  if [[ -x "$optimized" ]]; then
    printf '%s\n' "$optimized"
    return 0
  fi
  if [[ -x "$default" ]]; then
    printf '%s\n' "$default"
    return 0
  fi

  echo "expected built binary not found: $optimized or $default" >&2
  exit 1
}

matrix_cache_config_text() {
  local input_dir="$1"
  local load_percent="$2"
  local kind="$3"
  local input_file_list="$4"
  local input_file_list_hash
  input_file_list_hash=$(sha256sum "$input_file_list" | cut -d" " -f1)
  local host_node_id_regex
  host_node_id_regex=$(host_node_id_regex_for_kind "$kind")
  local prefix_isolated_port_count
  prefix_isolated_port_count=$(prefix_isolated_port_count_for_kind "$kind")
  local target_load
  local target_gbps
  target_load=$(load_ratio "$load_percent")
  target_gbps=$(load_target_gbps "$load_percent")
  cat <<EOF
input_dir=$input_dir
input_file_list=$input_file_list
input_file_list_sha256=$input_file_list_hash
matrix_month_feature=$(matrix_month_dir_name "$input_file_list")
epoch_seed=$EPOCH_SEED
epoch_sample_count=$EPOCH_SAMPLE_COUNT
aggregate_epochs=$AGGREGATE_EPOCHS
aggregate_epoch_count=$AGGREGATE_EPOCH_COUNT
aggregate_method=sum_raw_demands_then_scale
epoch_selection_file=${EPOCH_SELECTION_FILE:-<none>}
epoch_xml_paths=${EPOCH_XML_PATHS[*]:-<none>}
host_node_id_regex=$host_node_id_regex
prefix_isolated_port_count=$prefix_isolated_port_count
target_port_count=$PORT_COUNT
reduction_method=$REDUCTION_METHOD
split_alpha=$SPLIT_ALPHA
split_selection=$SPLIT_SELECTION
split_method=$SPLIT_METHOD
port_rate_gbps=$PORT_RATE_GBPS
epoch_duration_us=$EPOCH_DURATION_US
epochs_per_output=$EPOCHS_PER_OUTPUT
matrix_mode=$MATRIX_MODE
group_hash_mode=$GROUP_HASH_MODE
group_hash_buckets=$GROUP_HASH_BUCKETS
EOF
  if [[ "$MATRIX_MODE" == "group_weighted" ]]; then
    echo "group_mapping_version=$GROUP_WEIGHTED_MAPPING_VERSION"
  fi
  cat <<EOF
zipf_alpha=$ZIPF_ALPHA
uniform_mix=$UNIFORM_MIX
destination_uniform_mix=$DESTINATION_UNIFORM_MIX
target_load_percent=$load_percent
target_port_gbps=$target_gbps
target_switch_load=$target_load
EOF
}

matrix_cache_matches_config() {
  local matrix_dir="$1"
  local input_dir="$2"
  local load="$3"
  local kind="$4"
  local input_file_list="$5"
  local config_file="$matrix_dir/cache-config.txt"
  local part_files=("$matrix_dir"/epoch-*.txt)

  [[ -f "$config_file" ]] || return 1
  [[ -f "$matrix_dir/matrix.txt" ]] || return 1
  [[ -f "$matrix_dir/incast-eval.log" ]] || return 1
  [[ "${#part_files[@]}" -gt 0 ]] || return 1
  if (( $(prefix_isolated_port_count_for_kind "$kind") > 0 )); then
    [[ -f "$matrix_dir/prefix-isolated-port-map.csv" ]] || return 1
  fi
  if [[ "$MATRIX_MODE" == "group_weighted" ]]; then
    [[ -f "$matrix_dir/group-port-map.csv" ]] || return 1
  fi
  local original_port_count
  original_port_count=$(original_port_count_for_kind "$kind")
  if [[ "$MATRIX_MODE" != "group_weighted" && "$PORT_COUNT" != "0" && "$PORT_COUNT" -lt "$original_port_count" ]]; then
    if [[ "$REDUCTION_METHOD" == "drop-coldest" ]]; then
      [[ -f "$matrix_dir/reduced-port-map.csv" ]] || return 1
      [[ -f "$matrix_dir/reduction-summary.csv" ]] || return 1
    else
      [[ -f "$matrix_dir/aggregated-port-map.csv" ]] || return 1
      [[ -f "$matrix_dir/aggregation-summary.csv" ]] || return 1
      [[ -f "$matrix_dir/aggregation-internal-traffic.csv" ]] || return 1
    fi
  elif [[ "$MATRIX_MODE" != "group_weighted" && "$PORT_COUNT" -gt "$original_port_count" ]]; then
    [[ -f "$matrix_dir/expanded-port-map.csv" ]] || return 1
  fi
  [[ "$(< "$config_file")" == "$(matrix_cache_config_text "$input_dir" "$load" "$kind" "$input_file_list")" ]]
}


plot_if_exists() {
  local input_file="$1"
  shift
  if [[ -f "$input_file" ]]; then
    python3 "$REPO_ROOT/scripts/plot-stats.py" -f "$input_file" "$@"
  fi
}

split_trace_files() {
  local test_name="$1"

  [[ -f "voq-stats-${test_name}.csv" ]] && \
    python "$REPO_ROOT/scripts/split-stats.py" -t "$test_name" -s voq-stats -k port priority
  [[ -f "packet-read-latency-${test_name}.csv" ]] && \
    python "$REPO_ROOT/scripts/split-stats.py" -t "$test_name" -s packet-read-latency -k port
  [[ -f "packet-admin-${test_name}.csv" ]] && \
    python "$REPO_ROOT/scripts/split-stats.py" -t "$test_name" -s packet-admin -k port
  [[ -f "egress-buffer-usage-${test_name}.csv" ]] && \
    python "$REPO_ROOT/scripts/split-stats.py" -t "$test_name" -s egress-buffer-usage -k port
  [[ -f "port-tx-complete-${test_name}.csv" ]] && \
    python "$REPO_ROOT/scripts/split-stats.py" -t "$test_name" -s port-tx-complete -k port

  return 0
}

plot_trace_files() {
  local test_name="$1"

  for file in voq-stats-"$test_name"-port-*-priority-*.csv; do
    local port
    local prio
    local base_out
    port=$(echo "$file" | sed -E "s/.*-port-([0-9]+)-.*/\1/")
    prio=$(echo "$file" | sed -E "s/.*-priority-([0-9]+)\.csv/\1/")
    base_out="port-${port}-priority-${prio}"

    plot_if_exists "$file" -x time -y sram_buffered_pkts dram_buffered_pkts total_buffered_pkts \
      -o "voq-buffered-pkts-${base_out}.png" --title "voq-buffered-pkts-${base_out}"
    plot_if_exists "$file" -x time -y sram_buffered_bytes dram_buffered_bytes total_buffered_bytes \
      -o "voq-buffered-bytes-${base_out}.png" --title "voq-buffered-bytes-${base_out}"
    plot_if_exists "$file" -x time -y total_dropped_bytes \
      -o "voq-drop-bytes-${base_out}.png" --title "voq-drop-bytes-${base_out}"
    plot_if_exists "$file" -x time -y total_dropped_pkts \
      -o "voq-drop-pkts-${base_out}.png" --title "voq-drop-pkts-${base_out}"
  done

  plot_if_exists "tm-stats-${test_name}.csv" -x time \
    -y sram_buffered_bytes dram_buffered_bytes total_buffered_bytes \
    -o tm-buffer-bytes.png --title tm-buffer-bytes
  plot_if_exists "tm-stats-${test_name}.csv" -x time \
    -y sram_buffered_pkts dram_buffered_pkts total_buffered_pkts \
    -o tm-buffer-pkts.png --title tm-buffer-pkts
  plot_if_exists "tm-stats-${test_name}.csv" -x time -y total_dropped_bytes \
    -o tm-drop-bytes.png --title tm-drop-bytes
  plot_if_exists "tm-stats-${test_name}.csv" -x time -y total_dropped_pkts \
    -o tm-drop-pkts.png --title tm-drop-pkts

  plot_if_exists "sram-buffer-usage-${test_name}.csv" -x time -y allocated_sram_bytes \
    -o sram-usage.png --title sram-usage
  plot_if_exists "sram-throughput-${test_name}.csv" -x end -y read_rate write_rate total_rate \
    -o sram-throughput.png --title sram-throughput
  plot_if_exists "dram-buffer-usage-${test_name}.csv" -x time -y allocated_dram_bytes \
    -o dram-usage.png --title dram-usage
  plot_if_exists "dram-throughput-${test_name}.csv" -x end -y read_rate write_rate total_rate \
    -o dram-throughput.png --title dram-throughput
  plot_if_exists "wcache-usage-${test_name}.csv" -x time -y allocated_wbuffer_bytes \
    -o wcache-usage.png --title wcache-usage
  plot_if_exists "wcache-throughput-${test_name}.csv" -x end -y read_rate write_rate total_rate \
    -o wcache-throughput.png --title wcache-throughput

  for file in port-throughput-"$test_name"-port-*.csv; do
    local port
    port=$(echo "$file" | sed -E "s/.*-port-([0-9]+)\.csv/\1/")
    plot_if_exists "$file" -x end -y send_rate \
      -o "port-${port}-throughput.png" --title "port-${port}-throughput"
  done

  for file in packet-read-latency-"$test_name"-port-*.csv; do
    local port
    port=$(echo "$file" | sed -E "s/.*-port-([0-9]+)\.csv/\1/")
    plot_if_exists "$file" -x time -y delay queuing_delay memory_delay actual_delay \
      -o "packet-read-latency-port-${port}.png" --title "packet-read-latency-port-${port}"
  done

  plot_if_exists "dram-scheduler-stats-${test_name}.csv" -x time \
    -y recv_write_bytes recv_write_pkts issue_write_bytes issue_write_pkts cancel_write_bytes cancel_write_pkts recv_read_bytes recv_read_pkts issue_read_bytes issue_read_pkts forward_read_bytes forward_read_pkts \
    -o "dram_scheduler-stats.png" --title "dram_scheduler-stats"

  for file in egress-buffer-usage-"$test_name"-port-*.csv; do
    local port
    port=$(echo "$file" | sed -E "s/.*-port-([0-9]+)\.csv/\1/")
    plot_if_exists "$file" -x time -y egress_buffer_usage \
      -o "egress-buffer-usage-port-${port}.png" --title "egress-buffer-usage-port-${port}"
  done

  return 0
}

scenario_results_root() {
  local kind="$1"
  local selection_strategy="$2"
  local scenario_name

  scenario_name="$(scenario_name_for_kind "$kind")"
  echo "$RUN_ROOT/$scenario_name/$(feature_name_for_strategy "$selection_strategy")"
}

strategy_results_root() {
  local kind="$1"
  local selection_strategy="$2"
  local run_group="${3:-$ACTIVE_RUN_GROUP}"

  echo "$(scenario_results_root "$kind" "$selection_strategy")/$run_group"
}

run_case() {
  local binary_path="$1"
  local sim_name="$2"
  local target_dir="$3"
  local matrix_file="$4"
  local matrix_kind="$5"
  local bm="$6"
  local trace_port_count="$7"
  local sampled_parts_file="$8"
  local selection_strategy="$9"
  local topology_yaml="${10}"
  local kind="${11}"
  local load_percent="${12}"
  local case_id="${13:-$bm}"
  local themis_swap_out_alpha="${14:-}"
  local themis_swap_in_alpha="${15:-}"
  local simulation_port_count="$PORT_COUNT"
  if (( $(prefix_isolated_port_count_for_kind "$kind") > 0 )); then
    simulation_port_count=0
  fi
  local bm_profile="${BM_PROFILE[$bm]}"
  local default_traffic_class
  local resolved_flow_start_mode
  local resolved_flow_start_value_us
  local resolved_matrix_duration_us

  default_traffic_class=$(traffic_class_for_bm_profile "$bm_profile")
  resolve_flow_start_parameters "$matrix_file" "$load_percent"
  resolved_flow_start_mode="$RESOLVED_FLOW_START_MODE"
  resolved_flow_start_value_us="$RESOLVED_FLOW_START_VALUE_US"
  resolved_matrix_duration_us="$RESOLVED_MATRIX_DURATION_US"

  mkdir -p "$target_dir"
  echo "RUNNING" > "$target_dir/case.status"
  cp "$matrix_file" "$target_dir/input-matrix.txt"
  printf "%s\n" "$matrix_file" > "$target_dir/input-matrix-source.txt"
  if [[ -n "$sampled_parts_file" && -f "$sampled_parts_file" ]]; then
    cp "$sampled_parts_file" "$target_dir/input-epochs.txt"
    cp "$sampled_parts_file" "$target_dir/input-epochs-${selection_strategy}.txt"
  fi
  printf "%s\n" "$selection_strategy" > "$target_dir/epoch-selection-strategy.txt"
  printf "%s\n" "$bm_profile" > "$target_dir/bm-profile.txt"
  {
    echo "case_id=$case_id"
    echo "base_bm=$bm"
    if [[ -n "$themis_swap_out_alpha" ]]; then
      echo "themis_swap_out_alpha=$themis_swap_out_alpha"
      echo "themis_swap_in_alpha=$themis_swap_in_alpha"
      echo "themis_groups=${THEMIS_SWEEP_CASE_GROUPS[$case_id]-}"
    fi
    echo "epoch_seed=$EPOCH_SEED"
    echo "epoch_selection_file=${EPOCH_SELECTION_FILE:-<none>}"
    echo "flow_start_mean_us=$FLOW_START_MEAN_US"
    echo "flow_start_mode=$FLOW_START_MODE"
    echo "resolved_flow_start_value_us=$resolved_flow_start_value_us"
    echo "resolved_flow_start_mode=$resolved_flow_start_mode"
    echo "matrix_duration_us=$resolved_matrix_duration_us"
    echo "epoch_xml_paths=${EPOCH_XML_PATHS[*]:-<none>}"
    echo "epoch_sample_count=$EPOCH_SAMPLE_COUNT"
    echo "aggregate_epochs=$AGGREGATE_EPOCHS"
    echo "aggregate_epoch_count=$AGGREGATE_EPOCH_COUNT"
    echo "aggregate_method=sum_raw_demands_then_scale"
    echo "matrix_mode=$MATRIX_MODE"
    echo "group_hash_mode=$GROUP_HASH_MODE"
    echo "group_hash_buckets=$GROUP_HASH_BUCKETS"
    echo "reduction_method=$REDUCTION_METHOD"
    echo "split_alpha=$SPLIT_ALPHA"
    echo "split_selection=$SPLIT_SELECTION"
    echo "split_method=$SPLIT_METHOD"
    echo "rng_seed=$RNG_SEED"
    echo "rng_run=$RNG_RUN"
  } > "$target_dir/reproducibility-config.txt"

  local cmd=(
    "$binary_path"
    "--SelfTest=0"
    "--RngSeed=$RNG_SEED"
    "--RngRun=$RNG_RUN"
    "--SimName=$sim_name"
    "--OutputDir=$target_dir"
    "--MatrixFile=$matrix_file"
    "--FlowStartMeanUs=$resolved_flow_start_value_us"
    "--MatrixKind=$matrix_kind"
    "--FlowStartMode=$resolved_flow_start_mode"
    "--bm=${bm,,}"
    "--TopologyYaml=$topology_yaml"
    "--PortRateGbps=$PORT_RATE_GBPS"
    "--PortCount=$simulation_port_count"
    "--PktSize=$PKT_SIZE"
    "--DefaultTrafficClass=$default_traffic_class"
    "--MeasureWindowUs=$MEASURE_WINDOW_US"
    "--TracePortCount=$trace_port_count"
    "--EnableTracing=$ENABLE_TRACING"
    "--DrainGuardUs=$DRAIN_GUARD_US"
  )
  if [[ "$OVERRIDE_LINK_DELAY" == "1" ]]; then
    cmd+=("--LinkDelayUs=$LINK_DELAY_US")
  fi
  if [[ "$OVERRIDE_MTU" == "1" ]]; then
    cmd+=("--Mtu=$MTU")
  fi
  if [[ "$OVERRIDE_HOST_QUEUE" == "1" ]]; then
    cmd+=("--HostQueueMb=$HOST_QUEUE_MB")
  fi
  if [[ -n "$themis_swap_out_alpha" ]]; then
    cmd+=("--ThemisPortwiseSwapOutAlpha=$themis_swap_out_alpha")
    cmd+=("--ThemisPortwiseSwapInAlpha=$themis_swap_in_alpha")
  fi

  {
    printf '[run] group=%s scenario=%s kind=%s strategy=%s bm=%s load=%s%% target=%sGbps output=%s\n' \
      "$ACTIVE_RUN_GROUP" "$kind" "$kind" "$selection_strategy" "$bm" "$load_percent" \
      "$(load_target_gbps "$load_percent")" "$target_dir"
    printf '[flow-start] requested_mode=%s resolved_mode=%s load=%s%% matrix_duration_us=%s %s=%s\n' \
      "$FLOW_START_MODE" "$resolved_flow_start_mode" "$load_percent" \
      "$resolved_matrix_duration_us" "$(flow_start_value_label "$resolved_flow_start_mode")" \
      "$resolved_flow_start_value_us"
    if [[ -n "$themis_swap_out_alpha" ]]; then
      printf '[themis] case_id=%s base_bm=%s swap_out_alpha=%s swap_in_alpha=%s groups=%s\n' \
        "$case_id" "$bm" "$themis_swap_out_alpha" "$themis_swap_in_alpha" \
        "${THEMIS_SWEEP_CASE_GROUPS[$case_id]-}"
    fi
    printf '  %q' "${cmd[@]}"
    printf '\n'
    printf '[stage:simulation-run] group=%s scenario=%s status=start kind=%s strategy=%s bm=%s load=%s%% output=%s\n' \
      "$ACTIVE_RUN_GROUP" "$kind" "$kind" "$selection_strategy" "$bm" "$load_percent" "$target_dir"
  }

  if ! "${cmd[@]}"; then
    printf '[stage:simulation-run] group=%s scenario=%s status=failed kind=%s strategy=%s bm=%s load=%s%% output=%s\n' \
      "$ACTIVE_RUN_GROUP" "$kind" "$kind" "$selection_strategy" "$bm" "$load_percent" "$target_dir"
    echo "FAILED" > "$target_dir/case.status"
    return 1
  fi

  local flow_monitor="$target_dir/flow-monitor/flow-monitor-${sim_name}.xml"
  if [[ ! -s "$flow_monitor" ]]; then
    echo "missing or empty flow monitor output: $flow_monitor" >&2
    printf '[stage:simulation-run] group=%s scenario=%s status=failed reason=missing-flow-monitor output=%s\n' \
      "$ACTIVE_RUN_GROUP" "$kind" "$target_dir"
    echo "FAILED" > "$target_dir/case.status"
    return 1
  fi
  if ! grep -q "<Flow " "$flow_monitor"; then
    echo "flow monitor has no flow records: $flow_monitor" >&2
    printf '[stage:simulation-run] group=%s scenario=%s status=failed reason=empty-flow-monitor output=%s\n' \
      "$ACTIVE_RUN_GROUP" "$kind" "$target_dir"
    echo "FAILED" > "$target_dir/case.status"
    return 1
  fi

  if [[ "$ENABLE_TRACING" == "1" ]]; then
    local tm_stats="$target_dir/tm-stats-${sim_name}.csv"
    if [[ ! -f "$tm_stats" || "$(wc -l < "$tm_stats")" -le 1 ]]; then
      echo "trace csv files contain no data rows in $target_dir" >&2
      printf '[stage:simulation-run] group=%s scenario=%s status=failed reason=empty-trace output=%s\n' \
        "$ACTIVE_RUN_GROUP" "$kind" "$target_dir"
      echo "FAILED" > "$target_dir/case.status"
      return 1
    fi
  fi

  echo "OK" > "$target_dir/case.status"
  printf '[stage:simulation-run] group=%s scenario=%s status=done kind=%s strategy=%s bm=%s load=%s%% output=%s\n' \
    "$ACTIVE_RUN_GROUP" "$kind" "$kind" "$selection_strategy" "$bm" "$load_percent" "$target_dir"
  printf '[done] group=%s scenario=%s kind=%s strategy=%s bm=%s load=%s%% output=%s\n' \
    "$ACTIVE_RUN_GROUP" "$kind" "$kind" "$selection_strategy" "$bm" "$load_percent" "$target_dir"
}

PREPARED_MATRIX_DIR=""
SAMPLED_MATRIX_FILES=()
SAMPLED_MATRIX_FILE=""
SAMPLED_PARTS_FILE=""
declare -A SHARED_EPOCH_SELECTION_FILES
SELECTED_XML_FILE_LIST=""
SELECTED_XML_SELECTION_SOURCE=""

epoch_selection_file_for_kind() {
  local kind="$1"
  local requested="$EPOCH_SELECTION_FILE"
  local resolved=""

  if [[ "$requested" == *"{kind}"* ]]; then
    resolved="${requested//\{kind\}/$kind}"
  elif [[ -d "$requested" ]]; then
    if [[ "${#kinds_to_run[@]}" -eq 1 && -f "$requested/selected-xml-files.txt" ]]; then
      resolved="$requested/selected-xml-files.txt"
    elif [[ -f "$requested/$kind/selected-xml-files.txt" ]]; then
      resolved="$requested/$kind/selected-xml-files.txt"
    elif [[ -f "$requested/$kind.txt" ]]; then
      resolved="$requested/$kind.txt"
    else
      echo "cannot resolve epoch selection for $kind under directory: $requested" >&2
      exit 1
    fi
  elif [[ "${#kinds_to_run[@]}" -gt 1 ]]; then
    echo "--epoch-selection-file with --kind all must contain {kind} or name a directory" >&2
    exit 1
  else
    resolved="$requested"
  fi

  if [[ ! -f "$resolved" ]]; then
    echo "epoch selection file does not exist for $kind: $resolved" >&2
    exit 1
  fi
  printf "%s/%s\n" "$(cd "$(dirname "$resolved")" && pwd)" "$(basename "$resolved")"
}

validate_selected_xml_files() {
  local selection_file="$1"
  local normalized_file="${selection_file}.normalized.$$"
  local entry=""
  local candidate=""
  local resolved=""
  local count=0
  declare -A seen=()

  : > "$normalized_file"
  while IFS= read -r entry; do
    [[ -n "$entry" ]] || continue
    if [[ "$entry" != *.xml ]]; then
      echo "epoch selection entries must name XML files: $entry" >&2
      exit 1
    fi
    if [[ "$entry" == /* ]]; then
      candidate="$entry"
    else
      candidate="$RUN_CWD/$entry"
    fi
    if [[ ! -f "$candidate" ]]; then
      echo "selected XML file does not exist: $candidate" >&2
      exit 1
    fi
    resolved=$(realpath -e -- "$candidate")
    if [[ -n "${seen[$resolved]+x}" ]]; then
      echo "duplicate epoch selection entry: $resolved" >&2
      exit 1
    fi
    seen["$resolved"]=1
    printf "%s\n" "$resolved" >> "$normalized_file"
    count=$((count + 1))
  done < "$selection_file"

  if [[ "$count" -eq 0 ]]; then
    echo "epoch selection file is empty: $selection_file" >&2
    exit 1
  fi
  mv "$normalized_file" "$selection_file"
}

epoch_interval_seconds_for_kind() {
  case "$1" in
    brain) echo 3600 ;;
    geant22) echo 900 ;;
    germany17|germany50) echo 300 ;;
    *)
      echo "unsupported kind for contiguous epoch selection: $1" >&2
      exit 1
      ;;
  esac
}

contiguous_epoch_window_starts() {
  local window_size="$1"
  local interval_seconds="$2"

  awk -v window_size="$window_size" -v interval_seconds="$interval_seconds" '
    {
      if (!match($0, /[0-9][0-9][0-9][0-9][0-9][0-9][0-9][0-9]-[0-9][0-9][0-9][0-9]/)) {
        next
      }
      timestamp = substr($0, RSTART, RLENGTH)
      epoch[NR] = mktime(substr(timestamp, 1, 4) " " substr(timestamp, 5, 2) " " substr(timestamp, 7, 2) " " substr(timestamp, 10, 2) " " substr(timestamp, 12, 2) " 0")
      line_count = NR
    }
    END {
      for (start = 1; start + window_size - 1 <= line_count; start++) {
        valid = 1
        for (offset = 1; offset < window_size; offset++) {
          if (epoch[start + offset] - epoch[start + offset - 1] != interval_seconds) {
            valid = 0
            break
          }
        }
        if (valid) {
          print start - 1
        }
      }
    }
  '
}

select_xml_files() {
  local kind="$1"
  local input_dir="$2"
  local selection_dir="$MATRIX_BASE/$kind"
  local selection_file="$selection_dir/random-xml-files.txt"
  local xml_files=()
  local sample_count="$EPOCH_SAMPLE_COUNT"
  local temporary_selection_file="$selection_file.tmp.$$"
  local xml_path=""
  local xml_name=""
  local score=""
  local provided_selection_file=""

  mkdir -p "$selection_dir"
  if [[ "${#EPOCH_XML_PATHS[@]}" -gt 0 ]]; then
    if [[ "$AGGREGATE_EPOCHS" != "1" ]]; then
      printf "%s\n" "${EPOCH_XML_PATHS[@]}" > "$temporary_selection_file"
      SELECTED_XML_SELECTION_SOURCE="cli"
      echo "using ${#EPOCH_XML_PATHS[@]} XML epoch path(s) supplied by --epoch-xml"
    else
      mapfile -t xml_files < <(printf "%s\n" "$input_dir"/*.xml | LC_ALL=C sort)
      if [[ "${#xml_files[@]}" -eq 0 ]]; then
        echo "no XML files found in $input_dir" >&2
        exit 1
      fi

      local interval_seconds
      interval_seconds=$(epoch_interval_seconds_for_kind "$kind")
      local candidate_starts=()
      mapfile -t candidate_starts < <(
        printf "%s\n" "${xml_files[@]}" |
          contiguous_epoch_window_starts "$AGGREGATE_EPOCH_COUNT" "$interval_seconds"
      )
      declare -A xml_start_indices=()
      declare -A valid_start_indices=()
      declare -A selected_paths=()
      local start_path=""
      local resolved_start_path=""
      local start_index=""
      local offset=""
      local candidate_path=""

      for start_index in "${!xml_files[@]}"; do
        xml_start_indices["${xml_files[$start_index]}"]="$start_index"
      done
      for start_index in "${candidate_starts[@]}"; do
        valid_start_indices["$start_index"]=1
      done

      : > "$temporary_selection_file"
      for start_path in "${EPOCH_XML_PATHS[@]}"; do
        if [[ "$start_path" == /* ]]; then
          resolved_start_path="$start_path"
        else
          resolved_start_path="$RUN_CWD/$start_path"
        fi
        if [[ ! -f "$resolved_start_path" ]]; then
          echo "specified XML start file does not exist: $resolved_start_path" >&2
          exit 1
        fi
        resolved_start_path=$(realpath -e -- "$resolved_start_path")
        start_index="${xml_start_indices[$resolved_start_path]-}"
        if [[ -z "$start_index" ]]; then
          echo "specified XML start file is not in the $kind input directory: $resolved_start_path" >&2
          exit 1
        fi
        if [[ -z "${valid_start_indices[$start_index]+x}" ]]; then
          echo "specified XML cannot start a contiguous $AGGREGATE_EPOCH_COUNT-epoch window: $resolved_start_path" >&2
          exit 1
        fi

        for ((offset = 0; offset < AGGREGATE_EPOCH_COUNT; offset++)); do
          candidate_path="${xml_files[$((start_index + offset))]}"
          if [[ -n "${selected_paths[$candidate_path]+x}" ]]; then
            echo "specified XML start windows overlap at: $candidate_path" >&2
            exit 1
          fi
        done
        for ((offset = 0; offset < AGGREGATE_EPOCH_COUNT; offset++)); do
          candidate_path="${xml_files[$((start_index + offset))]}"
          printf "%s\n" "$candidate_path" >> "$temporary_selection_file"
          selected_paths["$candidate_path"]=1
        done
      done
      SELECTED_XML_SELECTION_SOURCE="cli-contiguous"
      echo "using ${#EPOCH_XML_PATHS[@]} --epoch-xml start path(s), each expanded to a contiguous $AGGREGATE_EPOCH_COUNT-epoch window"
    fi
  elif [[ -n "$EPOCH_SELECTION_FILE" ]]; then
    provided_selection_file=$(epoch_selection_file_for_kind "$kind")
    sed -e "s/\r$//" -e "s/^[[:space:]]*//" -e "s/[[:space:]]*$//" -e "/^$/d" \
      "$provided_selection_file" > "$temporary_selection_file"
    SELECTED_XML_SELECTION_SOURCE="file:$provided_selection_file"
    echo "reusing XML epoch selection for $kind: $provided_selection_file"
  else
    mapfile -t xml_files < <(printf "%s\n" "$input_dir"/*.xml | LC_ALL=C sort)
    if [[ "${#xml_files[@]}" -eq 0 ]]; then
      echo "no XML files found in $input_dir" >&2
      exit 1
    fi

    local window_size=1
    if [[ "$AGGREGATE_EPOCHS" == "1" ]]; then
      window_size="$AGGREGATE_EPOCH_COUNT"
    fi
    local interval_seconds
    interval_seconds=$(epoch_interval_seconds_for_kind "$kind")
    local candidate_starts=()
    local ordered_starts=()
    local start_index=""
    local offset=""
    local candidate_path=""
    local window_available=""
    local selected_window_count=0
    declare -A selected_paths=()

    mapfile -t candidate_starts < <(
      printf "%s\n" "${xml_files[@]}" |
        contiguous_epoch_window_starts "$window_size" "$interval_seconds"
    )
    if [[ "${#candidate_starts[@]}" -eq 0 ]]; then
      echo "no contiguous $window_size-epoch windows found in $input_dir" >&2
      exit 1
    fi

    if [[ "$EPOCH_SEED" == "random" ]]; then
      mapfile -t ordered_starts < <(printf "%s\n" "${candidate_starts[@]}" | shuf)
      SELECTED_XML_SELECTION_SOURCE="random-contiguous"
    else
      mapfile -t ordered_starts < <(
        for start_index in "${candidate_starts[@]}"; do
          candidate_path="${xml_files[$start_index]}"
          xml_name="${candidate_path##*/}"
          score=$(printf "%s\0%s\0%s" "$EPOCH_SEED" "$kind" "$xml_name" | sha256sum)
          printf "%s %s\n" "${score%% *}" "$start_index"
        done | LC_ALL=C sort -k1,1 -k2,2 | awk '{ print $2 }'
      )
      SELECTED_XML_SELECTION_SOURCE="seed:$EPOCH_SEED:contiguous"
    fi

    : > "$temporary_selection_file"
    for start_index in "${ordered_starts[@]}"; do
      window_available=1
      for ((offset = 0; offset < window_size; offset++)); do
        candidate_path="${xml_files[$((start_index + offset))]}"
        if [[ -n "${selected_paths[$candidate_path]+x}" ]]; then
          window_available=0
          break
        fi
      done
      [[ "$window_available" == "1" ]] || continue

      for ((offset = 0; offset < window_size; offset++)); do
        candidate_path="${xml_files[$((start_index + offset))]}"
        printf "%s\n" "$candidate_path" >> "$temporary_selection_file"
        selected_paths["$candidate_path"]=1
      done
      selected_window_count=$((selected_window_count + 1))
      if [[ "$selected_window_count" -eq "$sample_count" ]]; then
        break
      fi
    done

    if [[ "$selected_window_count" -eq 0 ]]; then
      echo "failed to select a contiguous $window_size-epoch window from $input_dir" >&2
      exit 1
    fi
    if [[ "$selected_window_count" -lt "$sample_count" ]]; then
      echo "requested $sample_count contiguous epoch windows, but only found $selected_window_count non-overlapping windows" >&2
    fi
    echo "selected $selected_window_count contiguous $window_size-epoch window(s) using $SELECTED_XML_SELECTION_SOURCE: $selection_file"
  fi

  validate_selected_xml_files "$temporary_selection_file"
  mv "$temporary_selection_file" "$selection_file"
  SELECTED_XML_FILE_LIST="$selection_file"
  sed "s#^#  #" "$selection_file"
}

declare -A SHARED_XML_SELECTION_FILES
declare -A SHARED_XML_SELECTION_SOURCES

matrix_dir_for_kind_load() {
  local kind="$1"
  local load="$2"
  local input_file_list="$3"

  echo "$MATRIX_BASE/$kind/$(matrix_variant_dir_name "$kind" "$input_file_list")/$(rate_load_dir_name "$load")"
}

prepare_matrix_files() {
  local kind="$1"
  local load="$2"
  local input_dir="$3"
  local target_load
  local input_file_list="$4"
  target_load=$(load_ratio "$load")
  local matrix_dir
  matrix_dir=$(matrix_dir_for_kind_load "$kind" "$load" "$input_file_list")
  local work_dir="$matrix_dir/convert-work.${BASHPID:-$$}"
  local generated_parts=()

  if matrix_cache_matches_config "$matrix_dir" "$input_dir" "$load" "$kind" "$input_file_list"; then
    echo "using existing matrix files in: $matrix_dir"
    PREPARED_MATRIX_DIR="$matrix_dir"
    return 0
  fi

  echo "generating matrix files in: $matrix_dir"
  rm -rf "$work_dir"
  mkdir -p "$work_dir"

  local aggregation_args=()
  if [[ "$AGGREGATE_EPOCHS" == "1" ]]; then
    aggregation_args=(--aggregate-epochs --aggregate-epoch-count "$AGGREGATE_EPOCH_COUNT")
  fi

  local group_hash_args=()
  if [[ "$MATRIX_MODE" == "group_weighted" ]]; then
    group_hash_args=(--group-hash-mode "$GROUP_HASH_MODE" --group-hash-buckets "$GROUP_HASH_BUCKETS")
  fi

  python3 "$REPO_ROOT/examples/hybrid-buffer/tools/convert-sndlib-xml-to-backbone-matrix.py" \
    --input-dir "$input_dir" \
    --input-file-list "$input_file_list" \
    --host-node-id-regex "$(host_node_id_regex_for_kind "$kind")" \
    --prefix-isolated-port-count "$(prefix_isolated_port_count_for_kind "$kind")" \
    --target-port-count "$PORT_COUNT" \
    --reduction-method "$REDUCTION_METHOD" \
    --split-alpha "$SPLIT_ALPHA" \
    --split-selection "$SPLIT_SELECTION" \
    --output-dir "$work_dir" \
    --epochs-per-output "$EPOCHS_PER_OUTPUT" \
    --mode "$MATRIX_MODE" \
    "${group_hash_args[@]}" \
    --zipf-alpha "$ZIPF_ALPHA" \
    --uniform-mix "$UNIFORM_MIX" \
    --destination-uniform-mix "$DESTINATION_UNIFORM_MIX" \
    --port-rate-gbps "$PORT_RATE_GBPS" \
    --target-switch-load "$target_load" \
    --epoch-duration-us "$EPOCH_DURATION_US" \
    "${aggregation_args[@]}" \
    > "$work_dir/incast-eval.log" 2>&1

  generated_parts=("$work_dir"/epoch-*.txt)
  if [[ "${#generated_parts[@]}" -eq 0 ]]; then
    echo "converted matrix files not found in: $work_dir" >&2
    rm -rf "$work_dir"
    exit 1
  fi

  mkdir -p "$matrix_dir"
  rm -f "$matrix_dir"/epoch-*.txt \
        "$matrix_dir"/part-*.txt \
        "$matrix_dir/matrix.txt" \
        "$matrix_dir"/sampled-matrix*.txt \
        "$matrix_dir/incast-eval.log" \
        "$matrix_dir"/sampled-parts*.txt \
        "$matrix_dir/prefix-isolated-port-map.csv" \
        "$matrix_dir/expanded-port-map.csv" \
        "$matrix_dir/reduced-port-map.csv" \
        "$matrix_dir/reduction-summary.csv" \
        "$matrix_dir/aggregated-port-map.csv" \
        "$matrix_dir/aggregation-summary.csv" \
        "$matrix_dir/aggregation-internal-traffic.csv" \
        "$matrix_dir/group-port-map.csv" \
        "$matrix_dir/cache-config.txt"
  mv "$work_dir"/epoch-*.txt "$matrix_dir"/
  mv "$work_dir/incast-eval.log" "$matrix_dir/incast-eval.log"
  if [[ -f "$work_dir/prefix-isolated-port-map.csv" ]]; then
    mv "$work_dir/prefix-isolated-port-map.csv" "$matrix_dir/prefix-isolated-port-map.csv"
  fi
  if [[ -f "$work_dir/expanded-port-map.csv" ]]; then
    mv "$work_dir/expanded-port-map.csv" "$matrix_dir/expanded-port-map.csv"
  fi
  if [[ -f "$work_dir/group-port-map.csv" ]]; then
    mv "$work_dir/group-port-map.csv" "$matrix_dir/group-port-map.csv"
  fi
  for reduction_file in reduced-port-map.csv reduction-summary.csv; do
    if [[ -f "$work_dir/$reduction_file" ]]; then
      mv "$work_dir/$reduction_file" "$matrix_dir/$reduction_file"
    fi
  done
  for aggregation_file in aggregated-port-map.csv aggregation-summary.csv aggregation-internal-traffic.csv; do
    if [[ -f "$work_dir/$aggregation_file" ]]; then
      mv "$work_dir/$aggregation_file" "$matrix_dir/$aggregation_file"
    fi
  done
  cp "$matrix_dir/$(basename "${generated_parts[0]}")" "$matrix_dir/matrix.txt"
  matrix_cache_config_text "$input_dir" "$load" "$kind" "$input_file_list" > "$matrix_dir/cache-config.txt"
  rm -rf "$work_dir"
  PREPARED_MATRIX_DIR="$matrix_dir"
}

sample_epoch_files() {
  local matrix_dir="$1"
  local selection_strategy="$2"
  local selection_file="$matrix_dir/sampled-parts-${selection_strategy}.txt"
  local part_files=("$matrix_dir"/epoch-*.txt)

  if [[ "$selection_strategy" != "random" ]]; then
    echo "unsupported epoch selection strategy: $selection_strategy" >&2
    exit 1
  fi
  if [[ "${#part_files[@]}" -eq 0 ]]; then
    echo "no part files found in $matrix_dir" >&2
    exit 1
  fi

  SAMPLED_MATRIX_FILES=("${part_files[@]}")
  printf "%s\n" "${SAMPLED_MATRIX_FILES[@]##*/}" > "$selection_file"
  cp "$selection_file" "$matrix_dir/sampled-parts.txt"
  SAMPLED_PARTS_FILE="$selection_file"
  echo "using ${#SAMPLED_MATRIX_FILES[@]} matrix file(s) converted from the selected XML paths for $matrix_dir"
  sed "s#^#  #" "$selection_file"
}


use_shared_epoch_selection() {
  local matrix_dir="$1"
  local selection_strategy="$2"
  local source_selection_file="$3"
  local selection_file="$matrix_dir/sampled-parts-${selection_strategy}.txt"
  local selected_part_names=()
  local part_name

  if [[ ! -f "$source_selection_file" ]]; then
    echo "missing shared epoch selection file: $source_selection_file" >&2
    exit 1
  fi

  mapfile -t selected_part_names < "$source_selection_file"
  if [[ "${#selected_part_names[@]}" -eq 0 ]]; then
    echo "shared epoch selection file is empty: $source_selection_file" >&2
    exit 1
  fi

  SAMPLED_MATRIX_FILES=()
  for part_name in "${selected_part_names[@]}"; do
    if [[ -z "$part_name" ]]; then
      continue
    fi
    if [[ "$part_name" == */* ]]; then
      echo "shared epoch selection must contain part file names, got: $part_name" >&2
      exit 1
    fi
    if [[ ! -f "$matrix_dir/$part_name" ]]; then
      echo "selected epoch $part_name not found in $matrix_dir" >&2
      exit 1
    fi
    SAMPLED_MATRIX_FILES+=("$matrix_dir/$part_name")
  done

  if [[ "${#SAMPLED_MATRIX_FILES[@]}" -eq 0 ]]; then
    echo "shared epoch selection produced no usable matrix files for $matrix_dir" >&2
    exit 1
  fi

  if [[ "$source_selection_file" != "$selection_file" ]]; then
    local tmp_selection_file="${selection_file}.tmp.$$"
    printf "%s\n" "${SAMPLED_MATRIX_FILES[@]##*/}" > "$tmp_selection_file"
    mv "$tmp_selection_file" "$selection_file"
  fi
  cp "$selection_file" "$matrix_dir/sampled-parts.txt"
  SAMPLED_PARTS_FILE="$selection_file"
  echo "reusing ${#SAMPLED_MATRIX_FILES[@]} $selection_strategy epoch file(s) for $matrix_dir"
  sed 's#^#  #' "$selection_file"
}

shared_epoch_selection_key() {
  local kind="$1"
  local selection_strategy="$2"
  echo "$kind:$selection_strategy"
}

first_configured_load() {
  local load
  for load in $LOADS; do
    echo "$load"
    return 0
  done

  echo "--loads must not be empty" >&2
  exit 1
}

first_configured_epoch_selection_strategy() {
  local selection_strategy
  for selection_strategy in $EPOCH_SELECTION_STRATEGIES; do
    echo "$selection_strategy"
    return 0
  done

  echo "--epoch-selection-strategy must not be empty" >&2
  exit 1
}

prepare_shared_epoch_selection() {
  local kind="$1"
  local input_dir="$2"
  local selection_strategy="$3"
  local failed=0
  local index
  local input_file_list
  local key
  local load
  local load_log
  local matrix_dir
  local reference_matrix_dir
  local reference_load
  local reference_selection_file
  local scenario_root
  local selection_file
  local pids=()
  local pid_loads=()
  local pid_logs=()

  select_xml_files "$kind" "$input_dir"
  input_file_list="$SELECTED_XML_FILE_LIST"
  key=$(shared_epoch_selection_key "$kind" "$selection_strategy")
  SHARED_XML_SELECTION_FILES["$key"]="$input_file_list"
  SHARED_XML_SELECTION_SOURCES["$key"]="$SELECTED_XML_SELECTION_SOURCE"
  reference_load=$(first_configured_load)
  scenario_root=$(scenario_results_root "$kind" "$selection_strategy")
  echo "converting the shared XML selection for $kind and assembling each load"
  echo "matrix preparation parallelism: $MATRIX_PREPARE_PARALLEL"

  for load in $LOADS; do
    load_log="$scenario_root/matrix-preparation-load-$(format_number "$load").log"
    printf '[run] stage=matrix-preparation-load kind=%s load=%s%% log=%s\n' \
      "$kind" "$load" "$load_log"
    (
      set -euo pipefail
      printf '[stage:matrix-preparation-load] kind=%s load=%s%% status=start\n' "$kind" "$load"
      prepare_matrix_files "$kind" "$load" "$input_dir" "$input_file_list"
      matrix_dir="$PREPARED_MATRIX_DIR"
      sample_epoch_files "$matrix_dir" "$selection_strategy"
      build_sampled_matrix "$matrix_dir"
      printf '[stage:matrix-preparation-load] kind=%s load=%s%% status=done output=%s\n' \
        "$kind" "$load" "$matrix_dir"
    ) > "$load_log" 2>&1 &
    pids+=("$!")
    pid_loads+=("$load")
    pid_logs+=("$load_log")

    if [[ "${#pids[@]}" -ge "$MATRIX_PREPARE_PARALLEL" ]]; then
      for index in "${!pids[@]}"; do
        if wait "${pids[$index]}"; then
          printf '[done] stage=matrix-preparation-load kind=%s load=%s%% log=%s\n' \
            "$kind" "${pid_loads[$index]}" "${pid_logs[$index]}"
        else
          printf '[fail] stage=matrix-preparation-load kind=%s load=%s%% log=%s\n' \
            "$kind" "${pid_loads[$index]}" "${pid_logs[$index]}" >&2
          failed=1
        fi
      done
      pids=()
      pid_loads=()
      pid_logs=()
    fi
  done

  for index in "${!pids[@]}"; do
    if wait "${pids[$index]}"; then
      printf '[done] stage=matrix-preparation-load kind=%s load=%s%% log=%s\n' \
        "$kind" "${pid_loads[$index]}" "${pid_logs[$index]}"
    else
      printf '[fail] stage=matrix-preparation-load kind=%s load=%s%% log=%s\n' \
        "$kind" "${pid_loads[$index]}" "${pid_logs[$index]}" >&2
      failed=1
    fi
  done

  if [[ "$failed" -ne 0 ]]; then
    return 1
  fi

  reference_matrix_dir=$(matrix_dir_for_kind_load "$kind" "$reference_load" "$input_file_list")
  reference_selection_file="$reference_matrix_dir/sampled-parts-${selection_strategy}.txt"
  if [[ ! -s "$reference_selection_file" || ! -s "$reference_matrix_dir/sampled-matrix.txt" ]]; then
    echo "reference load matrix preparation is incomplete: $reference_matrix_dir" >&2
    return 1
  fi

  for load in $LOADS; do
    matrix_dir=$(matrix_dir_for_kind_load "$kind" "$load" "$input_file_list")
    selection_file="$matrix_dir/sampled-parts-${selection_strategy}.txt"
    if [[ ! -s "$matrix_dir/sampled-matrix.txt" ]] ||
       ! cmp -s "$reference_selection_file" "$selection_file"; then
      echo "matrix preparation differs from reference load=$reference_load: $matrix_dir" >&2
      return 1
    fi
  done

  SHARED_EPOCH_SELECTION_FILES["$key"]="$reference_selection_file"
}


plot_scenario_traffic_matrix_heatmaps() {
  local input_dir="$1"
  local kind="$2"
  local scenario_root="$3"
  local selection_file="$4"
  local load
  local input_file_list="$5"
  local matrix_dir
  local output_dir
  local heatmap_root="$scenario_root/traffic-matrix-heat-map"
  local log_file="$heatmap_root/traffic-matrix-heat-map.log"
  local heatmap_cmd
  local hotspot_cmd

  mkdir -p "$heatmap_root"
  if (( $(prefix_isolated_port_count_for_kind "$kind") > 0 )); then
    printf '[stage:traffic-matrix-heat-map] group=%s scenario=%s status=skipped reason=prefix-isolated output=%s log=%s\n' \
      "$ACTIVE_RUN_GROUP" "$kind" "$heatmap_root" "$log_file"
    return 0
  fi

  printf '[stage:traffic-matrix-heat-map] group=%s scenario=%s status=start output=%s log=%s\n' \
    "$ACTIVE_RUN_GROUP" "$kind" "$heatmap_root" "$log_file"
  {
    printf '[run] group=%s scenario=%s stage=traffic-matrix-heat-map\n' "$ACTIVE_RUN_GROUP" "$kind"
    printf '  input=%s selection=%s matrix_mode=%s\n' "$input_dir" "$selection_file" "$MATRIX_MODE"
  } > "$log_file"

  if {
    for load in $LOADS; do
      matrix_dir=$(matrix_dir_for_kind_load "$kind" "$load" "$input_file_list")
      output_dir="$heatmap_root/$(rate_load_dir_name "$load")"
      heatmap_cmd=(
        python3
        "$REPO_ROOT/examples/hybrid-buffer/tools/plot_traffic_matrix_heatmaps.py"
        --input-dir "$input_dir"
        --input-file-list "$input_file_list"
        --host-node-id-regex "$(host_node_id_regex_for_kind "$kind")"
        --matrix-dir "$matrix_dir"
        --selection-file "$selection_file"
        --output-dir "$output_dir"
        --mode "$MATRIX_MODE"
        --epochs-per-output "$EPOCHS_PER_OUTPUT"
        --aggregate-epoch-count "$AGGREGATE_EPOCH_COUNT"
      )
      printf '[run] group=%s scenario=%s stage=traffic-matrix-heat-map load=%s%%\n' \
        "$ACTIVE_RUN_GROUP" "$kind" "$load"
      printf '  %q' "${heatmap_cmd[@]}"
      printf '\n'
      "${heatmap_cmd[@]}"

      hotspot_cmd=(
        python3
        "$REPO_ROOT/examples/hybrid-buffer/tools/plot_traffic_matrix_hotspot_distribution.py"
        --matrix-dir "$matrix_dir"
        --selection-file "$selection_file"
        --output-dir "$output_dir"
        --mode "$MATRIX_MODE"
      )
      printf '[run] group=%s scenario=%s stage=traffic-matrix-hotspot load=%s%%\n' \
        "$ACTIVE_RUN_GROUP" "$kind" "$load"
      printf '  %q' "${hotspot_cmd[@]}"
      printf '\n'
      "${hotspot_cmd[@]}"
    done
  } >> "$log_file" 2>&1; then
    printf '[stage:traffic-matrix-heat-map] group=%s scenario=%s status=done output=%s log=%s\n' \
      "$ACTIVE_RUN_GROUP" "$kind" "$heatmap_root" "$log_file"
    return 0
  fi

  printf '[stage:traffic-matrix-heat-map] group=%s scenario=%s status=failed output=%s log=%s\n' \
    "$ACTIVE_RUN_GROUP" "$kind" "$heatmap_root" "$log_file" >&2
  return 1
}

build_sampled_matrix() {
  local matrix_dir="$1"
  local output_file="$matrix_dir/sampled-matrix.txt"
  local first_file
  local num_ports
  local port_rate_gbps
  local epoch_duration_us
  local mode
  local index
  local sampled_count="${#SAMPLED_MATRIX_FILES[@]}"

  if [[ "$sampled_count" -eq 0 ]]; then
    echo "no sampled epoch files selected for $matrix_dir" >&2
    exit 1
  fi

  first_file="${SAMPLED_MATRIX_FILES[0]}"
  num_ports=$(awk '$1=="num_ports"{print $2; exit}' "$first_file")
  port_rate_gbps=$(awk '$1=="port_rate_gbps"{print $2; exit}' "$first_file")
  epoch_duration_us=$(awk '$1=="epoch_duration_us"{print $2; exit}' "$first_file")
  mode=$(awk '$1=="mode"{print $2; exit}' "$first_file")

  {
    echo "num_ports $num_ports"
    echo "port_rate_gbps $port_rate_gbps"
    echo "num_epochs $sampled_count"
    echo "epoch_duration_us $epoch_duration_us"
    echo "mode $mode"
    echo

    for index in "${!SAMPLED_MATRIX_FILES[@]}"; do
      echo "epoch $index"
      awk '
        BEGIN { capture = 0 }
        /^epoch / { capture = 1; next }
        capture && NF > 0 { print }
      ' "${SAMPLED_MATRIX_FILES[$index]}"
      if [[ "$index" -lt $((sampled_count - 1)) ]]; then
        echo
      fi
    done
  } > "$output_file"

  SAMPLED_MATRIX_FILE="$output_file"
}

load_prebuilt_sampled_matrix() {
  local matrix_dir="$1"
  local selection_strategy="$2"
  local selection_file="$matrix_dir/sampled-parts-${selection_strategy}.txt"
  local part_name

  if [[ ! -f "$selection_file" || ! -f "$matrix_dir/sampled-matrix.txt" ]]; then
    echo "missing prebuilt sampled matrix files in $matrix_dir" >&2
    exit 1
  fi

  SAMPLED_MATRIX_FILES=()
  while IFS= read -r part_name; do
    [[ -n "$part_name" ]] || continue
    if [[ ! -f "$matrix_dir/$part_name" ]]; then
      echo "prebuilt sampled epoch $part_name not found in $matrix_dir" >&2
      exit 1
    fi
    SAMPLED_MATRIX_FILES+=("$matrix_dir/$part_name")
  done < "$selection_file"

  if [[ ${#SAMPLED_MATRIX_FILES[@]} -eq 0 ]]; then
    echo "prebuilt sampled matrix selection is empty: $selection_file" >&2
    exit 1
  fi

  SAMPLED_PARTS_FILE="$selection_file"
  SAMPLED_MATRIX_FILE="$matrix_dir/sampled-matrix.txt"
}

target_root_dir_for_group() {
  local kind="$1"
  local bm="$2"
  local load="$3"
  local selection_strategy="$4"
  local run_group="$5"

  if [[ -n "$OUTPUT_DIR" ]]; then
    echo "$OUTPUT_DIR"
  else
    echo "$(strategy_results_root "$kind" "$selection_strategy" "$run_group")/${bm,,}/$(rate_load_dir_name "$load")"
  fi
}

selected_bms_for_group() {
  case "$1" in
    comparison)
      printf '%s\n' "${comparison_bms[@]}"
      ;;
    ablation)
      printf '%s\n' "${ablation_bms[@]}"
      ;;
    themis-sweep)
      printf '%s\n' "${THEMIS_SWEEP_CASE_IDS[@]}"
      ;;
    *)
      echo "unsupported run group: $1" >&2
      return 1
      ;;
  esac
}

prepare_case_output_dirs_for_group() {
  local kind="$1"
  local load="$2"
  local selection_file="$3"
  local selection_strategy="$4"
  local run_group="$5"
  local bm
  local target_root

  while IFS= read -r bm; do
    [[ -n "$bm" ]] || continue
    target_root=$(target_root_dir_for_group "$kind" "$bm" "$load" "$selection_strategy" "$run_group")
    rm -rf "$target_root"
    mkdir -p "$target_root"
    cp "$selection_file" "$target_root/selected-epochs.txt"
    cp "$selection_file" "$target_root/selected-epochs-${selection_strategy}.txt"
    printf '%s\n' "$selection_strategy" > "$target_root/epoch-selection-strategy.txt"
  done < <(selected_bms_for_group "$run_group")
}

run_one_case() {
  local kind="$1"
  local load="$2"
  local input_dir="$3"
  local test_name="$4"
  local matrix_kind="$5"
  local trace_port_count="$6"
  local selection_strategy="$7"
  local topology_yaml="$8"
  local run_group="$9"
  local case_id="${10}"
  local bm
  local themis_swap_out_alpha=""
  local themis_swap_in_alpha=""
  local shared_selection_key
  local shared_xml_selection_file
  local matrix_dir
  local selection_file
  local matrix_file
  local target_dir
  local sim_name

  bm=$(themis_case_bm "$case_id")
  if is_themis_portwise_case "$case_id"; then
    themis_swap_out_alpha=$(themis_sweep_value_for_case "$case_id" out)
    themis_swap_in_alpha=$(themis_sweep_value_for_case "$case_id" in)
  fi

  ACTIVE_RUN_GROUP="$run_group"
  shared_selection_key=$(shared_epoch_selection_key "$kind" "$selection_strategy")
  shared_xml_selection_file="${SHARED_XML_SELECTION_FILES[$shared_selection_key]-}"
  if [[ -z "$shared_xml_selection_file" ]]; then
    echo "missing prepared shared XML selection for $kind $selection_strategy" >&2
    return 1
  fi
  matrix_dir=$(matrix_dir_for_kind_load "$kind" "$load" "$shared_xml_selection_file")
  load_prebuilt_sampled_matrix "$matrix_dir" "$selection_strategy"
  selection_file="$SAMPLED_PARTS_FILE"
  matrix_file=$(cd "$(dirname "$SAMPLED_MATRIX_FILE")" && pwd)/$(basename "$SAMPLED_MATRIX_FILE")
  target_dir=$(target_root_dir_for_group "$kind" "$case_id" "$load" "$selection_strategy" "$run_group")
  sim_name="${test_name}-${selection_strategy}-${kind}-$(format_number "$PORT_RATE_GBPS")G-$(format_number "$load")pct-${case_id,,}"
  mkdir -p "$target_dir"
  printf '[run] group=%s scenario=%s kind=%s strategy=%s bm=%s case_id=%s load=%s%% target=%sGbps epochs=%s output=%s log=%s\n' \
    "$run_group" "$kind" "$kind" "$selection_strategy" "$bm" "$case_id" "$load" \
    "$(load_target_gbps "$load")" "${#SAMPLED_MATRIX_FILES[@]}" "$target_dir" "$target_dir/run.log"
  run_case "$BINARY_PATH" "$sim_name" "$target_dir" "$matrix_file" "$matrix_kind" "$bm" \
    "$trace_port_count" "$selection_file" "$selection_strategy" "$topology_yaml" "$kind" "$load" \
    "$case_id" "$themis_swap_out_alpha" "$themis_swap_in_alpha"
}

write_scenario_epoch_manifests() {
  local scenario_root="$1"
  local scenario="$2"
  local kind="$3"
  local selection_strategy="$4"
  local shared_selection_file="$5"
  local shared_xml_selection_file="$6"
  local selection_source="$7"
  local part_name
  local load

  mkdir -p "$scenario_root"
  cp "$shared_selection_file" "$scenario_root/selected-epochs.txt"
  cp "$shared_selection_file" "$scenario_root/selected-epochs-${selection_strategy}.txt"
  cp "$shared_xml_selection_file" "$scenario_root/selected-xml-files.txt"
  printf "%s\n" "$selection_strategy" > "$scenario_root/epoch-selection-strategy.txt"

  {
    echo "scenario=$scenario"
    echo "kind=$kind"
    echo "selection_strategy=$selection_strategy"
    echo "epoch_selection_source=$selection_source"
    echo "epoch_seed=$EPOCH_SEED"
    echo "epoch_selection_file=${EPOCH_SELECTION_FILE:-<none>}"
    echo "epoch_xml_paths=${EPOCH_XML_PATHS[*]:-<none>}"
    echo "epoch_sample_count=$EPOCH_SAMPLE_COUNT"
    echo "aggregate_epochs=$AGGREGATE_EPOCHS"
    echo "aggregate_epoch_count=$AGGREGATE_EPOCH_COUNT"
    echo "aggregate_method=sum_raw_demands_then_scale"
    echo "reduction_method=$REDUCTION_METHOD"
    echo "split_alpha=$SPLIT_ALPHA"
    echo "split_selection=$SPLIT_SELECTION"
    echo "split_method=$SPLIT_METHOD"
    echo "rng_seed=$RNG_SEED"
    echo "rng_run=$RNG_RUN"
    echo "matrix_mode=$MATRIX_MODE"
    echo "group_hash_mode=$GROUP_HASH_MODE"
    echo "group_hash_buckets=$GROUP_HASH_BUCKETS"
    echo "zipf_alpha=$ZIPF_ALPHA"
    echo "uniform_mix=$UNIFORM_MIX"
    echo "destination_uniform_mix=$DESTINATION_UNIFORM_MIX"
    echo "port_rate_gbps=$PORT_RATE_GBPS"
    echo "load_percentages=$LOADS"
    echo "bms=$TEST_BMS"
    echo "bm_profiles=$BM_PROFILES"
    if [[ "$ACTIVE_RUN_GROUP" == "themis-sweep" ]]; then
      echo "themis_sweep_cases=${THEMIS_SWEEP_CASE_IDS[*]}"
      echo "themis_fixed_out_o8_cases=$THEMIS_FIXED_OUT_O8_CASES"
      echo "themis_fixed_out_o4_cases=$THEMIS_FIXED_OUT_O4_CASES"
      echo "themis_fixed_out_o2_cases=$THEMIS_FIXED_OUT_O2_CASES"
      echo "themis_include_legacy=$THEMIS_INCLUDE_LEGACY"
      echo "themis_group_fixed_out_o8=${THEMIS_SWEEP_GROUP_CASES[fixed-out-o8]}"
      echo "themis_group_fixed_out_o4=${THEMIS_SWEEP_GROUP_CASES[fixed-out-o4]}"
      echo "themis_group_fixed_out_o2=${THEMIS_SWEEP_GROUP_CASES[fixed-out-o2]}"
    fi
    echo "epoch_count=$(grep -cve '^[[:space:]]*$' "$shared_selection_file")"
    echo "selected_epochs=$(tr '\n' ' ' < "$shared_selection_file" | sed 's/[[:space:]]*$//')"
    echo "selected_xml_files=$(tr '\n' ' ' < "$shared_xml_selection_file" | sed 's/[[:space:]]*$//')"
  } > "$scenario_root/selected-epochs-summary.txt"

  {
    printf "load\tepoch\tmatrix_file\n"
    for load in $LOADS; do
      while IFS= read -r part_name; do
        [[ -z "$part_name" ]] && continue
        printf "%s\t%s\t%s\n" \
          "$load" \
          "$part_name" \
          "$(matrix_dir_for_kind_load "$kind" "$load" "$shared_xml_selection_file")/$part_name"
      done < "$shared_selection_file"
    done
  } > "$scenario_root/selected-epochs-by-load.tsv"
}

declare -A PID_TO_CASE_LOG=()
declare -A PID_TO_CASE_PIPELINE_LOG=()
declare -A PID_TO_CASE_LABEL=()

drain_running_jobs() {
  local pid=""
  for pid in "${!PID_TO_CASE_LABEL[@]}"; do
    kill "$pid" 2>/dev/null || true
  done
}

trap 'drain_running_jobs' INT TERM

bm_csv_for_group() {
  local run_group="$1"
  local -a selected_bms=()
  case "$run_group" in
    comparison)
      selected_bms=("${comparison_bms[@]}")
      ;;
    ablation)
      selected_bms=("${ablation_bms[@]}")
      ;;
    themis-sweep)
      selected_bms=("${THEMIS_SWEEP_CASE_IDS[@]}")
      ;;
    *)
      echo "unsupported run group: $run_group" >&2
      return 1
      ;;
  esac
  local joined="${selected_bms[*]}"
  echo "${joined// /,}"
}

initialize_strategy_pipeline() {
  local kind="$1"
  local scenario="$2"
  local selection_strategy="$3"
  local run_group="$4"
  local sim_output_root="$5"
  local shared_selection_key
  local shared_selection_file
  local shared_xml_selection_file
  local shared_xml_selection_source
  local pipeline_log="$sim_output_root/pipeline.log"

  ACTIVE_RUN_GROUP="$run_group"
  case "$run_group" in
    comparison)
      TEST_BMS="${comparison_bms[*]}"
      ;;
    ablation)
      TEST_BMS="${ablation_bms[*]}"
      ;;
    themis-sweep)
      TEST_BMS="${THEMIS_SWEEP_CASE_IDS[*]}"
      ;;
  esac
  shared_selection_key=$(shared_epoch_selection_key "$kind" "$selection_strategy")
  shared_selection_file="${SHARED_EPOCH_SELECTION_FILES[$shared_selection_key]-}"
  shared_xml_selection_file="${SHARED_XML_SELECTION_FILES[$shared_selection_key]-}"
  shared_xml_selection_source="${SHARED_XML_SELECTION_SOURCES[$shared_selection_key]-}"
  if [[ -z "$shared_xml_selection_file" || -z "$shared_xml_selection_source" ]]; then
    echo "missing prepared shared XML selection for $kind $selection_strategy" >&2
    return 1
  fi
  if [[ -z "$shared_selection_file" ]]; then
    echo "missing prepared shared epoch selection for $kind $selection_strategy" >&2
    return 1
  fi

  mkdir -p "$sim_output_root"
  write_scenario_epoch_manifests \
    "$sim_output_root" \
    "$scenario" \
    "$kind" \
    "$selection_strategy" \
    "$shared_selection_file" \
    "$shared_xml_selection_file" \
    "$shared_xml_selection_source"
  {
    printf '[run] group=%s scenario=%s\n' "$run_group" "$scenario"
    printf '  function=run_one_case kind=%s strategy=%s\n' "$kind" "$selection_strategy"
    printf '  output=%s\n' "$sim_output_root"
    printf '  parallel=%s\n' "$PARALLEL"
    printf '[stage:scenario-pipeline] group=%s scenario=%s status=start log=%s\n' \
      "$run_group" "$scenario" "$pipeline_log"
  } > "$pipeline_log"
  printf '[stage:simulation] group=%s scenario=%s status=start runs=%s parallel=%s output=%s\n' \
    "$run_group" "$scenario" \
    "$(( $(wc -w <<< "$LOADS") * $(wc -w <<< "$TEST_BMS") ))" "$PARALLEL" "$sim_output_root" >> "$pipeline_log"
  if [[ "$run_group" == "themis-sweep" ]]; then
    {
      printf '[themis-sweep] cases=%s\n' "$TEST_BMS"
      printf '[themis-sweep] fixed-out-o8=%s\n' "${THEMIS_SWEEP_GROUP_CASES[fixed-out-o8]}"
      printf '[themis-sweep] fixed-out-o4=%s\n' "${THEMIS_SWEEP_GROUP_CASES[fixed-out-o4]}"
      printf '[themis-sweep] fixed-out-o2=%s\n' "${THEMIS_SWEEP_GROUP_CASES[fixed-out-o2]}"
    } >> "$pipeline_log"
  fi
}

launch_case_job() {
  local kind="$1"
  local load="$2"
  local input_dir="$3"
  local test_name="$4"
  local matrix_kind="$5"
  local trace_port_count="$6"
  local selection_strategy="$7"
  local topology_yaml="$8"
  local run_group="$9"
  local bm="${10}"
  local target_dir
  local case_log
  local label
  local pipeline_log

  target_dir=$(target_root_dir_for_group "$kind" "$bm" "$load" "$selection_strategy" "$run_group")
  case_log="$target_dir/run.log"
  label="$run_group/$kind/$selection_strategy/$bm/$(format_number "$load")pct"
  pipeline_log="$(strategy_results_root "$kind" "$selection_strategy" "$run_group")/pipeline.log"
  printf '[run] group=%s kind=%s strategy=%s bm=%s load=%s%% target=%sGbps output=%s log=%s\n' \
    "$run_group" "$kind" "$selection_strategy" "$bm" "$load" \
    "$(load_target_gbps "$load")" "$target_dir" "$case_log" >> "$pipeline_log"
  (
    set -euo pipefail
    run_one_case "$kind" "$load" "$input_dir" "$test_name" "$matrix_kind" "$trace_port_count" \
      "$selection_strategy" "$topology_yaml" "$run_group" "$bm"
  ) > "$case_log" 2>&1 &
  local pid=$!
  PID_TO_CASE_LOG["$pid"]="$case_log"
  PID_TO_CASE_PIPELINE_LOG["$pid"]="$pipeline_log"
  PID_TO_CASE_LABEL["$pid"]="$label"
}

wait_for_one_case() {
  local pid=""
  local status=0
  while true; do
    if wait -n -p pid; then
      status=0
    else
      status=$?
    fi
    if [[ -z "$pid" ]]; then
      echo "wait returned without a case child pid" >&2
      return "$status"
    fi
    if [[ -z "${PID_TO_CASE_LABEL[$pid]+x}" ]]; then
      continue
    fi
    break
  done

  local case_log="${PID_TO_CASE_LOG[$pid]}"
  local pipeline_log="${PID_TO_CASE_PIPELINE_LOG[$pid]}"
  local label="${PID_TO_CASE_LABEL[$pid]}"
  unset "PID_TO_CASE_LOG[$pid]"
  unset "PID_TO_CASE_PIPELINE_LOG[$pid]"
  unset "PID_TO_CASE_LABEL[$pid]"
  if [[ -f "$case_log" ]]; then
    cat "$case_log" >> "$pipeline_log"
  fi
  if [[ "$status" -ne 0 ]]; then
    printf '[fail] case=%s log=%s\n' "$label" "$case_log" >> "$pipeline_log"
    return "$status"
  fi
  printf '[done] case=%s log=%s\n' "$label" "$case_log" >> "$pipeline_log"
  return 0
}

run_kind_simulation() {
  local kind="$1"
  local input_dir="$2"
  local test_name="$3"
  local matrix_kind="$4"
  local trace_port_count="$5"
  local topology_yaml="$6"
  local scenario
  local selection_strategy
  local run_group
  local load
  local bm
  local sim_output_root
  local shared_selection_key
  local shared_selection_file
  local failed=0
  local pipeline_log
  local pid

  for selection_strategy in $EPOCH_SELECTION_STRATEGIES; do
    for run_group in "${run_groups[@]}"; do
      scenario=$(scenario_name_for_kind "$kind")
      sim_output_root=$(strategy_results_root "$kind" "$selection_strategy" "$run_group")
      initialize_strategy_pipeline "$kind" "$scenario" "$selection_strategy" "$run_group" "$sim_output_root"
      pipeline_log="$sim_output_root/pipeline.log"
      shared_selection_key=$(shared_epoch_selection_key "$kind" "$selection_strategy")
      shared_selection_file="${SHARED_EPOCH_SELECTION_FILES[$shared_selection_key]-}"
      if [[ -z "$shared_selection_file" ]]; then
        echo "missing prepared shared epoch selection for $kind $selection_strategy" >&2
        return 1
      fi

      for load in $LOADS; do
        prepare_case_output_dirs_for_group "$kind" "$load" "$shared_selection_file" "$selection_strategy" "$run_group"
        printf '[stage:simulation-load] group=%s scenario=%s status=start kind=%s strategy=%s load=%s%% parallel=%s\n' \
          "$run_group" "$scenario" "$kind" "$selection_strategy" "$load" "$PARALLEL" >> "$pipeline_log"
        while IFS= read -r bm; do
          [[ -n "$bm" ]] || continue
          launch_case_job "$kind" "$load" "$input_dir" "$test_name" "$matrix_kind" "$trace_port_count" \
            "$selection_strategy" "$topology_yaml" "$run_group" "$bm"
          while [[ "${#PID_TO_CASE_LABEL[@]}" -ge "$PARALLEL" ]]; do
            if ! wait_for_one_case; then
              failed=1
              break 3
            fi
          done
        done < <(selected_bms_for_group "$run_group")
        [[ "$failed" -eq 0 ]] || break 2
      done
      [[ "$failed" -eq 0 ]] || break 2
    done
    [[ "$failed" -eq 0 ]] || break
  done

  while [[ "${#PID_TO_CASE_LABEL[@]}" -gt 0 ]]; do
    if ! wait_for_one_case; then
      failed=1
      drain_running_jobs
    fi
  done
  if [[ "$failed" -ne 0 ]]; then
    return 1
  fi

  for selection_strategy in $EPOCH_SELECTION_STRATEGIES; do
    for run_group in "${run_groups[@]}"; do
      sim_output_root=$(strategy_results_root "$kind" "$selection_strategy" "$run_group")
      pipeline_log="$sim_output_root/pipeline.log"
      printf '[stage:simulation] group=%s scenario=%s status=done runs=%s output=%s\n' \
        "$run_group" "$scenario" \
        "$(( $(wc -w <<< "$LOADS") * $(wc -w <<< "$(selected_bms_for_group "$run_group")") ))" \
        "$sim_output_root" >> "$pipeline_log"
      printf '[stage:scenario-pipeline] group=%s scenario=%s status=done log=%s\n' \
        "$run_group" "$scenario" "$pipeline_log" >> "$pipeline_log"
    done
  done
}

run_data_stage() {
  local kind="$1"
  local selection_strategy="$2"
  local run_group="$3"
  local results_root
  local data_root
  local log_dir
  local log_file
  local started_at
  local bm_csv
  local -a cmd

  results_root=$(strategy_results_root "$kind" "$selection_strategy" "$run_group")
  data_root="$results_root/per-load-summary-data"
  log_dir="$results_root/summary-stage-logs"
  log_file="$log_dir/data-processing.log"
  bm_csv=$(bm_csv_for_group "$run_group")
  # This directory is owned by the data stage. Recreate it so a rerun with a
  # smaller load set cannot leak stale CSVs into the plotting stage.
  rm -rf -- "$data_root" "$log_dir"
  mkdir -p "$log_dir" "$data_root"
  cmd=(
    python3 "$REPO_ROOT/examples/hybrid-buffer/tools/process_traffic_matrix_summary_data.py"
    --results-root "$results_root"
    --output-dir "$data_root"
    --bm "$bm_csv"
    --parallel "$SUMMARY_PARALLEL"
  )
  started_at="$EPOCHREALTIME"
  {
    printf '[stage:summary-data] group=%s scenario=%s status=start output=%s workers=%s\n' \
      "$run_group" "$kind" "$data_root" "$SUMMARY_PARALLEL"
    printf '  %q' "${cmd[@]}"
    printf '\n'
  } > "$log_file"
  print_terminal_stage "summary-data" "$run_group" "start"
  if ! "${cmd[@]}" >> "$log_file" 2>&1; then
    printf '[stage:summary-data] group=%s scenario=%s status=failed elapsed_s=%s output=%s log=%s\n' \
      "$run_group" "$kind" "$(stage_elapsed_s "$started_at")" "$data_root" "$log_file" >> "$log_file"
    print_terminal_stage "summary-data" "$run_group" "failed" "$(stage_elapsed_s "$started_at")" >&2
    return 1
  fi
  printf '[stage:summary-data] group=%s scenario=%s status=done elapsed_s=%s output=%s log=%s\n' \
    "$run_group" "$kind" "$(stage_elapsed_s "$started_at")" "$data_root" "$log_file" >> "$log_file"
  print_terminal_stage "summary-data" "$run_group" "done" "$(stage_elapsed_s "$started_at")"
}

run_plot_stage() {
  local stage="$1"
  local kind="$2"
  local selection_strategy="$3"
  local run_group="$4"
  local results_root="$5"
  local data_root="$6"
  local per_load_output_dir="$7"
  local across_load_output_dir="$8"
  local log_file="$9"
  local bm_filter="${10:-}"
  local started_at
  local -a cmd

  mkdir -p "$(dirname "$log_file")" "$per_load_output_dir" "$across_load_output_dir"
  cmd=(
    python3 "$REPO_ROOT/examples/hybrid-buffer/tools/plot_traffic_matrix_summary_outputs.py"
    --stage "$stage"
    --data-root "$data_root"
    --per-load-output-dir "$per_load_output_dir"
    --across-load-output-dir "$across_load_output_dir"
    --parallel "$SUMMARY_PARALLEL"
  )
  if [[ -n "$bm_filter" ]]; then
    cmd+=(--bm "$bm_filter")
  fi
  started_at="$EPOCHREALTIME"
  {
    printf '[stage:summary-plot] group=%s scenario=%s kind=%s strategy=%s stage=%s status=start workers=%s\n' \
      "$run_group" "$kind" "$kind" "$selection_strategy" "$stage" "$SUMMARY_PARALLEL"
    printf '  %q' "${cmd[@]}"
    printf '\n'
  } > "$log_file"
  print_terminal_stage "$stage" "$run_group" "start"
  if "${cmd[@]}" >> "$log_file" 2>&1; then
    printf '[stage:summary-plot] group=%s scenario=%s kind=%s strategy=%s stage=%s status=done elapsed_s=%s log=%s\n' \
      "$run_group" "$kind" "$kind" "$selection_strategy" "$stage" \
      "$(stage_elapsed_s "$started_at")" "$log_file" >> "$log_file"
    print_terminal_stage "$stage" "$run_group" "done" "$(stage_elapsed_s "$started_at")"
    return 0
  fi
  printf '[stage:summary-plot] group=%s scenario=%s kind=%s strategy=%s stage=%s status=failed elapsed_s=%s log=%s\n' \
    "$run_group" "$kind" "$kind" "$selection_strategy" "$stage" \
    "$(stage_elapsed_s "$started_at")" "$log_file" >> "$log_file"
  print_terminal_stage "$stage" "$run_group" "failed" "$(stage_elapsed_s "$started_at")" >&2
  return 1
}

run_prepare_only_heatmaps() {
  local kind="$1"
  local input_dir="$2"
  local selection_strategy
  local run_group
  local key
  local shared_selection_file
  local shared_xml_selection_file
  local scenario_root

  [[ "$AUTO_HEATMAP" == "1" ]] || return 0
  for selection_strategy in $EPOCH_SELECTION_STRATEGIES; do
    for run_group in "${run_groups[@]}"; do
      key=$(shared_epoch_selection_key "$kind" "$selection_strategy")
      shared_selection_file="${SHARED_EPOCH_SELECTION_FILES[$key]-}"
      shared_xml_selection_file="${SHARED_XML_SELECTION_FILES[$key]-}"
      scenario_root=$(strategy_results_root "$kind" "$selection_strategy" "$run_group")
      ACTIVE_RUN_GROUP="$run_group"
      plot_scenario_traffic_matrix_heatmaps "$input_dir" "$kind" "$scenario_root" \
        "$shared_selection_file" "$shared_xml_selection_file" \
        >> "$scenario_root/pipeline.log" 2>&1
    done
  done
}

run_kind_data_and_plots() {
  local kind="$1"
  local selection_strategy
  local run_group
  local results_root
  local data_root
  local per_load_output_dir
  local across_load_output_dir
  local ablation_groups_output_dir
  local stacked_area_output_dir
  local log_dir
  local stage
  local sweep_group
  local -a plot_stages=()
  local -a plot_kinds=()
  local -a plot_strategies=()
  local -a plot_groups=()
  local -a plot_roots=()
  local -a plot_data_roots=()
  local -a plot_per_load=()
  local -a plot_across_load=()
  local -a plot_logs=()
  local -a plot_bm_filters=()
  local -a plot_pids=()
  local failed=0
  local index

  if [[ "$PREPARE_ONLY" == "1" ]]; then
    return 0
  fi
  if [[ "$AUTO_SUMMARY" != "1" && "$AUTO_FLOW_SIZE_CDF" != "1" && "$AUTO_HEATMAP" != "1" ]]; then
    return 0
  fi

  for selection_strategy in $EPOCH_SELECTION_STRATEGIES; do
    for run_group in "${run_groups[@]}"; do
      run_data_stage "$kind" "$selection_strategy" "$run_group" || return 1
    done
  done

  for selection_strategy in $EPOCH_SELECTION_STRATEGIES; do
    for run_group in "${run_groups[@]}"; do
      results_root=$(strategy_results_root "$kind" "$selection_strategy" "$run_group")
      data_root="$results_root/per-load-summary-data"
      per_load_output_dir="$results_root/per-load-summary-plot"
      across_load_output_dir="$results_root/across-load-summary-plot"
      ablation_groups_output_dir="$results_root/ablation-groups"
      stacked_area_output_dir="$results_root/stacked-area"
      log_dir="$results_root/summary-stage-logs"
      # Plot outputs are stage-owned as well; remove obsolete load/metric
      # files before concurrent plot workers create the current run's set.
      rm -rf -- "$per_load_output_dir" "$across_load_output_dir"
      if [[ "$ABLATION_GROUPS" == "1" && "$run_group" == "ablation" ]]; then
        rm -rf -- "$ablation_groups_output_dir"
      fi
      if [[ "$ABLATION_STACKED_AREA" == "1" && "$run_group" == "ablation" ]]; then
        rm -rf -- "$stacked_area_output_dir"
      fi
      mkdir -p "$per_load_output_dir" "$across_load_output_dir"
      if [[ "$AUTO_SUMMARY" == "1" ]]; then
        plot_stages+=(drop-rate-by-bm)
        plot_kinds+=("$kind")
        plot_strategies+=("$selection_strategy")
        plot_groups+=("$run_group")
        plot_roots+=("$results_root")
        plot_data_roots+=("$data_root")
        plot_per_load+=("$per_load_output_dir")
        plot_across_load+=("$across_load_output_dir")
        plot_logs+=("$log_dir/plot-drop-rate-by-bm.log")
        # No filter means the output tool discovers exactly the BMs written by
        # this run's data stage, including every Themis sweep case and legacy
        # themis once for the global per-load comparison.
        plot_bm_filters+=("")
      fi
      if [[ "$AUTO_FLOW_SIZE_CDF" == "1" ]]; then
        plot_stages+=(flow-size-cdf)
        plot_kinds+=("$kind")
        plot_strategies+=("$selection_strategy")
        plot_groups+=("$run_group")
        plot_roots+=("$results_root")
        plot_data_roots+=("$data_root")
        plot_per_load+=("$per_load_output_dir")
        plot_across_load+=("$across_load_output_dir")
        plot_logs+=("$log_dir/plot-flow-size-cdf.log")
        plot_bm_filters+=("")
      fi
      if [[ "$AUTO_HEATMAP" == "1" ]]; then
        plot_stages+=(heatmap)
        plot_kinds+=("$kind")
        plot_strategies+=("$selection_strategy")
        plot_groups+=("$run_group")
        plot_roots+=("$results_root")
        plot_data_roots+=("$data_root")
        plot_per_load+=("$per_load_output_dir")
        plot_across_load+=("$across_load_output_dir")
        plot_logs+=("$log_dir/plot-heatmap.log")
        plot_bm_filters+=("")
      fi
      if [[ "$AUTO_SUMMARY" == "1" ]]; then
        if [[ "$run_group" == "themis-sweep" ]]; then
          for sweep_group in "${THEMIS_SWEEP_GROUP_NAMES[@]}"; do
            plot_stages+=(across-load)
            plot_kinds+=("$kind")
            plot_strategies+=("$selection_strategy")
            plot_groups+=("$run_group")
            plot_roots+=("$results_root")
            plot_data_roots+=("$data_root")
            plot_per_load+=("$per_load_output_dir")
            plot_across_load+=("$across_load_output_dir/$sweep_group")
            plot_logs+=("$log_dir/plot-across-load-$sweep_group.log")
            plot_bm_filters+=("${THEMIS_SWEEP_GROUP_CASES[$sweep_group]},themis")
          done
        else
          plot_stages+=(across-load)
          plot_kinds+=("$kind")
          plot_strategies+=("$selection_strategy")
          plot_groups+=("$run_group")
          plot_roots+=("$results_root")
          plot_data_roots+=("$data_root")
          plot_per_load+=("$per_load_output_dir")
          plot_across_load+=("$across_load_output_dir")
          plot_logs+=("$log_dir/plot-across-load.log")
          plot_bm_filters+=("")
        fi
      fi
      if [[ "$ABLATION_GROUPS" == "1" && "$run_group" == "ablation" ]]; then
        plot_stages+=(ablation-groups)
        plot_kinds+=("$kind")
        plot_strategies+=("$selection_strategy")
        plot_groups+=("$run_group")
        plot_roots+=("$results_root")
        plot_data_roots+=("$data_root")
        plot_per_load+=("$per_load_output_dir")
        plot_across_load+=("$across_load_output_dir")
        plot_logs+=("$log_dir/plot-ablation-groups.log")
        plot_bm_filters+=("")
      fi
      if [[ "$ABLATION_STACKED_AREA" == "1" && "$run_group" == "ablation" ]]; then
        plot_stages+=(ablation-stacked-area)
        plot_kinds+=("$kind")
        plot_strategies+=("$selection_strategy")
        plot_groups+=("$run_group")
        plot_roots+=("$results_root")
        plot_data_roots+=("$data_root")
        plot_per_load+=("$per_load_output_dir")
        plot_across_load+=("$across_load_output_dir")
        plot_logs+=("$log_dir/plot-ablation-stacked-area.log")
        plot_bm_filters+=("")
      fi
    done
  done

  # Launch every selected plot substage before waiting so stage-level execution is unbounded.
  for index in "${!plot_stages[@]}"; do
    stage="${plot_stages[$index]}"
    (
      run_plot_stage "$stage" "${plot_kinds[$index]}" "${plot_strategies[$index]}" \
        "${plot_groups[$index]}" "${plot_roots[$index]}" "${plot_data_roots[$index]}" \
        "${plot_per_load[$index]}" "${plot_across_load[$index]}" "${plot_logs[$index]}" \
        "${plot_bm_filters[$index]}"
    ) &
    plot_pids+=("$!")
  done
  for index in "${!plot_pids[@]}"; do
    if ! wait "${plot_pids[$index]}"; then
      failed=1
    fi
  done
  [[ "$failed" -eq 0 ]]
}

record_prepare_only_simulation() {
  local kind="$1"
  local scenario
  local selection_strategy
  local run_group
  local load
  local sim_output_root
  local pipeline_log
  local key
  local shared_xml_selection_file
  local matrix_dir

  for selection_strategy in $EPOCH_SELECTION_STRATEGIES; do
    for run_group in "${run_groups[@]}"; do
      scenario=$(scenario_name_for_kind "$kind")
      sim_output_root=$(strategy_results_root "$kind" "$selection_strategy" "$run_group")
      initialize_strategy_pipeline "$kind" "$scenario" "$selection_strategy" "$run_group" "$sim_output_root"
      pipeline_log="$sim_output_root/pipeline.log"
      key=$(shared_epoch_selection_key "$kind" "$selection_strategy")
      shared_xml_selection_file="${SHARED_XML_SELECTION_FILES[$key]-}"
      for load in $LOADS; do
        matrix_dir=$(matrix_dir_for_kind_load "$kind" "$load" "$shared_xml_selection_file")
        load_prebuilt_sampled_matrix "$matrix_dir" "$selection_strategy" >> "$pipeline_log" 2>&1
        resolve_flow_start_parameters "$matrix_dir/sampled-matrix.txt" "$load"
        printf '[flow-start] requested_mode=%s resolved_mode=%s load=%s%% matrix_duration_us=%s %s=%s\n' \
          "$FLOW_START_MODE" "$RESOLVED_FLOW_START_MODE" "$load" \
          "$RESOLVED_MATRIX_DURATION_US" "$(flow_start_value_label "$RESOLVED_FLOW_START_MODE")" \
          "$RESOLVED_FLOW_START_VALUE_US" >> "$pipeline_log"
        printf '[stage:simulation-load] group=%s scenario=%s status=start kind=%s strategy=%s load=%s%% prepared=1\n' \
          "$run_group" "$scenario" "$kind" "$selection_strategy" "$load" >> "$pipeline_log"
        printf '[stage:simulation-load] group=%s scenario=%s status=done kind=%s strategy=%s load=%s%% prepared=1\n' \
          "$run_group" "$scenario" "$kind" "$selection_strategy" "$load" >> "$pipeline_log"
      done
      printf '[stage:simulation] group=%s scenario=%s status=done runs=0 prepared=1 output=%s\n' \
        "$run_group" "$scenario" "$sim_output_root" >> "$pipeline_log"
      printf '[stage:scenario-pipeline] group=%s scenario=%s status=done log=%s\n' \
        "$run_group" "$scenario" "$pipeline_log" >> "$pipeline_log"
    done
  done
}

write_run_configuration() {
  local log_file="$1"

  {
    echo "[configuration]"
    echo "test=$TEST_NAME"
    echo "brain_topology=$BRAIN_TOPOLOGY_YAML"
    echo "geant22_topology=$GEANT22_TOPOLOGY_YAML"
    echo "germany17_topology=$GERMANY17_TOPOLOGY_YAML"
    echo "germany50_topology=$GERMANY50_TOPOLOGY_YAML"
    echo "kind=$KIND"
    echo "run_mode=$RUN_MODE"
    echo "comparison_bm=$COMPARISON_BMS"
    echo "ablation_bm=$ABLATION_BMS"
    echo "themis_fixed_out_o8_cases=$THEMIS_FIXED_OUT_O8_CASES"
    echo "themis_fixed_out_o4_cases=$THEMIS_FIXED_OUT_O4_CASES"
    echo "themis_fixed_out_o2_cases=$THEMIS_FIXED_OUT_O2_CASES"
    echo "themis_include_legacy=$THEMIS_INCLUDE_LEGACY"
    echo "themis_sweep_cases=${THEMIS_SWEEP_CASE_IDS[*]}"
    echo "themis_group_fixed_out_o8=${THEMIS_SWEEP_GROUP_CASES[fixed-out-o8]}"
    echo "themis_group_fixed_out_o4=${THEMIS_SWEEP_GROUP_CASES[fixed-out-o4]}"
    echo "themis_group_fixed_out_o2=${THEMIS_SWEEP_GROUP_CASES[fixed-out-o2]}"
    echo "bm_profiles=$BM_PROFILES"
    echo "result_base=$RESULT_BASE"
    echo "run_root=$RUN_ROOT"
    echo "output_dir=${OUTPUT_DIR:-<derived>}"
    echo "flow_start_mean_us=$FLOW_START_MEAN_US"
    echo "matrix_base=$MATRIX_BASE"
    echo "port_count=$PORT_COUNT"
    echo "flow_start_mode=$FLOW_START_MODE"
    echo "port_rate_gbps=$PORT_RATE_GBPS"
    echo "load_percentages=$LOADS"
    echo "epoch_duration_us=$EPOCH_DURATION_US"
    echo "aggregate_epochs=$AGGREGATE_EPOCHS"
    echo "aggregate_epoch_count=$AGGREGATE_EPOCH_COUNT"
    echo "epoch_sample_count=$EPOCH_SAMPLE_COUNT"
    echo "epoch_seed=$EPOCH_SEED"
    echo "epoch_selection_file=${EPOCH_SELECTION_FILE:-<none>}"
    echo "epoch_xml_paths=${EPOCH_XML_PATHS[*]:-<none>}"
    echo "rng_seed=$RNG_SEED"
    echo "rng_run=$RNG_RUN"
    echo "shared_epoch_reference_load=$(first_configured_load)"
    echo "shared_epoch_selection_strategy=$(first_configured_epoch_selection_strategy)"
    echo "epoch_selection_strategies=$EPOCH_SELECTION_STRATEGIES"
    echo "matrix_mode=$MATRIX_MODE"
    echo "group_hash_mode=$GROUP_HASH_MODE"
    echo "group_hash_buckets=$GROUP_HASH_BUCKETS"
    echo "zipf_alpha=$ZIPF_ALPHA"
    echo "reduction_method=$REDUCTION_METHOD"
    echo "split_alpha=$SPLIT_ALPHA"
    echo "split_selection=$SPLIT_SELECTION"
    echo "split_method=$SPLIT_METHOD"
    echo "uniform_mix=$UNIFORM_MIX"
    echo "destination_uniform_mix=$DESTINATION_UNIFORM_MIX"
    echo "host_queue_mb=$HOST_QUEUE_MB"
    echo "drain_guard_us=$DRAIN_GUARD_US"
    echo "trace_port_count=$TRACE_PORT_COUNT"
    echo "prepare_only=$PREPARE_ONLY"
    echo "auto_summary=$AUTO_SUMMARY"
    echo "ablation_groups=$ABLATION_GROUPS"
    echo "ablation_stacked_area=$ABLATION_STACKED_AREA"
    echo "auto_flow_size_cdf=$AUTO_FLOW_SIZE_CDF"
    echo "auto_heatmap=$AUTO_HEATMAP"
    echo "parallel_scenario_pipelines=$PARALLEL"
    echo "matrix_prepare_parallel=$MATRIX_PREPARE_PARALLEL"
    echo "summary_parallel=$SUMMARY_PARALLEL"
  } > "$log_file"
}

ACTIVE_FOREGROUND_STAGE=""
ACTIVE_FOREGROUND_GROUP=""
ACTIVE_FOREGROUND_SCENARIO=""
ACTIVE_FOREGROUND_LOG=""

report_unfinished_foreground_stage() {
  local status=$?

  if [[ "$status" -ne 0 && -n "$ACTIVE_FOREGROUND_STAGE" ]]; then
    printf '[stage:%s] group=%s scenario=%s status=failed log=%s\n' \
      "$ACTIVE_FOREGROUND_STAGE" "$ACTIVE_FOREGROUND_GROUP" \
      "$ACTIVE_FOREGROUND_SCENARIO" "$ACTIVE_FOREGROUND_LOG" >> "$ACTIVE_FOREGROUND_LOG"
    print_terminal_stage "$ACTIVE_FOREGROUND_STAGE" \
      "$ACTIVE_FOREGROUND_GROUP" "failed" >&2
  fi
  return "$status"
}

trap report_unfinished_foreground_stage EXIT

pipeline_started_at="$EPOCHREALTIME"
print_experiment_info

declare -a scenario_roots=()
declare -A seen_scenario_roots=()
for selection_strategy in $EPOCH_SELECTION_STRATEGIES; do
  for kind in "${kinds_to_run[@]}"; do
    scenario_root=$(scenario_results_root "$kind" "$selection_strategy")
    if [[ -n "${seen_scenario_roots[$scenario_root]+x}" ]]; then
      continue
    fi
    seen_scenario_roots["$scenario_root"]=1
    scenario_roots+=("$scenario_root")
    mkdir -p "$scenario_root"
    write_run_configuration "$scenario_root/matrix-preparation.log"
  done
done

if [[ "$PREPARE_ONLY" == "0" ]]; then
  declare -a build_log_paths=()
  for scenario_root in "${scenario_roots[@]}"; do
    build_log_paths+=("$scenario_root/build.log")
  done

  build_log="${build_log_paths[0]}"
  build_started_at="$EPOCHREALTIME"
  printf '[stage:build] status=start\n'
  if (cd "$REPO_ROOT" && ./ns3 build "$TEST_NAME") >"$build_log" 2>&1; then
    build_status=done
  else
    build_status=failed
  fi

  for index in "${!build_log_paths[@]}"; do
    scenario_build_log="${build_log_paths[$index]}"
    if [[ "$scenario_build_log" != "$build_log" ]]; then
      cp "$build_log" "$scenario_build_log"
    fi
  done

  if [[ "$build_status" == "failed" ]]; then
    printf '[stage:build] status=failed elapsed_s=%s\n' \
      "$(stage_elapsed_s "$build_started_at")" >&2
    exit 1
  fi
  printf '[stage:build] status=done elapsed_s=%s\n' \
    "$(stage_elapsed_s "$build_started_at")"
  BINARY_PATH="$(resolve_binary "$TEST_NAME")"
fi

if [[ -n "$OUTPUT_DIR" ]]; then
  if [[ ${#run_groups[@]} -ne 1 ]]; then
    echo "--output-dir cannot be used with --run-mode all" >&2
    exit 1
  fi
  case "${run_groups[0]}" in
    comparison)
      output_bms="$COMPARISON_BMS"
      ;;
    ablation)
      output_bms="$ABLATION_BMS"
      ;;
    themis-sweep)
      echo "--output-dir cannot be used with --run-mode themis-sweep; use --run-root" >&2
      exit 1
      ;;
  esac
  if [[ "${#kinds_to_run[@]}" -ne 1 || "$(wc -w <<< "$output_bms")" -ne 1 ||
        "$(wc -w <<< "$LOADS")" -ne 1 ||
        "$(wc -w <<< "$EPOCH_SELECTION_STRATEGIES")" -ne 1 ]]; then
    echo "--output-dir requires one --kind, one mode-specific BM, one --loads value, and one --epoch-selection-strategy" >&2
    exit 1
  fi
fi

shared_epoch_selection_strategy=$(first_configured_epoch_selection_strategy)
for kind in "${kinds_to_run[@]}"; do
  input_dir=$(input_dir_for_kind "$kind")
  topology_yaml=$(topology_yaml_for_kind "$kind")
  scenario_root=$(scenario_results_root "$kind" "$shared_epoch_selection_strategy")
  scenario_label="$kind/$(feature_name_for_strategy "$shared_epoch_selection_strategy")"
  preparation_log="$scenario_root/matrix-preparation.log"
  if [[ "$PORT_COUNT" != "0" ]] && (( PORT_COUNT < 2 )); then
    echo "--port-count must be at least 2 or 0" >&2
    exit 1
  fi

  if [[ -z "$EPOCH_SELECTION_FILE" && ! -d "$input_dir" ]]; then
    echo "missing SNDlib input dir for $kind: $input_dir" >&2
    exit 1
  fi
  if [[ ! -f "$topology_yaml" ]]; then
    echo "missing topology YAML for $kind: $topology_yaml" >&2
    exit 1
  fi

  # The kind loop is the top-level barrier: no work for the next kind starts
  # until this kind has completed preparation, simulation, data, and plotting.
  printf '[stage:matrix-preparation] group=shared scenario=%s status=start log=%s\n' \
    "$scenario_label" "$preparation_log" >> "$preparation_log"
  kind_preparation_started_at="$EPOCHREALTIME"
  print_terminal_stage "matrix-preparation" "shared" "start"
  ACTIVE_FOREGROUND_STAGE="matrix-preparation"
  ACTIVE_FOREGROUND_GROUP="shared"
  ACTIVE_FOREGROUND_SCENARIO="$scenario_label"
  ACTIVE_FOREGROUND_LOG="$preparation_log"
  prepare_shared_epoch_selection "$kind" "$input_dir" "$shared_epoch_selection_strategy" \
    >> "$preparation_log" 2>&1
  ACTIVE_FOREGROUND_STAGE=""
  ACTIVE_FOREGROUND_GROUP=""
  ACTIVE_FOREGROUND_SCENARIO=""
  ACTIVE_FOREGROUND_LOG=""
  kind_preparation_elapsed=$(stage_elapsed_s "$kind_preparation_started_at")
  printf '[stage:matrix-preparation] group=shared scenario=%s status=done elapsed_s=%s log=%s\n' \
    "$scenario_label" "$kind_preparation_elapsed" "$preparation_log" >> "$preparation_log"
  print_terminal_stage "matrix-preparation" "shared" "done" "$kind_preparation_elapsed"

  input_test_name=$(test_name_for_kind "$kind")
  input_matrix_kind=$(matrix_kind_arg_for_kind "$kind")
  input_trace_port_count=$(trace_port_count_for_kind "$kind")
  if [[ "$PREPARE_ONLY" == "1" ]]; then
    record_prepare_only_simulation "$kind"
    run_prepare_only_heatmaps "$kind" "$input_dir"
  else
    kind_simulation_started_at="$EPOCHREALTIME"
    print_terminal_stage "simulation" "$kind" "start"
    if ! run_kind_simulation "$kind" "$input_dir" "$input_test_name" "$input_matrix_kind" \
      "$input_trace_port_count" "$topology_yaml"; then
      print_terminal_stage "simulation" "$kind" "failed" "$(stage_elapsed_s "$kind_simulation_started_at")" >&2
      print_terminal_stage "all-pipelines" "$RUN_MODE" "failed" \
        "$(stage_elapsed_s "$pipeline_started_at")" >&2
      exit 1
    fi
    print_terminal_stage "simulation" "$kind" "done" "$(stage_elapsed_s "$kind_simulation_started_at")"
    if [[ "$AUTO_SUMMARY" == "1" || "$AUTO_FLOW_SIZE_CDF" == "1" || "$AUTO_HEATMAP" == "1" ]]; then
      kind_summary_started_at="$EPOCHREALTIME"
      print_terminal_stage "summary" "$kind" "start"
      if ! run_kind_data_and_plots "$kind"; then
        print_terminal_stage "summary" "$kind" "failed" \
          "$(stage_elapsed_s "$kind_summary_started_at")" >&2
        print_terminal_stage "all-pipelines" "$RUN_MODE" "failed" \
          "$(stage_elapsed_s "$pipeline_started_at")" >&2
        exit 1
      fi
      print_terminal_stage "summary" "$kind" "done" \
        "$(stage_elapsed_s "$kind_summary_started_at")"
    fi
  fi
done

print_terminal_stage "all-pipelines" "$RUN_MODE" "done" \
  "$(stage_elapsed_s "$pipeline_started_at")"
