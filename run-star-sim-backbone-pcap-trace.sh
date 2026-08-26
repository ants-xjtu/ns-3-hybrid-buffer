#!/usr/bin/env bash

set -euo pipefail
shopt -s nullglob

REPO_ROOT=$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)
PIPELINE_SCRIPT="$REPO_ROOT/examples/hybrid-buffer/tools/run_pcap_trace_pipeline.py"
TRACE_SCRIPT="$REPO_ROOT/examples/hybrid-buffer/tools/batch_sample_single_node_backbone_segments.py"
DEFAULT_INPUT=""
RESULT_BASE="$REPO_ROOT/results/star-sim-backbone/pcap-trace"
TRACE_ROOT="$REPO_ROOT/examples/hybrid-buffer/star-sim-backbone-tests/traces"
RUN_ROOT="$RESULT_BASE"
BINARY_DIR="$REPO_ROOT/build/examples/hybrid-buffer"
PROGRAM="star-sim-backbone-trace"
TOPOLOGY_SRAM256MB="$REPO_ROOT/examples/hybrid-buffer/star-sim-backbone-tests/scenarios/topologyBackboneStar32PortSram256MB.yaml"
TOPOLOGY_SRAM32MB_DRAM8GB="$REPO_ROOT/examples/hybrid-buffer/star-sim-backbone-tests/scenarios/topologyBackboneStar32PortSram32MBDram8GB.yaml"
INPUT="$DEFAULT_INPUT"
CAPACITIES="sram32MB-dram8GB"
PROFILES="default"
COMPARISON_BMS="dt bbm occamy pushout themis themis-portwise"
PACKET_INPUT=""
TRAFFIC_MODE="destination-only"
DESTINATION_KEY="ip"
ECMP_WIDTH="8"
HASH_TIME_SLICE_US="0"
ABLATION_BMS="dt dt-spill dt-bandwidth-aware dt-proactive bbm bbm-reactive bbm-pushout bbm-bandwidth-agnostic"
RUN_MODE="comparison"
# The labels below are result-directory labels. Each is mapped by the Python
# pipeline to bm=themis-portwise plus explicit swap-out/swap-in alphas.
THEMIS_SWEEP_BMS="pw-o8-i1 pw-o8-i0p5 pw-o8-i0p25 pw-o8-i0p125 pw-o4-i1 pw-o4-i0p5 pw-o4-i0p25 pw-o4-i0p125 pw-o2-i1 pw-o2-i0p5 pw-o2-i0p25 pw-o2-i0p125 themis"
THEMIS_SWEEP_GROUPS="fixed-out-o8 fixed-out-o4 fixed-out-o2"
BM_PROFILES="dt-sram=dt-2,dt=dt-2,bbm=dt-2,bbm-reactive=dt-2,bbm-pushout=dt-2,bbm-bandwidth-agnostic=dt-2,bbm-no-bandwidth=dt-2,occamy=dt-8,pushout=dt-2,dt-spill=dt-2,dt-bandwidth-aware=dt-2,dt-proactive=dt-2,themis=dt-2,themis-portwise=dt-2"
LINK_GBPS="100"
START_LOAD_PERCENT="20"
END_LOAD_PERCENT="90"
STEP_LOAD_PERCENT="10"
NUM_SEGMENTS="64"
SEGMENTS_PER_TRACE="1"
SEGMENT_US="1000"
INPUT_BIN_US="10"
SCALE_WINDOW_US="1000"
MIN_TOTAL_BYTES="1"
SEED="11"
FLOW_START_MODE="random"
FLOW_START_MEAN_US="auto"
PARALLEL="35"
SUMMARY_PARALLEL="2"
PORT_COUNT="64"
LINK_DELAY_US="1"
MTU="1024"
PKT_SIZE="996"
HOST_QUEUE_MB="64"
DRAIN_GUARD_US="10000"
ENABLE_TRACING="1"
POSTPROCESS="${POSTPROCESS:-0}"
AUTO_SUMMARY="0"
ABLATION_GROUPS="0"
ABLATION_STACKED_AREA="0"
AUTO_FLOW_SIZE_CDF="0"
AUTO_HEATMAP="0"
AGGREGATE="0"
PROGRESS="0"
SKIP_GENERATE="1"
DRY_RUN="0"

