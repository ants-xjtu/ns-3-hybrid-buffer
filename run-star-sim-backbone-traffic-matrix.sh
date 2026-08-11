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
COMPARISON_BMS="dt bbm occamy pushout themis"
ABLATION_BMS="dt dt-spill dt-bandwidth-aware dt-proactive bbm bbm-reactive bbm-pushout bbm-bandwidth-agnostic"
RUN_MODE="comparison"
ACTIVE_RUN_GROUP=""
TEST_BMS=""
BM_PROFILES="dt-sram=dt-2,dt=dt-2,bbm=dt-2,bbm-reactive=dt-2,bbm-pushout=dt-2,bbm-bandwidth-agnostic=dt-2,bbm-no-bandwidth=dt-2,occamy=dt-8,pushout=dt-2,dt-spill=dt-2,dt-bandwidth-aware=dt-2,dt-proactive=dt-2,themis=dt-2"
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
MATRIX_MODE="oversubscribed_dst"
ZIPF_ALPHA="0.8"
UNIFORM_MIX="0.0"
DESTINATION_UNIFORM_MIX="0.0"
MTU="1000"
OVERRIDE_MTU="0"
PKT_SIZE="972"
LINK_DELAY_US="1"
OVERRIDE_LINK_DELAY="0"
MEASURE_WINDOW_US="1"
TRACE_PORT_COUNT="auto"
ENABLE_TRACING="1"
PREPARE_ONLY="0"
MATRICES_PREBUILT="0"
AUTO_SUMMARY="0"
PARALLEL="2"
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
  --run-mode MODE           comparison, ablation, or all. Default: $RUN_MODE
  --comparison-bm "BM..."    BMs for the normal comparison run. Default: "$COMPARISON_BMS"
  --ablation-bm "BM..."      BMs for the DT/BBM ablation run. Default: "$ABLATION_BMS"
  --bm-profiles "MAP"       Per-BM traffic class profile map: bm=dt-8|dt-4|dt-2.
                            Default: "$BM_PROFILES"
  --loads "PERCENT..."      Space-separated target load percentages. Actual per-port bandwidth is port-rate-gbps × load / 100. Default: "$LOADS"
  --result-base DIR         Root for per-scenario outputs. Default: $RESULT_BASE
  --run-root DIR            Root for per-scenario simulation outputs. Default: $RUN_ROOT
  --output-dir DIR          Exact output dir for a single kind/load/bm run. Default: derived from --run-root
  --matrix-base DIR         Matrix cache root. Default: $MATRIX_BASE
  --port-rate-gbps RATE     Matrix port rate. Default: $PORT_RATE_GBPS
  --port-count N            Target logical-port count. Smaller values aggregate nodes with communication-aware balancing; larger values split hot nodes. 0 keeps all original ports. Default: $PORT_COUNT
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
  --matrix-mode MODE        feasible, oversubscribed_dst, balanced_incast, demand_weighted, demand_fitted, or zipf_incast. Default: $MATRIX_MODE
  --zipf-alpha A           Zipf alpha for zipf_incast. Default: $ZIPF_ALPHA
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
  --auto-summary            Generate scenario traffic-matrix heatmaps and hotspot plots, plus overall summary plots after successful runs.
  --parallel N              Concurrent scenario pipelines per run group. In all mode both groups
                            use this limit concurrently. Default: $PARALLEL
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
    --matrix-mode)
      MATRIX_MODE="$2"
      shift 2
      ;;
    --zipf-alpha)
      ZIPF_ALPHA="$2"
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
    --parallel)
      PARALLEL="$2"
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
  all)
    run_groups=(comparison ablation)
    ;;
  *)
    echo "--run-mode must be comparison, ablation, or all" >&2
    exit 1
    ;;
esac

case "$KIND" in
  all|brain|geant22|germany17|germany50) ;;
  *)
    echo "unsupported --kind: $KIND" >&2
    exit 1
    ;;
esac

validate_bm() {
  case "$1" in
    dt-sram|dt|bbm|bbm-reactive|bbm-pushout|bbm-bandwidth-agnostic|bbm-no-bandwidth|occamy|pushout|dt-spill|dt-bandwidth-aware|dt-proactive|themis) ;;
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

if [[ "$AUTO_SUMMARY" == "1" && -n "$OUTPUT_DIR" ]]; then
  echo "--auto-summary cannot be used with --output-dir" >&2
  exit 1
fi

if ! [[ "$PARALLEL" =~ ^[0-9]+$ ]] || [[ "$PARALLEL" -lt 1 ]]; then
  echo "--parallel must be a positive integer" >&2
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

if ! awk -v rate="$PORT_RATE_GBPS" 'BEGIN { exit !(rate > 0) }'; then
  echo "--port-rate-gbps must be positive" >&2
  exit 1