usage() {
  cat <<EOF
usage: $0 [options]

Generate pcap-trace traces once, then run all selected backbone scenario variants by reusing
examples/hybrid-buffer/tools/run_pcap_trace_pipeline.py underneath.

Options:
  --input FILE              Wide backbone CSV input. Only used when --skip-generate=0.
  --result-base DIR         Base root; destination subdirectory is appended to each config directory. Default: $RESULT_BASE
  --trace-root DIR          Base for <link-feature>/<variant>/<load%> traces. Default: $TRACE_ROOT
  --run-root DIR            Simulation base root; destination is appended to each config directory. Default: $RESULT_BASE
  --binary-dir DIR          Directory containing built scenario binaries. Default: $BINARY_DIR
  --capacities "LIST"       Space-separated scenarios: sram256MB sram32MB-dram8GB. Default: "$CAPACITIES"
  --packet-input FILE       Time-sorted packet CSV containing sip/dip for source-destination mode.
  --traffic-mode MODE       destination-only or source-destination. Default: $TRAFFIC_MODE
  --destination-key KEY     ip, prefix, pure-ecmp, or prefix-ecmp. Default: $DESTINATION_KEY
  --ecmp-width N            Candidate ports for prefix-ecmp. Default: $ECMP_WIDTH
  --hash-time-slice-us N     Hash time-slice duration in microseconds; 0 disables it. Default: $HASH_TIME_SLICE_US
  --profiles "LIST"         Space-separated profiles: default 8qos dt-8 dt-4 dt-2. Default: "$PROFILES"
  --run-mode MODE           comparison, ablation, themis-sweep, or all. Default: $RUN_MODE
                            themis-sweep runs fixed-out-o8/o4/o2 groups with in values
                            1/0.5/0.25/0.125 (12 unique pairs plus legacy themis).
  --comparison-bm "LIST"    BMs for the normal comparison run. Default: "$COMPARISON_BMS"
  --ablation-bm "LIST"      BMs for the DT/BBM ablation run. Default: "$ABLATION_BMS"
  --bm-profiles "MAP"       Per-BM default profile map used by --profiles default.
                            Default: "$BM_PROFILES"
  --link-gbps N             Fixed link rate in Gbps. Default: $LINK_GBPS
  --start-load-percent N    Inclusive start offered load percentage. Default: $START_LOAD_PERCENT
  --end-load-percent N      Inclusive end offered load percentage. Default: $END_LOAD_PERCENT
  --step-load-percent N     Offered load percentage step. Default: $STEP_LOAD_PERCENT
  --num-segments N          Number of trace files / ports. Default: $NUM_SEGMENTS
  --segments-per-trace N    Number of sampled segments concatenated per trace. Default: $SEGMENTS_PER_TRACE
  --segment-us N            Single segment duration in microseconds. Default: $SEGMENT_US
  --input-bin-us N          Input bin size in microseconds. Default: $INPUT_BIN_US
  --scale-window-us N       Scaling window in microseconds. Default: $SCALE_WINDOW_US
  --min-total-bytes N       Minimum bytes per sampled segment. Default: $MIN_TOTAL_BYTES
  --seed N                  Sampling seed. Default: $SEED
  --flow-start-mode MODE    Flow start offset mode: random, load-aware, load-aware-incast, or zero.
                            load-aware passes total trace duration times the idle fraction as the
                            total idle budget; load-aware-incast samples one bounded exponential
                            offset per destination in the safe completion window using a fixed
                            95% completion target and gives every flow to one dst the same start.
                            Default: $FLOW_START_MODE
  --flow-start-mean-us US   Random-mode exponential offset mean or load-aware total idle budget in microseconds, or auto. In load-aware-incast the simulator computes the bounded safe-window mean and receives 0. Default: $FLOW_START_MEAN_US
  --parallel N              Maximum concurrent runs in comparison/ablation mode. In all mode,
                            every BM x load task is started concurrently. Default: $PARALLEL
  --summary-parallel N      Workers for summary data and for each concurrent plot substage.
                            Default: $SUMMARY_PARALLEL
  --port-count N            Number of star ports / hosts. Default: $PORT_COUNT
  --link-delay-us N         One-way link delay. Default: $LINK_DELAY_US
  --mtu BYTES               Link MTU. Default: $MTU
  --pkt-size BYTES          UDP payload size. Default: $PKT_SIZE
  --host-queue-mb MB        Sender host queue size. Default: $HOST_QUEUE_MB
  --drain-guard-us N        Extra drain time after the last event. Default: $DRAIN_GUARD_US
  --topology-sram256mb FILE           Topology YAML for pure 256MB SRAM scenario. Default: $TOPOLOGY_SRAM256MB
  --topology-sram32mb-dram8gb FILE  Topology YAML for 32MB SRAM + 8GB DRAM scenario. Default: $TOPOLOGY_SRAM32MB_DRAM8GB
  --enable-tracing 0|1      Enable scenario tracing and postprocess. Default: $ENABLE_TRACING
  --postprocess 0|1         Split traces and render per-run plots. Default: $POSTPROCESS
  --auto-summary             Automatically render summary plots after simulations complete.
  --ablation-groups          Add controlled 2^3 ablation-group plots to the summary output.
  --ablation-stacked-area    Add incremental stacked-area ablation plots to the summary output.
  --auto-flow-size-cdf       Automatically render the flow-size CDF after simulations complete.
  --auto-heatmap             Automatically render traffic heatmaps after simulations complete.
  --aggregate                Aggregate all segment/bin bytes into one flow per source/destination.
  --progress 0|1            Pass progress output to trace generation. Default: $PROGRESS
  --skip-generate 0|1       Reuse existing traces in --trace-root. Default: $SKIP_GENERATE
  --dry-run                 Print commands without executing them.
  -h, --help                Show this help.

Examples:
  $0 --trace-root /path/to/generated-traces
  $0 --trace-root /path/to/generated-traces --parallel 3
  $0 --trace-root /path/to/generated-traces --run-mode all
  $0 --trace-root /path/to/generated-traces --run-mode comparison --comparison-bm "dt bbm occamy"
EOF
}

validate_capacity() {
  case "$1" in
    sram256MB|sram32MB-dram8GB) ;;
    *)
      echo "unsupported capacity: $1" >&2
      exit 1
      ;;
  esac
}

validate_profile() {
  case "$1" in
    default|8qos|dt-8|dt-4|dt-2) ;;
    *)
      echo "unsupported profile: $1" >&2
      exit 1
      ;;
  esac
}

is_themis_sweep_case() {
  case "$1" in
    pw-o8-i1|pw-o8-i0p5|pw-o8-i0p25|pw-o8-i0p125|pw-o4-i1|pw-o4-i0p5|pw-o4-i0p25|pw-o4-i0p125|pw-o2-i1|pw-o2-i0p5|pw-o2-i0p25|pw-o2-i0p125)
      return 0
      ;;
    *)
      return 1
      ;;
  esac
}

validate_bm() {
  case "$1" in
    dt-sram|dt|bbm|bbm-reactive|bbm-pushout|bbm-bandwidth-agnostic|bbm-no-bandwidth|occamy|pushout|dt-spill|dt-bandwidth-aware|dt-proactive|themis|themis-portwise) ;;
    *)
      if is_themis_sweep_case "$1"; then
        return 0
      fi
      echo "unsupported bm: $1" >&2
      exit 1
      ;;
  esac
}

while [[ $# -gt 0 ]]; do
  case "$1" in
    --input)
      INPUT="$2"
      shift 2
      ;;
    --packet-input)
      PACKET_INPUT="$2"
      shift 2
      ;;
    --traffic-mode)
      TRAFFIC_MODE="$2"
      shift 2
      ;;
    --destination-key)
      DESTINATION_KEY="$2"
      shift 2
      ;;
    --ecmp-width)
      ECMP_WIDTH="$2"
      shift 2
      ;;
    --hash-time-slice-us)
      HASH_TIME_SLICE_US="$2"
      shift 2
      ;;
    --result-base)
      RESULT_BASE="$2"
      RUN_ROOT="$RESULT_BASE"
      shift 2
      ;;
    --trace-root)
      TRACE_ROOT="$2"
      shift 2
      ;;
    --run-root)
      RUN_ROOT="$2"
      shift 2
      ;;
    --binary-dir)
      BINARY_DIR="$2"
      shift 2
      ;;
    --capacities)
      CAPACITIES="$2"
      shift 2
      ;;
    --profiles)
      PROFILES="$2"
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
    --link-gbps)
      LINK_GBPS="$2"
      shift 2
      ;;
    --start-load-percent)
      START_LOAD_PERCENT="$2"
      shift 2
      ;;
    --end-load-percent)
      END_LOAD_PERCENT="$2"
      shift 2
      ;;
    --step-load-percent)
      STEP_LOAD_PERCENT="$2"
      shift 2
      ;;
    --start-gbps)
      START_LOAD_PERCENT="$2"
      shift 2
      ;;
    --end-gbps)
      END_LOAD_PERCENT="$2"
      shift 2
      ;;
    --step-gbps)
      STEP_LOAD_PERCENT="$2"
      shift 2
      ;;
    --num-segments)
      NUM_SEGMENTS="$2"
      shift 2
      ;;
    --segments-per-trace)
      SEGMENTS_PER_TRACE="$2"
      shift 2
      ;;
    --segment-us)
      SEGMENT_US="$2"
      shift 2
      ;;
    --input-bin-us)
      INPUT_BIN_US="$2"
      shift 2
      ;;
    --scale-window-us)
      SCALE_WINDOW_US="$2"
      shift 2
      ;;
    --min-total-bytes)
      MIN_TOTAL_BYTES="$2"
      shift 2
      ;;
    --seed)
      SEED="$2"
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
    --parallel)
      PARALLEL="$2"
      shift 2
      ;;
    --summary-parallel)
      SUMMARY_PARALLEL="$2"
      shift 2
      ;;
    --port-count)
      PORT_COUNT="$2"
      shift 2
      ;;
    --link-delay-us)
      LINK_DELAY_US="$2"
      shift 2
      ;;
    --mtu)
      MTU="$2"
      shift 2
      ;;
    --pkt-size)
      PKT_SIZE="$2"
      shift 2
      ;;
    --host-queue-mb)
      HOST_QUEUE_MB="$2"
      shift 2
      ;;
    --drain-guard-us)
      DRAIN_GUARD_US="$2"
      shift 2
      ;;
    --topology-sram256mb)
      TOPOLOGY_SRAM256MB="$2"
      shift 2
      ;;
    --topology-sram32mb-dram8gb)
      TOPOLOGY_SRAM32MB_DRAM8GB="$2"
      shift 2
      ;;
    --enable-tracing)
      ENABLE_TRACING="$2"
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
    --aggregate)
      AGGREGATE="1"
      shift
      ;;
    --postprocess)
      POSTPROCESS="$2"
      shift 2
      ;;
    --progress)
      PROGRESS="$2"
      shift 2
      ;;
    --skip-generate)
      SKIP_GENERATE="$2"
      shift 2
      ;;
    --dry-run)
      DRY_RUN="1"
      shift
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