fi

for load in $LOADS; do
  if ! awk -v percent="$load" 'BEGIN { exit !(percent > 0 && percent <= 100) }'; then
    echo "--loads values must be percentages in (0, 100]: $load" >&2
    exit 1
  fi
done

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

load_ratio() {
  awk -v percent="$1" 'BEGIN { printf "%.12g", percent / 100.0 }'
}

load_target_gbps() {
  awk -v rate="$PORT_RATE_GBPS" -v percent="$1" 'BEGIN { printf "%.12g", rate * percent / 100.0 }'
}

rate_load_dir_name() {
  printf '%sG-%s%%\n' "$(format_number "$PORT_RATE_GBPS")" "$(format_number "$1")"
}

matrix_variant_dir_name() {
  local variant
  if [[ "$MATRIX_MODE" == "zipf_incast" ]]; then
    variant="zipf-a$(format_number "$ZIPF_ALPHA")"
  elif [[ "$MATRIX_MODE" == "demand_weighted" ]]; then
    variant="demand-weighted-m$(format_number "$UNIFORM_MIX")"
  elif [[ "$MATRIX_MODE" == "demand_fitted" ]]; then
    variant="demand-fitted-m$(format_number "$UNIFORM_MIX")-d$(format_number "$DESTINATION_UNIFORM_MIX")"
  else
    variant="$MATRIX_MODE"
  fi
  printf "%s%s\n" "$variant" "$(epoch_aggregation_suffix)"
}