case "$TRAFFIC_MODE" in
  destination-only|source-destination) ;;
  *)
    echo "--traffic-mode must be destination-only or source-destination" >&2
    exit 1
    ;;
esac

case "$DESTINATION_KEY" in
  ip|prefix|pure-ecmp|prefix-ecmp) ;;
  *)
    echo "--destination-key must be ip, prefix, pure-ecmp, or prefix-ecmp" >&2
    exit 1
    ;;
esac
if ! [[ "$HASH_TIME_SLICE_US" =~ ^[0-9]+$ ]]; then
  echo "--hash-time-slice-us must be a non-negative integer" >&2
  exit 1
fi

case "$FLOW_START_MODE" in
  random|load-aware|load-aware-incast|zero) ;;
  *)
    echo "--flow-start-mode must be random, load-aware, load-aware-incast, or zero" >&2
    exit 1
    ;;
esac

if [[ "$FLOW_START_MEAN_US" != "auto" ]]; then
  if ! [[ "$FLOW_START_MEAN_US" =~ ^([0-9]+([.][0-9]*)?|[.][0-9]+)([eE][-+]?[0-9]+)?$ ]] ||
     ! awk -v mean="$FLOW_START_MEAN_US" 'BEGIN { exit !(mean > 0) }'; then
    echo "--flow-start-mean-us must be auto or a positive number" >&2
    exit 1
  fi
fi

if [[ "$TRAFFIC_MODE" == "source-destination" && "$SKIP_GENERATE" == "0" && -z "$PACKET_INPUT" ]]; then
  echo "--packet-input is required for source-destination trace generation" >&2
  exit 1
fi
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
  themis-sweep)
    run_groups=(themis-sweep)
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

for required in "$PIPELINE_SCRIPT" "$TRACE_SCRIPT"; do
  if [[ ! -f "$required" ]]; then
    echo "required script does not exist: $required" >&2
    exit 1
  fi
done

if [[ ! -d "$BINARY_DIR" && "$DRY_RUN" != "1" ]]; then
  echo "binary directory does not exist: $BINARY_DIR" >&2
  echo "run ./ns3 build first or pass --binary-dir" >&2
  exit 1
fi

case "$ENABLE_TRACING" in
  0|1) ;;
  *)
    echo "--enable-tracing must be 0 or 1" >&2
    exit 1
    ;;
esac

case "$POSTPROCESS" in
  0|1) ;;
  *)
    echo "--postprocess must be 0 or 1" >&2
    exit 1
    ;;
esac

case "$PROGRESS" in
  0|1) ;;
  *)
    echo "--progress must be 0 or 1" >&2
    exit 1
    ;;
esac

case "$SKIP_GENERATE" in
  0|1) ;;
  *)
    echo "--skip-generate must be 0 or 1" >&2
    exit 1
    ;;
esac

for numeric_name in LINK_GBPS START_LOAD_PERCENT END_LOAD_PERCENT STEP_LOAD_PERCENT NUM_SEGMENTS SEGMENTS_PER_TRACE SEGMENT_US INPUT_BIN_US SCALE_WINDOW_US MIN_TOTAL_BYTES SEED PARALLEL SUMMARY_PARALLEL PORT_COUNT ECMP_WIDTH LINK_DELAY_US MTU PKT_SIZE HOST_QUEUE_MB DRAIN_GUARD_US; do
  numeric_value="${!numeric_name}"
  if ! [[ "$numeric_value" =~ ^[0-9]+$ ]] || [[ "$numeric_value" -lt 1 ]]; then
    echo "${numeric_name,,} must be a positive integer" >&2
    exit 1
  fi
done

if [[ "$DESTINATION_KEY" == "prefix-ecmp" && "$ECMP_WIDTH" -gt "$PORT_COUNT" ]]; then
  echo "--ecmp-width must not exceed --port-count" >&2
  exit 1
fi

destination_result_dir="$DESTINATION_KEY"
if [[ "$DESTINATION_KEY" == "prefix-ecmp" ]]; then
  destination_result_dir+="-${ECMP_WIDTH}way"
fi
for topology_yaml in "$TOPOLOGY_SRAM256MB" "$TOPOLOGY_SRAM32MB_DRAM8GB"; do
  if [[ ! -f "$topology_yaml" ]]; then
    echo "topology YAML does not exist: $topology_yaml" >&2
    exit 1
  fi
done

if [[ "$END_LOAD_PERCENT" -lt "$START_LOAD_PERCENT" ]]; then
  echo "--end-load-percent must be >= --start-load-percent" >&2
  exit 1
fi

if [[ "$FLOW_START_MODE" == "load-aware" || "$FLOW_START_MODE" == "load-aware-incast" ]]; then
  if [[ "$FLOW_START_MEAN_US" != "auto" ]]; then
    echo "--flow-start-mean-us must be auto in load-aware modes" >&2
    exit 1
  fi
  if [[ "$FLOW_START_MODE" == "load-aware" && "$END_LOAD_PERCENT" -ge 100 ]]; then
    echo "--flow-start-mode load-aware requires load percentages below 100" >&2
    exit 1
  fi
  if [[ "$FLOW_START_MODE" == "load-aware-incast" && "$END_LOAD_PERCENT" -gt 100 ]]; then
    echo "--flow-start-mode load-aware-incast requires load percentages at most 100" >&2
    exit 1
  fi
fi

if [[ "$SKIP_GENERATE" == "0" ]]; then
  if [[ -z "$INPUT" && -z "$PACKET_INPUT" ]]; then
    echo "--input or --packet-input is required when --skip-generate=0" >&2
    exit 1
  fi
  if [[ -n "$INPUT" && ! -f "$INPUT" ]]; then
    echo "input CSV does not exist: $INPUT" >&2
    exit 1
  fi
  if [[ -n "$PACKET_INPUT" && ! -f "$PACKET_INPUT" ]]; then
    echo "packet CSV does not exist: $PACKET_INPUT" >&2
    exit 1
  fi
else
  if [[ -n "${TRACE_ROOT:-}" && ! -d "$TRACE_ROOT" && "$DRY_RUN" != "1" ]]; then
    echo "trace root does not exist: $TRACE_ROOT" >&2
    echo "pass --trace-root or rerun with --skip-generate 0 --input /path/to/backbone.csv" >&2
    exit 1
  fi
fi

capacities=()
for capacity in $CAPACITIES; do
  validate_capacity "$capacity"
  capacities+=("$capacity")
done

profiles=()
for profile in $PROFILES; do
  validate_profile "$profile"
  profiles+=("$profile")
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

declare -A BM_PROFILE=()
if [[ -n "$BM_PROFILES" ]]; then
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
    validate_profile "$bm_profile"
    if [[ "$bm_profile" == "default" || "$bm_profile" == "8qos" ]]; then
      echo "--bm-profiles values must be dt-8, dt-4, or dt-2: $entry" >&2
      exit 1
    fi
    BM_PROFILE["$bm_name"]="$bm_profile"
  done
fi

for bm in "${comparison_bms[@]}" "${ablation_bms[@]}"; do
  if [[ -z "${BM_PROFILE[$bm]+x}" ]]; then
    echo "--bm-profiles missing profile for selected BM: $bm" >&2
    exit 1
  fi
done

if [[ ${#capacities[@]} -eq 0 || ${#profiles[@]} -eq 0 ||
      ${#comparison_bms[@]} -eq 0 || ${#ablation_bms[@]} -eq 0 ]]; then
  echo "scenario or algorithm selection is empty" >&2
  exit 1
fi

bms=()

resolve_binary() {
  local scenario="$1"
  local matches=()
  local path=""

  for path in "$BINARY_DIR"/ns3.*-"$scenario"-*; do
    [[ -f "$path" ]] || continue
    matches+=("$path")
  done

  if [[ ${#matches[@]} -eq 0 ]]; then
    echo "binary not found for ${scenario} under ${BINARY_DIR}" >&2
    return 1
  fi

  for path in "${matches[@]}"; do
    if [[ "$path" == *-optimized ]]; then
      printf '%s\n' "$path"
      return 0
    fi
  done

  for path in "${matches[@]}"; do
    if [[ "$path" == *-default ]]; then
      printf '%s\n' "$path"
      return 0
    fi
  done

  printf '%s\n' "${matches[0]}"
}
join_csv() {
  local first=1
  local item=""
  for item in "$@"; do
    if [[ $first -eq 1 ]]; then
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
  local elapsed_s="${4:-}"

  if [[ -n "$elapsed_s" ]]; then
    printf '[stage:%s] group=%s status=%s elapsed_s=%s\n' \
      "$stage" "$group" "$status" "$elapsed_s"
  else
    printf '[stage:%s] group=%s status=%s\n' "$stage" "$group" "$status"
  fi
}

stage_elapsed_s() {
  local started_at="$1"

  awk -v start="$started_at" -v end="$EPOCHREALTIME" \
    'BEGIN { printf "%.3f", end - start }'
}

print_experiment_info() {
  printf '[info] experiment=pcap-trace run_mode=%s capacities=%s profiles=%s comparison_bms=%s ablation_bms=%s themis_sweep_bms=%s themis_sweep_groups=%s link_gbps=%s load_percent=%s:%s:%s port_count=%s segment_us=%s segments_per_trace=%s input_bin_us=%s flow_start_mode=%s flow_start_mean_us=%s aggregate=%s tracing=%s postprocess=%s auto_summary=%s ablation_groups=%s ablation_stacked_area=%s auto_flow_size_cdf=%s auto_heatmap=%s summary_parallel=%s destination_key=%s ecmp_width=%s result_base=%s destination_dir=%s\n' \
    "$RUN_MODE" \
    "$(join_csv "${capacities[@]}")" \
    "$(join_csv "${profiles[@]}")" \
    "$(join_csv "${comparison_bms[@]}")" \
    "$(join_csv "${ablation_bms[@]}")" \
    "$(join_csv $THEMIS_SWEEP_BMS)" \
    "$(join_csv $THEMIS_SWEEP_GROUPS)" \
    "$LINK_GBPS" \
    "$START_LOAD_PERCENT" \
    "$END_LOAD_PERCENT" \
    "$STEP_LOAD_PERCENT" \
    "$PORT_COUNT" \
    "$SEGMENT_US" \
    "$SEGMENTS_PER_TRACE" \
    "$INPUT_BIN_US" \
    "$FLOW_START_MODE" \
    "$FLOW_START_MEAN_US" \
    "$AGGREGATE" \
    "$ENABLE_TRACING" \
    "$POSTPROCESS" \
    "$AUTO_SUMMARY" \
    "$ABLATION_GROUPS" \
    "$ABLATION_STACKED_AREA" \
    "$AUTO_FLOW_SIZE_CDF" \
    "$AUTO_HEATMAP" \
    "$SUMMARY_PARALLEL" \
    "$DESTINATION_KEY" \
    "$ECMP_WIDTH" \
    "$RUN_ROOT" \
    "$destination_result_dir"
}

topology_yaml_for_capacity() {
  case "$1" in
    sram256MB)
      echo "$TOPOLOGY_SRAM256MB"
      ;;
    sram32MB-dram8GB)
      echo "$TOPOLOGY_SRAM32MB_DRAM8GB"
      ;;
    *)
      echo "unsupported capacity: $1" >&2
      exit 1
      ;;
  esac
}

enable_8qos_for_profile() {
  case "$1" in
    8qos)
      echo 1
      ;;
    default|dt-8|dt-4|dt-2)
      echo 0
      ;;
    *)
      echo "unsupported profile: $1" >&2
      exit 1
      ;;
  esac
}

default_traffic_class_for_profile() {
  case "$1" in
    dt-8)
      echo 0
      ;;
    dt-4)
      echo 3
      ;;
    dt-2|8qos)
      echo 7
      ;;
    *)
      echo "unsupported profile: $1" >&2
      exit 1
      ;;
  esac
}