matrix_variant_suffix() {
  if [[ "$MATRIX_MODE" == "zipf_incast" ]]; then
    printf '%s\n' "-zipf-a$(format_number "$ZIPF_ALPHA")"
  elif [[ "$MATRIX_MODE" == "demand_weighted" ]]; then
    printf '%s\n' "-m$(format_number "$UNIFORM_MIX")"
  elif [[ "$MATRIX_MODE" == "demand_fitted" ]]; then
    printf '%s\n' "-m$(format_number "$UNIFORM_MIX")-d$(format_number "$DESTINATION_UNIFORM_MIX")"
  fi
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
port_rate_gbps=$PORT_RATE_GBPS
epoch_duration_us=$EPOCH_DURATION_US
epochs_per_output=$EPOCHS_PER_OUTPUT
matrix_mode=$MATRIX_MODE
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
  local original_port_count
  original_port_count=$(original_port_count_for_kind "$kind")
  if [[ "$PORT_COUNT" != "0" && "$PORT_COUNT" -lt "$original_port_count" ]]; then
    [[ -f "$matrix_dir/aggregated-port-map.csv" ]] || return 1
    [[ -f "$matrix_dir/aggregation-summary.csv" ]] || return 1
    [[ -f "$matrix_dir/aggregation-internal-traffic.csv" ]] || return 1
  elif [[ "$PORT_COUNT" -gt "$original_port_count" ]]; then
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

strategy_results_root() {
  local kind="$1"
  local selection_strategy="$2"
  local scenario_name

  scenario_name="$(scenario_name_for_kind "$kind")"
  echo "$RUN_ROOT/$scenario_name/$(feature_name_for_strategy "$selection_strategy")/$ACTIVE_RUN_GROUP"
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
  local simulation_port_count="$PORT_COUNT"
  if (( $(prefix_isolated_port_count_for_kind "$kind") > 0 )); then
    simulation_port_count=0
  fi
  local bm_profile="${BM_PROFILE[$bm]}"
  local default_traffic_class

  default_traffic_class=$(traffic_class_for_bm_profile "$bm_profile")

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
    echo "epoch_seed=$EPOCH_SEED"
    echo "epoch_selection_file=${EPOCH_SELECTION_FILE:-<none>}"
    echo "epoch_xml_paths=${EPOCH_XML_PATHS[*]:-<none>}"
    echo "epoch_sample_count=$EPOCH_SAMPLE_COUNT"
    echo "aggregate_epochs=$AGGREGATE_EPOCHS"
    echo "aggregate_epoch_count=$AGGREGATE_EPOCH_COUNT"
    echo "aggregate_method=sum_raw_demands_then_scale"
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
    "--MatrixKind=$matrix_kind"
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
  "${cmd[@]}"

  local flow_monitor="$target_dir/flow-monitor/flow-monitor-${sim_name}.xml"
  if [[ ! -s "$flow_monitor" ]]; then
    echo "missing or empty flow monitor output: $flow_monitor" >&2
    echo "FAILED" > "$target_dir/case.status"
    return 1
  fi
  if ! grep -q "<Flow " "$flow_monitor"; then
    echo "flow monitor has no flow records: $flow_monitor" >&2
    echo "FAILED" > "$target_dir/case.status"
    return 1
  fi

  if [[ "$ENABLE_TRACING" == "1" ]]; then
    local tm_stats="$target_dir/tm-stats-${sim_name}.csv"
    if [[ ! -f "$tm_stats" || "$(wc -l < "$tm_stats")" -le 1 ]]; then
      echo "trace csv files contain no data rows in $target_dir" >&2
      echo "FAILED" > "$target_dir/case.status"
      return 1
    fi
  fi

  echo "OK" > "$target_dir/case.status"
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

prepare_matrix_files() {
  local kind="$1"
  local load="$2"
  local input_dir="$3"
  local target_load
  local input_file_list="$4"
  target_load=$(load_ratio "$load")
  local matrix_dir="$MATRIX_BASE/$kind/$(matrix_variant_dir_name)/$(rate_load_dir_name "$load")"
  local work_dir="$matrix_dir/convert-work"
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

  python3 "$REPO_ROOT/examples/hybrid-buffer/tools/convert-sndlib-xml-to-backbone-matrix.py" \
    --input-dir "$input_dir" \
    --input-file-list "$input_file_list" \
    --host-node-id-regex "$(host_node_id_regex_for_kind "$kind")" \
    --prefix-isolated-port-count "$(prefix_isolated_port_count_for_kind "$kind")" \
    --target-port-count "$PORT_COUNT" \
    --output-dir "$work_dir" \
    --epochs-per-output "$EPOCHS_PER_OUTPUT" \
    --mode "$MATRIX_MODE" \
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
        "$matrix_dir/aggregated-port-map.csv" \
        "$matrix_dir/aggregation-summary.csv" \
        "$matrix_dir/aggregation-internal-traffic.csv" \
        "$matrix_dir/cache-config.txt"
  mv "$work_dir"/epoch-*.txt "$matrix_dir"/
  mv "$work_dir/incast-eval.log" "$matrix_dir/incast-eval.log"
  if [[ -f "$work_dir/prefix-isolated-port-map.csv" ]]; then
    mv "$work_dir/prefix-isolated-port-map.csv" "$matrix_dir/prefix-isolated-port-map.csv"
  fi
  if [[ -f "$work_dir/expanded-port-map.csv" ]]; then
    mv "$work_dir/expanded-port-map.csv" "$matrix_dir/expanded-port-map.csv"
  fi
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
  local reference_load
  local load
  local matrix_dir=""
  local key
  local input_file_list

  select_xml_files "$kind" "$input_dir"
  input_file_list="$SELECTED_XML_FILE_LIST"
  key=$(shared_epoch_selection_key "$kind" "$selection_strategy")
  SHARED_XML_SELECTION_FILES["$key"]="$input_file_list"
  SHARED_XML_SELECTION_SOURCES["$key"]="$SELECTED_XML_SELECTION_SOURCE"
  reference_load=$(first_configured_load)
  echo "converting the shared XML selection for $kind using load=$reference_load"
  for load in $LOADS; do
    prepare_matrix_files "$kind" "$load" "$input_dir" "$input_file_list"
    if [[ "$load" == "$reference_load" ]]; then
      matrix_dir="$PREPARED_MATRIX_DIR"
    fi
  done

  if [[ -z "$matrix_dir" ]]; then
    echo "failed to locate reference matrix dir for $kind load=$reference_load" >&2
    exit 1
  fi

  sample_epoch_files "$matrix_dir" "$selection_strategy"
  SHARED_EPOCH_SELECTION_FILES["$key"]="$SAMPLED_PARTS_FILE"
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
  if (( $(prefix_isolated_port_count_for_kind "$kind") > 0 )); then
    echo "skipping raw-vs-converted heatmaps for prefix-isolated brain matrices"
    return 0
  fi

  for load in $LOADS; do
    matrix_dir="$MATRIX_BASE/$kind/$(matrix_variant_dir_name)/$(rate_load_dir_name "$load")"
    output_dir="$scenario_root/traffic-matrix-heat-map/$(rate_load_dir_name "$load")"
    python3 "$REPO_ROOT/examples/hybrid-buffer/tools/plot_traffic_matrix_heatmaps.py" \
      --input-dir "$input_dir" \
      --input-file-list "$input_file_list" \
      --host-node-id-regex "$(host_node_id_regex_for_kind "$kind")" \
      --matrix-dir "$matrix_dir" \
      --selection-file "$selection_file" \
      --output-dir "$output_dir" \
      --mode "$MATRIX_MODE" \
      --epochs-per-output "$EPOCHS_PER_OUTPUT"
    python3 "$REPO_ROOT/examples/hybrid-buffer/tools/plot_traffic_matrix_hotspot_distribution.py" \
      --matrix-dir "$matrix_dir" \
      --selection-file "$selection_file" \
      --output-dir "$output_dir" \
      --mode "$MATRIX_MODE"
  done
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

prebuild_all_sampled_matrices() {
  local selection_strategy
  local kind
  local input_dir
  local load
  local shared_selection_key
  local shared_selection_file
  local shared_xml_selection_file
  local matrix_dir

  for selection_strategy in $EPOCH_SELECTION_STRATEGIES; do
    for kind in "${kinds_to_run[@]}"; do
      input_dir=$(input_dir_for_kind "$kind")
      shared_selection_key=$(shared_epoch_selection_key "$kind" "$selection_strategy")
      shared_selection_file="${SHARED_EPOCH_SELECTION_FILES[$shared_selection_key]-}"
      shared_xml_selection_file="${SHARED_XML_SELECTION_FILES[$shared_selection_key]-}"
      if [[ -z "$shared_selection_file" || -z "$shared_xml_selection_file" ]]; then
        echo "missing shared matrix selection for $kind $selection_strategy" >&2
        exit 1
      fi

      for load in $LOADS; do
        prepare_matrix_files "$kind" "$load" "$input_dir" "$shared_xml_selection_file"
        matrix_dir="$PREPARED_MATRIX_DIR"
        use_shared_epoch_selection "$matrix_dir" "$selection_strategy" "$shared_selection_file"
        build_sampled_matrix "$matrix_dir"
      done
    done
  done
}

target_root_dir() {
  local kind="$1"
  local bm="$2"
  local load="$3"
  local selection_strategy="$4"

  if [[ -n "$OUTPUT_DIR" ]]; then
    echo "$OUTPUT_DIR"
  else
    echo "$(strategy_results_root "$kind" "$selection_strategy")/${bm,,}/$(rate_load_dir_name "$load")"
  fi
}

prepare_group_output_dirs() {
  local kind="$1"
  local load="$2"
  local selection_file="$3"
  local selection_strategy="$4"
  local target_root
  local bm


  for bm in $TEST_BMS; do
    target_root=$(target_root_dir "$kind" "$bm" "$load" "$selection_strategy")
    rm -rf "$target_root"
    mkdir -p "$target_root"
    cp "$selection_file" "$target_root/selected-epochs.txt"
    cp "$selection_file" "$target_root/selected-epochs-${selection_strategy}.txt"
    printf "%s\n" "$selection_strategy" > "$target_root/epoch-selection-strategy.txt"
  done
}


run_sampled_matrix_for_group() {
  local kind="$1"
  local load="$2"
  local test_name="$3"
  local matrix_kind="$4"
  local trace_port_count="$5"
  local matrix_file="$6"
  local selection_file="$7"
  local selection_strategy="$8"
  local topology_yaml="$9"
  local target_dir
  local bm
  local pids=()
  local pids_bm=()
  local pids_target=()
  local failed=0
  local index
  local sim_name
  local epoch_count="${#SAMPLED_MATRIX_FILES[@]}"

  for bm in $TEST_BMS; do
    target_dir=$(target_root_dir "$kind" "$bm" "$load" "$selection_strategy")
    sim_name="${test_name}-${selection_strategy}-${kind}-$(format_number "$PORT_RATE_GBPS")G-$(format_number "$load")pct-${bm,,}"
    mkdir -p "$target_dir"
    echo "started strategy=$selection_strategy kind=$kind load=${load}% target=$(load_target_gbps "$load")Gbps epochs=$epoch_count bm=${bm^^} output=$target_dir log=$target_dir/run.log"
    (
      run_case "$BINARY_PATH" "$sim_name" "$target_dir" "$matrix_file" "$matrix_kind" "$bm" "$trace_port_count" "$selection_file" "$selection_strategy" "$topology_yaml" "$kind"
      echo "saved results to $target_dir"
    ) > "$target_dir/run.log" 2>&1 &
    pids+=("$!")
    pids_bm+=("$bm")
    pids_target+=("$target_dir")
  done

  for index in "${!pids[@]}"; do
    if ! wait "${pids[$index]}"; then
      echo "failed strategy=$selection_strategy $kind bm=${pids_bm[$index]^^} load=${load}%. Check ${pids_target[$index]}/run.log" >&2
      failed=1
    fi
  done

  return "$failed"
}

run_kind_load_group() {
  local kind="$1"
  local load="$2"
  local input_dir="$3"
  local test_name="$4"
  local matrix_kind="$5"
  local trace_port_count="$6"
  local selection_strategy="$7"
  local topology_yaml="$8"
  local matrix_dir
  local selection_file
  local matrix_file
  local shared_selection_file
  local shared_selection_key
  local shared_xml_selection_file

  shared_selection_key=$(shared_epoch_selection_key "$kind" "$selection_strategy")
  shared_xml_selection_file="${SHARED_XML_SELECTION_FILES[$shared_selection_key]-}"
  if [[ -z "$shared_xml_selection_file" ]]; then
    echo "missing prepared shared XML selection for $kind $selection_strategy" >&2
    exit 1
  fi
  prepare_matrix_files "$kind" "$load" "$input_dir" "$shared_xml_selection_file"
  matrix_dir="$PREPARED_MATRIX_DIR"
  shared_selection_file="${SHARED_EPOCH_SELECTION_FILES[$shared_selection_key]-}"
  if [[ -z "$shared_selection_file" ]]; then
    echo "missing prepared shared epoch selection for $kind $selection_strategy" >&2
    exit 1
  fi
  if [[ "$PREPARE_ONLY" == "1" ]]; then
    use_shared_epoch_selection "$matrix_dir" "$selection_strategy" "$shared_selection_file"
    return 0
  fi

  if [[ "$MATRICES_PREBUILT" == "1" ]]; then
    load_prebuilt_sampled_matrix "$matrix_dir" "$selection_strategy"
  else
    use_shared_epoch_selection "$matrix_dir" "$selection_strategy" "$shared_selection_file"
    build_sampled_matrix "$matrix_dir"
  fi

  selection_file="$SAMPLED_PARTS_FILE"
  matrix_file=$(cd "$(dirname "$SAMPLED_MATRIX_FILE")" && pwd)/$(basename "$SAMPLED_MATRIX_FILE")
  prepare_group_output_dirs "$kind" "$load" "$selection_file" "$selection_strategy"

  echo "------------------------------------------"
  echo "running strategy=$selection_strategy kind=$kind load=${load}% target=$(load_target_gbps "$load")Gbps epochs=${#SAMPLED_MATRIX_FILES[@]}"
  echo "  algorithms: $TEST_BMS"
  echo "  matrix file: $matrix_file"
  echo "  selected epochs: $(tr '\n' ' ' < "$selection_file" | sed 's/[[:space:]]*$//')"
  echo "------------------------------------------"

  if ! run_sampled_matrix_for_group \
    "$kind" \
    "$load" \
    "$test_name" \
    "$matrix_kind" \
    "$trace_port_count" \
    "$matrix_file" \
    "$selection_file" \
    "$selection_strategy" \
    "$topology_yaml"; then
    return 1
  fi
}

declare -A PID_TO_SCENARIO=()
declare -A PID_TO_LOG=()

drain_running_jobs() {
  local pid=""
  for pid in "${!PID_TO_SCENARIO[@]}"; do
    kill "$pid" 2>/dev/null || true
  done
}

trap 'drain_running_jobs' INT TERM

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
    echo "rng_seed=$RNG_SEED"
    echo "rng_run=$RNG_RUN"
    echo "matrix_mode=$MATRIX_MODE"
    echo "zipf_alpha=$ZIPF_ALPHA"
    echo "uniform_mix=$UNIFORM_MIX"
    echo "destination_uniform_mix=$DESTINATION_UNIFORM_MIX"
    echo "port_rate_gbps=$PORT_RATE_GBPS"
    echo "load_percentages=$LOADS"
    echo "bms=$TEST_BMS"
    echo "bm_profiles=$BM_PROFILES"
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
          "$MATRIX_BASE/$kind/$(matrix_variant_dir_name)/$(rate_load_dir_name "$load")/$part_name"
      done < "$shared_selection_file"
    done
  } > "$scenario_root/selected-epochs-by-load.tsv"
}

run_strategy_pipeline() {
  local scenario="$1"
  local kind="$2"
  local input_dir="$3"
  local test_name="$4"
  local matrix_kind="$5"
  local trace_port_count="$6"
  local selection_strategy="$7"
  local topology_yaml="$8"
  local sim_output_root="$9"
  local load
  local shared_selection_key
  local shared_selection_file
  local shared_xml_selection_file
  local shared_xml_selection_source
  local pids=()
  local pids_load=()
  local failed=0
  local index

  echo "------------------------------------------"
  echo "scenario: $scenario"
  echo "kind: $kind"
  echo "selection strategy: $selection_strategy"
  echo "matrix mode: $MATRIX_MODE"
  echo "port rate gbps: $PORT_RATE_GBPS"
  echo "load percentages: $LOADS"
  echo "bms: $TEST_BMS"
  echo "output root: $sim_output_root"
  echo "load parallelism: all configured loads"
  echo "------------------------------------------"

  mkdir -p "$sim_output_root"
  shared_selection_key=$(shared_epoch_selection_key "$kind" "$selection_strategy")
  shared_selection_file="${SHARED_EPOCH_SELECTION_FILES[$shared_selection_key]-}"
  shared_xml_selection_file="${SHARED_XML_SELECTION_FILES[$shared_selection_key]-}"
  shared_xml_selection_source="${SHARED_XML_SELECTION_SOURCES[$shared_selection_key]-}"
  if [[ -z "$shared_xml_selection_file" || -z "$shared_xml_selection_source" ]]; then
    echo "missing prepared shared XML selection for $kind $selection_strategy" >&2
    exit 1
  fi
  if [[ -z "$shared_selection_file" ]]; then
    echo "missing prepared shared epoch selection for $kind $selection_strategy" >&2
    exit 1
  fi
  write_scenario_epoch_manifests \
    "$sim_output_root" \
    "$scenario" \
    "$kind" \
    "$selection_strategy" \
    "$shared_selection_file" \
    "$shared_xml_selection_file" \
    "$shared_xml_selection_source"
  if [[ "$AUTO_SUMMARY" == "1" ]]; then
    plot_scenario_traffic_matrix_heatmaps "$input_dir" "$kind" "$sim_output_root" "$shared_selection_file" "$shared_xml_selection_file"
  fi

  for load in $LOADS; do
    (
      run_kind_load_group "$kind" "$load" "$input_dir" "$test_name" "$matrix_kind" "$trace_port_count" "$selection_strategy" "$topology_yaml" "$kind"
    ) &
    pids+=("$!")
    pids_load+=("$load")
    echo "started load group scenario=$scenario kind=$kind strategy=$selection_strategy load=${load}% target=$(load_target_gbps "$load")Gbps pid=$!"
  done

  for index in "${!pids[@]}"; do
    if wait "${pids[$index]}"; then
      echo "done load group scenario=$scenario kind=$kind strategy=$selection_strategy load=${pids_load[$index]}%"
    else
      echo "failed load group scenario=$scenario kind=$kind strategy=$selection_strategy load=${pids_load[$index]}%" >&2
      failed=1
    fi
  done

  return "$failed"
}

run_pipeline() {
  local scenario="$1"
  local kind="$2"
  local input_dir="$3"
  local test_name="$4"
  local matrix_kind="$5"
  local trace_port_count="$6"
  local selection_strategy="$7"
  local topology_yaml="$8"
  local log_file="$9"
  local sim_output_root="${10}"

  printf '[run] %s\n' "$scenario"
  printf '  output: %s\n' "$sim_output_root"
  printf '  log: %s\n' "$log_file"

  mkdir -p "$sim_output_root"
  (
    set -euo pipefail
    run_strategy_pipeline "$scenario" "$kind" "$input_dir" "$test_name" "$matrix_kind" "$trace_port_count" "$selection_strategy" "$topology_yaml" "$sim_output_root"
  ) >"$log_file" 2>&1 &

  local pid=$!
  PID_TO_SCENARIO["$pid"]="$scenario"
  PID_TO_LOG["$pid"]="$log_file"
}

wait_for_one() {
  local pid=""
  local status=0

  while true; do
    if wait -n -p pid; then
      status=0
    else
      status=$?
    fi

    if [[ -z "$pid" ]]; then
      echo "wait returned without a child pid" >&2
      return "$status"
    fi

    if [[ -z "${PID_TO_SCENARIO[$pid]+x}" ]]; then
      continue
    fi

    break
  done

  local scenario="${PID_TO_SCENARIO[$pid]}"
  local log_file="${PID_TO_LOG[$pid]}"
  unset "PID_TO_SCENARIO[$pid]"
  unset "PID_TO_LOG[$pid]"

  if [[ "$status" -eq 0 ]]; then
    printf '[done] %s\n' "$scenario"
    return 0
  fi

  printf '[fail] %s\n' "$scenario" >&2
  printf '  log: %s\n' "$log_file" >&2
  drain_running_jobs
  return "$status"
}

run_summary() {
  local kind
  local selection_strategy
  local results_root
  local summary_dir
  local flow_size_cdf_dir
  local bm_csv="${TEST_BMS// /,}"
  local seen_run_roots=()
  local already_seen

  for selection_strategy in $EPOCH_SELECTION_STRATEGIES; do
    for kind in "${kinds_to_run[@]}"; do
      results_root="$(strategy_results_root "$kind" "$selection_strategy")"
      already_seen=0
      for seen_root in "${seen_run_roots[@]}"; do
        if [[ "$seen_root" == "$results_root" ]]; then
          already_seen=1
          break
        fi
      done
      if [[ "$already_seen" -eq 1 ]]; then
        continue
      fi
      seen_run_roots+=("$results_root")
      summary_dir="$results_root/summary"
      flow_size_cdf_dir="$results_root/flow-size-cdf"

      echo "------------------------------------------"
      echo "generating summary"
      echo "  strategy: $selection_strategy"
      echo "  results root: $results_root"
      echo "  summary dir: $summary_dir"
      echo "------------------------------------------"

      python3 "$REPO_ROOT/examples/hybrid-buffer/tools/plot_traffic_matrix_summary.py" \
        --results-root "$results_root" \
        --output-dir "$summary_dir" \
        --bm "$bm_csv" \
        --log-level INFO
      python3 "$REPO_ROOT/examples/hybrid-buffer/tools/plot_traffic_matrix_flow_size_cdf.py" \
        --results-root "$results_root" \
        --output-dir "$flow_size_cdf_dir" \
        --log-level INFO
    done
  done
}

echo "------------------------------------------"
echo "configuration:"
echo "  test: $TEST_NAME"
echo "  brain topology: $BRAIN_TOPOLOGY_YAML"
echo "  geant22 topology: $GEANT22_TOPOLOGY_YAML"
echo "  germany17 topology: $GERMANY17_TOPOLOGY_YAML"
echo "  germany50 topology: $GERMANY50_TOPOLOGY_YAML"
echo "  kind: $KIND"
echo "  run mode: $RUN_MODE"
echo "  comparison bm: $COMPARISON_BMS"
echo "  ablation bm: $ABLATION_BMS"
echo "  bm profiles: $BM_PROFILES"
echo "  result base: $RESULT_BASE"
echo "  run root: $RUN_ROOT"
echo "  output dir: ${OUTPUT_DIR:-<derived>}"
echo "  matrix base: $MATRIX_BASE"
echo "  port count: $PORT_COUNT (0 keeps all original ports)"
echo "  port rate gbps: $PORT_RATE_GBPS"
echo "  load percentages: $LOADS"
echo "  epoch duration us: $EPOCH_DURATION_US"
echo "  aggregate epochs: $AGGREGATE_EPOCHS"
echo "  aggregate epoch count: $AGGREGATE_EPOCH_COUNT"
if [[ "$AGGREGATE_EPOCHS" == "1" ]]; then
  echo "  aggregate method: sum raw demands, then rescale at the original epoch duration"
fi
echo "  epoch sample count: $EPOCH_SAMPLE_COUNT (final matrix epoch samples)"
if [[ "$AGGREGATE_EPOCHS" == "1" && -z "$EPOCH_SELECTION_FILE" && "${#EPOCH_XML_PATHS[@]}" -eq 0 ]]; then
  echo "  random XML epochs selected: $((EPOCH_SAMPLE_COUNT * AGGREGATE_EPOCH_COUNT))"
fi
echo "  epoch seed: $EPOCH_SEED"
echo "  epoch selection file: ${EPOCH_SELECTION_FILE:-<none>}"
echo "  epoch xml paths: ${EPOCH_XML_PATHS[*]:-<none>}"
echo "  ns-3 rng seed: $RNG_SEED"
echo "  ns-3 rng run: $RNG_RUN"
echo "  shared epoch reference load: $(first_configured_load)"
echo "  shared epoch selection strategy: $(first_configured_epoch_selection_strategy)"
echo "  epoch selection strategies: $EPOCH_SELECTION_STRATEGIES"
echo "  zipf alpha: $ZIPF_ALPHA"
echo "  uniform mix: $UNIFORM_MIX"
echo "  destination uniform mix: $DESTINATION_UNIFORM_MIX"
echo "  host queue mb: $HOST_QUEUE_MB"
echo "  drain guard us: $DRAIN_GUARD_US"
echo "  trace port count: $TRACE_PORT_COUNT"
echo "  prepare only: $PREPARE_ONLY"
echo "  auto summary: $AUTO_SUMMARY"
echo "  parallel scenario pipelines: $PARALLEL"
echo "  parallel loads per scenario: all configured loads"
echo "------------------------------------------"

if [[ "$PREPARE_ONLY" == "0" ]]; then
  (cd "$REPO_ROOT" && ./ns3 build "$TEST_NAME")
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

  prepare_shared_epoch_selection "$kind" "$input_dir" "$shared_epoch_selection_strategy"
done

scenario_count_per_group=$(( ${#kinds_to_run[@]} * $(wc -w <<< "$EPOCH_SELECTION_STRATEGIES") ))
case_count_per_bm=$(( scenario_count_per_group * $(wc -w <<< "$LOADS") ))
total_scenario_count=$(( scenario_count_per_group * ${#run_groups[@]} ))
total_run_count=0
for selected_group in "${run_groups[@]}"; do
  case "$selected_group" in
    comparison)
      selected_bm_count=${#comparison_bms[@]}
      ;;
    ablation)
      selected_bm_count=${#ablation_bms[@]}
      ;;
  esac
  total_run_count=$((total_run_count + case_count_per_bm * selected_bm_count))
done

run_mode_group() {
  local run_group="$1"
  local failed=0
  local scenario_count=0
  local run_count

  ACTIVE_RUN_GROUP="$run_group"
  case "$run_group" in
    comparison)
      TEST_BMS="${comparison_bms[*]}"
      ;;
    ablation)
      TEST_BMS="${ablation_bms[*]}"
      ;;
  esac

  run_count=$(( ${#kinds_to_run[@]} * $(wc -w <<< "$EPOCH_SELECTION_STRATEGIES") ))
  run_count=$(( run_count * $(wc -w <<< "$LOADS") ))
  run_count=$(( run_count * $(wc -w <<< "$TEST_BMS") ))

  echo "------------------------------------------"
  echo "run group: $ACTIVE_RUN_GROUP"
  echo "bms: $TEST_BMS"
  echo "result group: $ACTIVE_RUN_GROUP (under each scenario directory)"
  echo "------------------------------------------"

  for selection_strategy in $EPOCH_SELECTION_STRATEGIES; do
    for kind in "${kinds_to_run[@]}"; do
      input_dir=$(input_dir_for_kind "$kind")
      test_name=$(test_name_for_kind "$kind")
      matrix_kind=$(matrix_kind_arg_for_kind "$kind")
      trace_port_count=$(trace_port_count_for_kind "$kind")
      topology_yaml=$(topology_yaml_for_kind "$kind")
      scenario=$(scenario_name_for_kind "$kind")
      sim_output_root=$(strategy_results_root "$kind" "$selection_strategy")
      log_file="$sim_output_root/pipeline.log"

      if [[ -z "$EPOCH_SELECTION_FILE" && ! -d "$input_dir" ]]; then
        echo "missing SNDlib input dir for $kind: $input_dir" >&2
        return 1
      fi
      if [[ ! -f "$topology_yaml" ]]; then
        echo "missing topology YAML for $kind: $topology_yaml" >&2
        return 1
      fi

      run_pipeline "$ACTIVE_RUN_GROUP/$scenario" "$kind" "$input_dir" "$test_name" "$matrix_kind" "$trace_port_count" "$selection_strategy" "$topology_yaml" "$log_file" "$sim_output_root"
      scenario_count=$((scenario_count + 1))

      while [[ ${#PID_TO_SCENARIO[@]} -ge $PARALLEL ]]; do
        if ! wait_for_one; then
          failed=1
          break 2
        fi
      done
    done
  done

  while [[ ${#PID_TO_SCENARIO[@]} -gt 0 ]]; do
    if ! wait_for_one; then
      failed=1
    fi
  done

  if [[ "$failed" -ne 0 ]]; then
    echo "one or more $ACTIVE_RUN_GROUP background runs failed" >&2
    return 1
  fi

  if [[ "$PREPARE_ONLY" == "1" ]]; then
    printf '[summary:%s] prepared %d scenario pipeline(s), %d requested matrix-backed case(s)\n' "$ACTIVE_RUN_GROUP" "$scenario_count" "$run_count"
    return 0
  fi

  printf '[summary:%s] launched %d scenario pipeline(s), %d requested ns-3 run(s)\n' "$ACTIVE_RUN_GROUP" "$scenario_count" "$run_count"
  if [[ "$AUTO_SUMMARY" == "1" ]]; then
    run_summary
  else
    echo "automatic $ACTIVE_RUN_GROUP summary generation is disabled"
  fi
}

if [[ "$RUN_MODE" == "all" && "$PREPARE_ONLY" == "0" ]]; then
  echo "prebuilding sampled matrices before concurrent comparison/ablation execution"
  prebuild_all_sampled_matrices
  MATRICES_PREBUILT="1"

  group_pids=()
  group_names=()
  for run_group in "${run_groups[@]}"; do
    (
      run_mode_group "$run_group"
    ) &
    group_pids+=("$!")
    group_names+=("$run_group")
  done

  group_failed=0
  for index in "${!group_pids[@]}"; do
    if ! wait "${group_pids[$index]}"; then
      echo "${group_names[$index]} run group failed" >&2
      group_failed=1
    fi
  done
  if [[ "$group_failed" -ne 0 ]]; then
    exit 1
  fi
else
  for run_group in "${run_groups[@]}"; do
    run_mode_group "$run_group"
  done
fi

if [[ "$PREPARE_ONLY" == "1" ]]; then
  printf '[summary] prepared %d grouped scenario pipeline(s), %d requested matrix-backed case(s)\n' "$total_scenario_count" "$total_run_count"
  echo "prepare-only requested; no simulations launched"
else
  printf '[summary] completed %d grouped scenario pipeline(s), %d requested ns-3 run(s)\n' "$total_scenario_count" "$total_run_count"
fi