bm_default_traffic_class_map_for_profile() {
  local requested_profile="$1"
  local first=1
  local bm
  local resolved_profile
  local traffic_class

  for bm in "${bms[@]}"; do
    profile_bm="$bm"
    if [[ "$RUN_MODE" == "themis-sweep" && "$bm" != "themis" ]] && is_themis_sweep_case "$bm"; then
      profile_bm="themis-portwise"
    fi
    if [[ "$requested_profile" == "default" ]]; then
      resolved_profile="${BM_PROFILE[$profile_bm]}"
    else
      resolved_profile="$requested_profile"
    fi
    traffic_class=$(default_traffic_class_for_profile "$resolved_profile")
    if [[ "$first" -eq 1 ]]; then
      printf '%s=%s' "$bm" "$traffic_class"
      first=0
    else
      printf ',%s=%s' "$bm" "$traffic_class"
    fi
  done
}

format_duration_us() {
  local duration_us="$1"
  if (( duration_us % 1000 == 0 )); then
    printf '%sms' "$((duration_us / 1000))"
  else
    printf '%sus' "$duration_us"
  fi
}

scenario_config_dir_name() {
  local total_us=$((SEGMENT_US * SEGMENTS_PER_TRACE))
  local name="${LINK_GBPS}G-$(format_duration_us "$INPUT_BIN_US")-$(format_duration_us "$total_us")"
  if [[ "$HASH_TIME_SLICE_US" != "0" ]]; then
    name+="-timeslice-${HASH_TIME_SLICE_US}us"
  fi
  if [[ "$AGGREGATE" == "1" ]]; then
    name+="-aggregate"
  fi
  printf '%s' "$name"
}

run_pipeline() {
  local scenario="$1"
  local binary="$2"
  local log_file="$3"
  local sim_output_root="$4"
  local trace_root="$5"
  local topology_yaml="$6"
  local enable_8qos="$7"
  local bm_default_profile_map="$8"
  local run_group="$9"
  local pipeline_parallel="${10}"

  local bm_csv
  bm_csv=$(join_csv "${bms[@]}")

  local cmd=(
    python3
    -u
    "$PIPELINE_SCRIPT"
    "--results-root" "$trace_root"
    "--sim-output-root" "$sim_output_root"
    "--run-group" "$run_group"
    "--binary" "$binary"
    "--topology-yaml" "$topology_yaml"
    "--link-gbps" "$LINK_GBPS"
    "--start-load-percent" "$START_LOAD_PERCENT"
    "--end-load-percent" "$END_LOAD_PERCENT"
    "--step-load-percent" "$STEP_LOAD_PERCENT"
    "--num-segments" "$NUM_SEGMENTS"
    "--segments-per-trace" "$SEGMENTS_PER_TRACE"
    "--segment-us" "$SEGMENT_US"
    "--input-bin-us" "$INPUT_BIN_US"
    "--scale-window-us" "$SCALE_WINDOW_US"
    "--min-total-bytes" "$MIN_TOTAL_BYTES"
    "--seed" "$SEED"
    "--parallel" "$pipeline_parallel"
    "--summary-parallel" "$SUMMARY_PARALLEL"
    "--port-count" "$PORT_COUNT"
    "--link-delay-us" "$LINK_DELAY_US"
    "--mtu" "$MTU"
    "--pkt-size" "$PKT_SIZE"
    "--flow-start-mode" "$FLOW_START_MODE"
    "--flow-start-mean-us" "$FLOW_START_MEAN_US"
    "--host-queue-mb" "$HOST_QUEUE_MB"
    "--drain-guard-us" "$DRAIN_GUARD_US"
    "--bm" "$bm_csv"
    "--skip-generate"
    "--traffic-mode" "$TRAFFIC_MODE"
    "--destination-key" "$DESTINATION_KEY"
    "--ecmp-width" "$ECMP_WIDTH"
    "--hash-time-slice-us" "$HASH_TIME_SLICE_US"
  )

  if [[ "$enable_8qos" == "1" ]]; then
    cmd+=("--enable-8qos")
    cmd+=("--default-traffic-class" "7")
  else
    cmd+=("--bm-default-traffic-class" "$bm_default_profile_map")
  fi
  if [[ "$INPUT" != "" ]]; then
    cmd+=("--input" "$INPUT")
  fi
  if [[ "$PACKET_INPUT" != "" ]]; then
    cmd+=("--packet-input" "$PACKET_INPUT")
  fi
  if [[ "$ENABLE_TRACING" == "1" ]]; then
    cmd+=("--enable-tracing")
  fi
  if [[ "$AUTO_SUMMARY" == "1" ]]; then
    cmd+=("--auto-summary")
  fi
  if [[ "$ABLATION_GROUPS" == "1" && "$run_group" == "ablation" ]]; then
    cmd+=("--ablation-groups")
  fi
  if [[ "$ABLATION_STACKED_AREA" == "1" && "$run_group" == "ablation" ]]; then
    cmd+=("--ablation-stacked-area")
  fi
  if [[ "$AUTO_FLOW_SIZE_CDF" == "1" ]]; then
    cmd+=("--auto-flow-size-cdf")
  fi
  if [[ "$AUTO_HEATMAP" == "1" ]]; then
    cmd+=("--auto-heatmap")
  fi
  if [[ "$AGGREGATE" == "1" ]]; then
    cmd+=("--aggregate")
  fi
  if [[ "$POSTPROCESS" == "1" ]]; then
    cmd+=("--postprocess")
  fi
  if [[ "$PROGRESS" == "1" ]]; then
    cmd+=("--progress")
  fi
  if [[ "$DRY_RUN" == "1" ]]; then
    cmd+=("--dry-run")
  fi

  mkdir -p "$(dirname "$log_file")"
  {
    printf '[run] group=%s scenario=%s\n' "$run_group" "$scenario"
    printf '[mode] group=%s scenario=%s bms=%s parallel=%s\n' \
      "$run_group" "$scenario" "$bm_csv" "$pipeline_parallel"
    printf '  %q' "${cmd[@]}"
    printf '\n'
  } >"$log_file"

  if [[ "$DRY_RUN" == "1" ]]; then
    printf '[planned] group=%s scenario=%s\n' "$run_group" "$scenario" >>"$log_file"
    return 0
  fi

  if (
    set -euo pipefail
    "${cmd[@]}" 2>&1 |
      tee -a "$log_file" |
      awk '
        /^\[stage:/ && $1 != "[stage:pipeline]" {
          printf "%s %s %s", $1, $2, $4
          for (i = 1; i <= NF; i++)
            if ($i ~ /^elapsed_s=/) printf " %s", $i
          printf "\n"
          fflush()
        }'
  ); then
    printf '[done] group=%s scenario=%s\n' "$run_group" "$scenario" >>"$log_file"
    return 0
  fi

  printf '[fail] group=%s scenario=%s\n' "$run_group" "$scenario" >>"$log_file"
  return 1
}

generate_traces() {
  local trace_root="$1"
  local log_file="$RUN_ROOT/trace-generation.log"

  local cmd=(
    python3
    -u
    "$TRACE_SCRIPT"
    "--input" "$INPUT"
    "--results-root" "$trace_root"
    "--link-gbps" "$LINK_GBPS"
    "--start-load-percent" "$START_LOAD_PERCENT"
    "--end-load-percent" "$END_LOAD_PERCENT"
    "--step-load-percent" "$STEP_LOAD_PERCENT"
    "--num-segments" "$NUM_SEGMENTS"
    "--segments-per-trace" "$SEGMENTS_PER_TRACE"
    "--segment-us" "$SEGMENT_US"
    "--input-bin-us" "$INPUT_BIN_US"
    "--scale-window-us" "$SCALE_WINDOW_US"
    "--min-total-bytes" "$MIN_TOTAL_BYTES"
    "--seed" "$SEED"
    "--port-count" "$PORT_COUNT"
    "--traffic-mode" "$TRAFFIC_MODE"
    "--destination-key" "$DESTINATION_KEY"
    "--ecmp-width" "$ECMP_WIDTH"
    "--hash-time-slice-us" "$HASH_TIME_SLICE_US"
  )

  if [[ "$PACKET_INPUT" != "" ]]; then
    cmd+=("--packet-input" "$PACKET_INPUT")
  fi
  if [[ "$PROGRESS" == "1" ]]; then
    cmd+=("--progress")
  fi
  if [[ "$DRY_RUN" == "1" ]]; then
    cmd+=("--dry-run")
  fi

  local started_at="$EPOCHREALTIME"
  print_terminal_stage "trace-generation" "shared" "start"
  mkdir -p "$(dirname "$log_file")"
  {
    printf '[run] trace-generation\n'
    printf '  %q' "${cmd[@]}"
    printf '\n'
  } >"$log_file"

  if [[ "$DRY_RUN" == "1" ]]; then
    print_terminal_stage "trace-generation" "shared" "done" "$(stage_elapsed_s "$started_at")"
    return 0
  fi

  mkdir -p "$trace_root"
  if "${cmd[@]}" >>"$log_file" 2>&1; then
    print_terminal_stage "trace-generation" "shared" "done" "$(stage_elapsed_s "$started_at")"
    return 0
  fi

  print_terminal_stage "trace-generation" "shared" "failed" "$(stage_elapsed_s "$started_at")" >&2
  return 1
}

bandwidth_count=$(( (END_LOAD_PERCENT - START_LOAD_PERCENT) / STEP_LOAD_PERCENT + 1 ))

print_experiment_info

build_logs=()
for capacity in "${capacities[@]}"; do
  for profile in "${profiles[@]}"; do
    scenario="star-sim-backbone-trace-${capacity}-${profile}"
    build_logs+=("$RUN_ROOT/$scenario/$(scenario_config_dir_name)/$destination_result_dir/build.log")
  done
done
primary_build_log="${build_logs[0]}"
mkdir -p "$(dirname "$primary_build_log")"
build_failed=0

if [[ "$DRY_RUN" != "1" ]]; then
  build_started_at="$EPOCHREALTIME"
  printf '[stage:build] status=start\n'
  if (cd "$REPO_ROOT" && ./ns3 build "$PROGRAM") >"$primary_build_log" 2>&1; then
    printf '[stage:build] status=done elapsed_s=%s\n' \
      "$(stage_elapsed_s "$build_started_at")"
  else
    printf '[stage:build] status=failed elapsed_s=%s\n' \
      "$(stage_elapsed_s "$build_started_at")" >&2
    build_failed=1
  fi
else
  printf '[planned] ./ns3 build %s\n' "$PROGRAM" >"$primary_build_log"
  binary="$BINARY_DIR/ns3.37-${PROGRAM}-optimized"
fi

for build_log in "${build_logs[@]:1}"; do
  mkdir -p "$(dirname "$build_log")"
  cp -- "$primary_build_log" "$build_log"
done

if [[ "$build_failed" == "1" ]]; then
  exit 1
fi
if [[ "$DRY_RUN" != "1" ]]; then
  binary=$(resolve_binary "$PROGRAM")
fi

if [[ "$SKIP_GENERATE" == "0" && -n "${TRACE_ROOT:-}" ]]; then
  generate_traces "$TRACE_ROOT"
fi

all_pipelines_started_at="$EPOCHREALTIME"
print_terminal_stage "all-pipelines" "$RUN_MODE" "start"
for capacity in "${capacities[@]}"; do
  for profile in "${profiles[@]}"; do
    scenario="star-sim-backbone-trace-${capacity}-${profile}"
    topology_yaml=$(topology_yaml_for_capacity "$capacity")
    enable_8qos=$(enable_8qos_for_profile "$profile")
    sim_output_root="$RUN_ROOT/$scenario"
    pipeline_pids=()

    for run_group in "${run_groups[@]}"; do
      case "$run_group" in
        comparison)
          bms=("${comparison_bms[@]}")
          ;;
        ablation)
          bms=("${ablation_bms[@]}")
          ;;
        themis-sweep)
          bms=()
          for sweep_bm in $THEMIS_SWEEP_BMS; do
            bms+=("$sweep_bm")
          done
          ;;
      esac

      group_task_count=$(( ${#bms[@]} * bandwidth_count ))
      pipeline_parallel="$PARALLEL"
      if [[ "$RUN_MODE" == "all" ]]; then
        pipeline_parallel="$group_task_count"
      fi
      bm_default_profile_map=$(bm_default_traffic_class_map_for_profile "$profile")
      log_file="$sim_output_root/$(scenario_config_dir_name)/$destination_result_dir/$run_group/pipeline.log"

      (
        run_pipeline "$scenario" "$binary" "$log_file" "$sim_output_root" "$TRACE_ROOT" "$topology_yaml" "$enable_8qos" "$bm_default_profile_map" "$run_group" "$pipeline_parallel"
      ) &
      pipeline_pids+=("$!")
    done

    pipeline_failed=0
    for index in "${!pipeline_pids[@]}"; do
      if ! wait "${pipeline_pids[$index]}"; then
        pipeline_failed=1
      fi
    done
    if [[ "$pipeline_failed" -ne 0 ]]; then
      print_terminal_stage "all-pipelines" "$RUN_MODE" "failed" \
        "$(stage_elapsed_s "$all_pipelines_started_at")" >&2
      exit 1
    fi
  done
done

print_terminal_stage "all-pipelines" "$RUN_MODE" "done" \
  "$(stage_elapsed_s "$all_pipelines_started_at")"
