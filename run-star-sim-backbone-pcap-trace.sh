#!/usr/bin/env bash

set -euo pipefail
shopt -s nullglob

REPO_ROOT=$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)
source "$REPO_ROOT/examples/hybrid-buffer/tools/simulation_scheduler.sh"
PIPELINE_SCRIPT="$REPO_ROOT/examples/hybrid-buffer/tools/run_pcap_trace_pipeline.py"
TRACE_SCRIPT="$REPO_ROOT/examples/hybrid-buffer/tools/batch_sample_single_node_backbone_segments.py"
DEFAULT_INPUT=""
RESULT_BASE="$REPO_ROOT/results/star-sim-backbone/pcap-trace"
BUNDLED_TRACE_ROOT="$REPO_ROOT/examples/hybrid-buffer/star-sim-backbone-tests/traces"
TRACE_ROOT=""
RUN_ROOT="$RESULT_BASE"
BINARY_DIR="$REPO_ROOT/build/examples/hybrid-buffer"
PROGRAM="star-sim-backbone-trace"
TOPOLOGY_YAML="$REPO_ROOT/examples/hybrid-buffer/star-sim-backbone-tests/scenarios/topologyBackBoneStar128x50G.yaml"
INPUT="$DEFAULT_INPUT"
PROFILES="default"
BASELINE_BMS="bbm dt occamy pushout themis themis-sbm-o4-i0p125"
PACKET_INPUT=""
TRAFFIC_MODE="destination-only"
DESTINATION_KEY="prefix-ecmp"
ECMP_WIDTH="8"
HASH_TIME_SLICE_US="400"
ABLATION_BMS="dt dt-spill dt-bandwidth-aware dt-proactive bbm bbm-reactive bbm-pushout bbm-bandwidth-agnostic"
# Ordinary Themis is the reference case. The parameterized result labels
# identify the Themis SBM family and its exact DT swap-out/swap-in alpha pair.
THEMIS_VARIENTS_BMS="themis themis-sbm-o16-i1 themis-sbm-o16-i0p5 themis-sbm-o16-i0p25 themis-sbm-o16-i0p125 themis-sbm-o8-i1 themis-sbm-o8-i0p5 themis-sbm-o8-i0p25 themis-sbm-o8-i0p125 themis-sbm-o4-i1 themis-sbm-o4-i0p5 themis-sbm-o4-i0p25 themis-sbm-o4-i0p125 themis-sbm-o2-i1 themis-sbm-o2-i0p5 themis-sbm-o2-i0p25 themis-sbm-o2-i0p125"
BM_PROFILES="dt-sram=dt-2,dt=dt-2,bbm=dt-2,bbm-reactive=dt-2,bbm-pushout=dt-2,bbm-bandwidth-agnostic=dt-2,occamy=dt-8,pushout=dt-2,dt-spill=dt-2,dt-bandwidth-aware=dt-2,dt-proactive=dt-2,themis=dt-2,themis-sbm-o16-i1=dt-2,themis-sbm-o16-i0p5=dt-2,themis-sbm-o16-i0p25=dt-2,themis-sbm-o16-i0p125=dt-2,themis-sbm-o8-i1=dt-2,themis-sbm-o8-i0p5=dt-2,themis-sbm-o8-i0p25=dt-2,themis-sbm-o8-i0p125=dt-2,themis-sbm-o4-i1=dt-2,themis-sbm-o4-i0p5=dt-2,themis-sbm-o4-i0p25=dt-2,themis-sbm-o4-i0p125=dt-2,themis-sbm-o2-i1=dt-2,themis-sbm-o2-i0p5=dt-2,themis-sbm-o2-i0p25=dt-2,themis-sbm-o2-i0p125=dt-2"
LINK_GBPS="50"
START_LOAD_PERCENT="20"
END_LOAD_PERCENT="90"
STEP_LOAD_PERCENT="10"
NUM_SEGMENTS="128"
SEGMENTS_PER_TRACE="1"
SEGMENT_US="400"
INPUT_BIN_US="400"
SCALE_WINDOW_US="1000"
MIN_TOTAL_BYTES="1"
SEED="11"
FLOW_START_MODE="random"
FLOW_START_MEAN_US="20"
FLOW_START_MEAN_EXPLICIT="0"
PARALLEL="$DEFAULT_SIMULATION_PARALLEL"
SUMMARY_PARALLEL="2"
PLOT_PARALLEL="2"
PORT_COUNT="128"
LINK_DELAY_US="1"
MTU="1024"
PKT_SIZE="996"
HOST_QUEUE_MB="64"
DRAIN_GUARD_US="10000"
ENABLE_TRACING="1"
ENABLE_BASELINE="0"
ENABLE_ABLATION="0"
ENABLE_THEMIS_VARIENTS="0"
ENABLE_BASELINE_PLOT="0"
ENABLE_ABLATION_PLOT="0"
ENABLE_THEMIS_VARIENTS_PLOT="0"
ENABLE_TRAFFIC_ANALYSIS_PLOT="0"
AGGREGATE="0"
PROGRESS="0"
SKIP_GENERATE="1"
DRY_RUN="0"
NO_SUMMARY_DATA="auto"
PLOT_ONLY="0"
FORCE_RERUN="0"

usage() {
  cat <<EOF
usage: $0 [options]

Run the selected backbone scenarios using the bundled MAWI traces by default.

Options:
  --input FILE              Wide backbone CSV input. Only used when --skip-generate=0.
  --result-base DIR         Base root; destination subdirectory is appended to each config directory. Default: $RESULT_BASE
  --trace-root DIR          Base for <link-feature>/<variant>/<load%> traces.
                            Replay defaults to $BUNDLED_TRACE_ROOT
                            Generation defaults to <run-root>/generated-traces.
  --run-root DIR            Simulation root; config directories are created directly beneath it. Default: $RESULT_BASE
  --binary-dir DIR          Directory containing built scenario binaries. Default: $BINARY_DIR
  --topology-yaml FILE       Topology YAML passed to the scenario. Default: $TOPOLOGY_YAML
  --packet-input FILE       Time-sorted packet CSV containing sip/dip for source-destination mode.
  --traffic-mode MODE       destination-only or source-destination. Default: $TRAFFIC_MODE
  --destination-key KEY     ip, prefix, pure-ecmp, or prefix-ecmp. Default: $DESTINATION_KEY
  --ecmp-width N            Candidate ports for prefix-ecmp. Default: $ECMP_WIDTH
  --hash-time-slice-us N     Hash time-slice duration in microseconds; 0 disables it. Default: $HASH_TIME_SLICE_US
  --profiles "LIST"         Space-separated profiles: default 8qos dt-8 dt-4 dt-2. Default: "$PROFILES"
  --enable-baseline         Run the BMs listed by --baseline-bm. Default when no other
                            simulation group is selected.
  --enable-ablation         Run the BMs listed by --ablation-bm.
  --enable-themis-varients  Run the BMs listed by --themis-varients-bm.
  --baseline-bm "LIST"      BMs for the baseline run. Default: "$BASELINE_BMS"
  --ablation-bm "LIST"      BMs for the ablation run. Default: "$ABLATION_BMS"
  --themis-varients-bm "LIST"
                            Themis reference and SBM variants to run. Default: "$THEMIS_VARIENTS_BMS"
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
  --flow-start-mean-us US   Random-mode exponential offset mean in microseconds, or auto.
                            Default: $FLOW_START_MEAN_US in random mode, auto in other modes.
                            Both load-aware modes require auto.
  --parallel N              Maximum concurrent BM x load tasks. Default: $PARALLEL
  --max-parallel N          Alias for --parallel.
  --summary-parallel N      Workers for summary CSV data processing. Default: $SUMMARY_PARALLEL
  --plot-parallel N         Workers inside each concurrent plot substage. Default: $PLOT_PARALLEL
  --port-count N            Number of star ports / hosts. Default: $PORT_COUNT
  --link-delay-us N         One-way link delay. Default: $LINK_DELAY_US
  --mtu BYTES               Link MTU. Default: $MTU
  --pkt-size BYTES          UDP payload size. Default: $PKT_SIZE
  --host-queue-mb MB        Sender host queue size. Default: $HOST_QUEUE_MB
  --drain-guard-us N        Extra drain time after the last event. Default: $DRAIN_GUARD_US
  --enable-tracing 0|1      Enable scenario tracing. Default: $ENABLE_TRACING
  --enable-baseline-plot    Render plots for the baseline BM view.
  --enable-ablation-plot    Render plots for the ablation BM view.
                            Also renders the six four-BM module-order comparisons.
  --enable-themis-varients-plot
                            Render plots for the Themis variant BM view.
  --enable-traffic-analysis-plot
                            Render flow-size CDF, traffic heatmap, and hotspot plots.
  --summary-data             Generate summary CSVs. Enabled by default when plotting new runs.
  --no-summary-data          Skip summary CSV generation (default for simulation without plots).
  --plot-only                Re-render requested plots from existing summary CSVs only.
  --force-rerun              Replace existing BM/load data with a mismatched or missing marker.
  --aggregate                Aggregate all segment/bin bytes into one flow per source/destination.
  --progress 0|1            Pass progress output to trace generation. Default: $PROGRESS
  --skip-generate 0|1       Reuse existing traces in --trace-root. Default: $SKIP_GENERATE
  --dry-run                 Print commands without executing them.
  -h, --help                Show this help.

Examples:
  $0 --trace-root /path/to/generated-traces
  $0 --trace-root /path/to/generated-traces --enable-baseline --parallel 3
  $0 --trace-root /path/to/generated-traces --enable-baseline --enable-baseline-plot
  $0 --trace-root /path/to/generated-traces --enable-baseline --enable-ablation \\
     --enable-baseline-plot --enable-ablation-plot
  $0 --run-root /path/to/results --plot-only --enable-themis-varients-plot
EOF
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
    themis-sbm-o16-i1|themis-sbm-o16-i0p5|themis-sbm-o16-i0p25|themis-sbm-o16-i0p125|themis-sbm-o8-i1|themis-sbm-o8-i0p5|themis-sbm-o8-i0p25|themis-sbm-o8-i0p125|themis-sbm-o4-i1|themis-sbm-o4-i0p5|themis-sbm-o4-i0p25|themis-sbm-o4-i0p125|themis-sbm-o2-i1|themis-sbm-o2-i0p5|themis-sbm-o2-i0p25|themis-sbm-o2-i0p125)
      return 0
      ;;
    *)
      return 1
      ;;
  esac
}

validate_bm() {
  case "$1" in
    dt-sram|dt|bbm|bbm-reactive|bbm-pushout|bbm-bandwidth-agnostic|occamy|pushout|dt-spill|dt-bandwidth-aware|dt-proactive|themis) ;;
    *)
      if is_themis_sweep_case "$1"; then
        return 0
      fi
      echo "unsupported bm: $1" >&2
      exit 1
      ;;
  esac
}

normalize_bm_name() {
  printf '%s\n' "$1"
}

bm_profile_name() {
  printf '%s\n' "$1"
}

bm_in_array() {
  local needle="$1"
  shift
  local item
  for item in "$@"; do
    if [[ "$item" == "$needle" ]]; then
      return 0
    fi
  done
  return 1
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
    --topology-yaml)
      TOPOLOGY_YAML="$2"
      shift 2
      ;;
    --profiles)
      PROFILES="$2"
      shift 2
      ;;
    --enable-baseline)
      ENABLE_BASELINE="1"
      shift
      ;;
    --enable-ablation)
      ENABLE_ABLATION="1"
      shift
      ;;
    --enable-themis-varients)
      ENABLE_THEMIS_VARIENTS="1"
      shift
      ;;
    --baseline-bm)
      BASELINE_BMS="$2"
      shift 2
      ;;
    --ablation-bm)
      ABLATION_BMS="$2"
      shift 2
      ;;
    --themis-varients-bm)
      THEMIS_VARIENTS_BMS="$2"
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
      FLOW_START_MEAN_EXPLICIT="1"
      shift 2
      ;;
    --parallel=*|--max-parallel=*)
      PARALLEL="${1#*=}"
      shift
      ;;
    --parallel|--max-parallel)
      if (( $# < 2 )); then
        echo "$1 requires a value" >&2
        exit 1
      fi
      PARALLEL="$2"
      shift 2
      ;;
    --summary-parallel)
      SUMMARY_PARALLEL="$2"
      shift 2
      ;;
    --plot-parallel)
      PLOT_PARALLEL="$2"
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
    --enable-tracing)
      ENABLE_TRACING="$2"
      shift 2
      ;;
    --enable-baseline-plot)
      ENABLE_BASELINE_PLOT="1"
      shift
      ;;
    --enable-ablation-plot)
      ENABLE_ABLATION_PLOT="1"
      shift
      ;;
    --enable-themis-varients-plot)
      ENABLE_THEMIS_VARIENTS_PLOT="1"
      shift
      ;;
    --enable-traffic-analysis-plot)
      ENABLE_TRAFFIC_ANALYSIS_PLOT="1"
      shift
      ;;
    --summary-data)
      NO_SUMMARY_DATA="0"
      shift
      ;;
    --no-summary-data)
      NO_SUMMARY_DATA="1"
      shift
      ;;
    --plot-only)
      PLOT_ONLY="1"
      SKIP_GENERATE="1"
      shift
      ;;
    --force-rerun)
      FORCE_RERUN="1"
      shift
      ;;
    --aggregate)
      AGGREGATE="1"
      shift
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

if [[ "$FLOW_START_MODE" != "random" && "$FLOW_START_MEAN_EXPLICIT" == "0" ]]; then
  FLOW_START_MEAN_US="auto"
fi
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

for enable_name in ENABLE_BASELINE ENABLE_ABLATION ENABLE_THEMIS_VARIENTS \
                   ENABLE_BASELINE_PLOT ENABLE_ABLATION_PLOT ENABLE_THEMIS_VARIENTS_PLOT; do
  enable_value="${!enable_name}"
  case "$enable_value" in
    0|1) ;;
    *)
      echo "${enable_name,,} must be 0 or 1" >&2
      exit 1
      ;;
  esac
done

for required in "$PIPELINE_SCRIPT" "$TRACE_SCRIPT"; do
  if [[ ! -f "$required" ]]; then
    echo "required script does not exist: $required" >&2
    exit 1
  fi
done

if [[ ! -d "$BINARY_DIR" && "$DRY_RUN" != "1" && "$PLOT_ONLY" != "1" ]]; then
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

PARALLEL=$(normalize_simulation_parallelism "$PARALLEL")

for numeric_name in LINK_GBPS START_LOAD_PERCENT END_LOAD_PERCENT STEP_LOAD_PERCENT NUM_SEGMENTS SEGMENTS_PER_TRACE SEGMENT_US INPUT_BIN_US SCALE_WINDOW_US MIN_TOTAL_BYTES SEED SUMMARY_PARALLEL PLOT_PARALLEL PORT_COUNT ECMP_WIDTH LINK_DELAY_US MTU PKT_SIZE HOST_QUEUE_MB DRAIN_GUARD_US; do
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
if [[ ! -f "$TOPOLOGY_YAML" ]]; then
  echo "topology YAML does not exist: $TOPOLOGY_YAML" >&2
  exit 1
fi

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
  # Keep newly sampled traces separate from the checked-in inputs.
  TRACE_ROOT=${TRACE_ROOT:-"$RUN_ROOT/generated-traces"}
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
  TRACE_ROOT=${TRACE_ROOT:-"$BUNDLED_TRACE_ROOT"}
  if [[ ! -d "$TRACE_ROOT" && "$DRY_RUN" != "1" &&
        "$PLOT_ONLY" != "1" ]]; then
    echo "trace root does not exist: $TRACE_ROOT" >&2
    echo "pass --trace-root or rerun with --skip-generate 0 --input /path/to/backbone.csv" >&2
    exit 1
  fi
fi

profiles=()
for profile in $PROFILES; do
  validate_profile "$profile"
  profiles+=("$profile")
done

baseline_bms=()
for bm in $BASELINE_BMS; do
  validate_bm "$bm"
  bm=$(normalize_bm_name "$bm")
  if ! bm_in_array "$bm" "${baseline_bms[@]}"; then
    baseline_bms+=("$bm")
  fi
done

ablation_bms=()
for bm in $ABLATION_BMS; do
  validate_bm "$bm"
  bm=$(normalize_bm_name "$bm")
  if ! bm_in_array "$bm" "${ablation_bms[@]}"; then
    ablation_bms+=("$bm")
  fi
done

themis_varients_bms=()
for bm in $THEMIS_VARIENTS_BMS; do
  validate_bm "$bm"
  bm=$(normalize_bm_name "$bm")
  if ! bm_in_array "$bm" "${themis_varients_bms[@]}"; then
    themis_varients_bms+=("$bm")
  fi
done

if [[ "$PLOT_ONLY" == "0" && "$ENABLE_ABLATION" == "0" && "$ENABLE_THEMIS_VARIENTS" == "0" ]]; then
  ENABLE_BASELINE="1"
fi

run_bms=()
if [[ "$ENABLE_BASELINE" == "1" ]]; then
  for bm in "${baseline_bms[@]}"; do
    if ! bm_in_array "$bm" "${run_bms[@]}"; then
      run_bms+=("$bm")
    fi
  done
fi
if [[ "$ENABLE_ABLATION" == "1" ]]; then
  for bm in "${ablation_bms[@]}"; do
    if ! bm_in_array "$bm" "${run_bms[@]}"; then
      run_bms+=("$bm")
    fi
  done
fi
if [[ "$ENABLE_THEMIS_VARIENTS" == "1" ]]; then
  for bm in "${themis_varients_bms[@]}"; do
    if ! bm_in_array "$bm" "${run_bms[@]}"; then
      run_bms+=("$bm")
    fi
  done
fi

plot_bms=()
if [[ "$ENABLE_BASELINE_PLOT" == "1" ]]; then
  for bm in "${baseline_bms[@]}"; do
    if ! bm_in_array "$bm" "${plot_bms[@]}"; then
      plot_bms+=("$bm")
    fi
  done
fi
if [[ "$ENABLE_ABLATION_PLOT" == "1" ]]; then
  for bm in "${ablation_bms[@]}"; do
    if ! bm_in_array "$bm" "${plot_bms[@]}"; then
      plot_bms+=("$bm")
    fi
  done
fi
if [[ "$ENABLE_THEMIS_VARIENTS_PLOT" == "1" ]]; then
  for bm in "${themis_varients_bms[@]}"; do
    if ! bm_in_array "$bm" "${plot_bms[@]}"; then
      plot_bms+=("$bm")
    fi
  done
fi

if [[ "$NO_SUMMARY_DATA" == "auto" ]]; then
  NO_SUMMARY_DATA="1"
  if [[ "$PLOT_ONLY" == "0" && ( ${#plot_bms[@]} -gt 0 || "$ENABLE_TRAFFIC_ANALYSIS_PLOT" == "1" ) ]]; then
    NO_SUMMARY_DATA="0"
  fi
fi

if [[ "$PLOT_ONLY" == "1" && ${#run_bms[@]} -eq 0 ]]; then
  # The pipeline still needs a BM list to construct plot commands, although
  # --plot-only prevents this list from being scheduled for simulation.
  if [[ ${#plot_bms[@]} -gt 0 ]]; then
    run_bms=("${plot_bms[@]}")
  elif [[ "$ENABLE_TRAFFIC_ANALYSIS_PLOT" == "1" ]]; then
    run_bms=("${baseline_bms[@]}")
  fi
fi

if [[ ${#run_bms[@]} -eq 0 ]]; then
  if [[ "$PLOT_ONLY" == "1" ]]; then
    echo "--plot-only requires at least one --enable-*-plot option" >&2
  else
    echo "the selected simulation groups have no BMs to run" >&2
  fi
  exit 1
fi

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
    bm_name=$(normalize_bm_name "$bm_name")
    bm_name=$(bm_profile_name "$bm_name")
    validate_profile "$bm_profile"
    if [[ "$bm_profile" == "default" || "$bm_profile" == "8qos" ]]; then
      echo "--bm-profiles values must be dt-8, dt-4, or dt-2: $entry" >&2
      exit 1
    fi
    BM_PROFILE["$bm_name"]="$bm_profile"
  done
fi

for bm in "${run_bms[@]}"; do
  profile_bm=$(bm_profile_name "$bm")
  if [[ -z "${BM_PROFILE[$profile_bm]+x}" ]]; then
    echo "--bm-profiles missing profile for selected BM: $bm" >&2
    exit 1
  fi
done

if [[ ${#profiles[@]} -eq 0 ]]; then
  echo "profile selection is empty" >&2
  exit 1
fi

bms=("${run_bms[@]}")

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
  printf '[info] experiment=pcap-trace run_group=unified enable_baseline=%s enable_ablation=%s enable_themis_varients=%s enable_baseline_plot=%s enable_ablation_plot=%s enable_themis_varients_plot=%s topology_yaml=%s profiles=%s baseline_bms=%s ablation_bms=%s themis_varients_bms=%s run_bms=%s plot_bms=%s link_gbps=%s load_percent=%s:%s:%s port_count=%s segment_us=%s segments_per_trace=%s input_bin_us=%s flow_start_mode=%s flow_start_mean_us=%s aggregate=%s tracing=%s enable_traffic_analysis_plot=%s summary_parallel=%s plot_parallel=%s destination_key=%s ecmp_width=%s result_base=%s destination_dir=%s\n' \
    "$ENABLE_BASELINE" \
    "$ENABLE_ABLATION" \
    "$ENABLE_THEMIS_VARIENTS" \
    "$ENABLE_BASELINE_PLOT" \
    "$ENABLE_ABLATION_PLOT" \
    "$ENABLE_THEMIS_VARIENTS_PLOT" \
    "$TOPOLOGY_YAML" \
    "$(join_csv "${profiles[@]}")" \
    "$(join_csv "${baseline_bms[@]}")" \
    "$(join_csv "${ablation_bms[@]}")" \
    "$(join_csv "${themis_varients_bms[@]}")" \
    "$(join_csv "${run_bms[@]}")" \
    "$(join_csv "${plot_bms[@]}")" \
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
    "$ENABLE_TRAFFIC_ANALYSIS_PLOT" \
    "$SUMMARY_PARALLEL" \
    "$PLOT_PARALLEL" \
    "$DESTINATION_KEY" \
    "$ECMP_WIDTH" \
    "$RUN_ROOT" \
    "$destination_result_dir"
}

topology_id() {
  local name="${TOPOLOGY_YAML##*/}"
  name="${name%.yaml}"
  name="${name%.yml}"
  printf '%s' "$name"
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
    profile_bm=$(bm_profile_name "$bm")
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

profile_run_root() {
  local profile="$1"

  if [[ "$profile" == "default" ]]; then
    printf '%s' "$RUN_ROOT"
  else
    printf '%s/profile-%s' "$RUN_ROOT" "$profile"
  fi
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
    "--plot-parallel" "$PLOT_PARALLEL"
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

  # A single unified simulation run can feed each independently requested
  # plotting view.  Plot views are intentionally kept separate from --bm so
  # an existing summary can be plotted without scheduling another simulation.
  if [[ "$ENABLE_BASELINE_PLOT" == "1" ]]; then
    cmd+=("--enable-baseline-plot")
    cmd+=("--plot-view" "baseline=$(join_csv "${baseline_bms[@]}")")
  fi
  if [[ "$ENABLE_ABLATION_PLOT" == "1" ]]; then
    cmd+=("--enable-ablation-plot")
    cmd+=("--plot-view" "ablation=$(join_csv "${ablation_bms[@]}")")
  fi
  if [[ "$ENABLE_THEMIS_VARIENTS_PLOT" == "1" ]]; then
    cmd+=("--enable-themis-varients-plot")
    cmd+=("--plot-view" "themis-varients=$(join_csv "${themis_varients_bms[@]}")")
  fi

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
  if [[ "$ENABLE_TRAFFIC_ANALYSIS_PLOT" == "1" ]]; then
    cmd+=("--enable-traffic-analysis-plot")
  fi
  if [[ "$AGGREGATE" == "1" ]]; then
    cmd+=("--aggregate")
  fi
  if [[ "$PROGRESS" == "1" ]]; then
    cmd+=("--progress")
  fi
  if [[ "$DRY_RUN" == "1" ]]; then
    cmd+=("--dry-run")
  fi
  if [[ "$NO_SUMMARY_DATA" == "1" ]]; then
    cmd+=("--no-summary-data")
  fi
  if [[ "$PLOT_ONLY" == "1" ]]; then
    cmd+=("--plot-only")
  fi
  if [[ "$FORCE_RERUN" == "1" ]]; then
    cmd+=("--force-rerun")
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

  # Keep the driver in this shell so INT/TERM can reach the simulation batch.
  local display_fd display_pid status=0
  exec {display_fd}> >(
    tee -a "$log_file" |
      awk '
        /^\[failed\]/ { print > "/dev/stderr" }
        /^\[stage:/ && $1 != "[stage:pipeline]" {
          printf "%s %s %s", $1, $2, $4
          for (i = 1; i <= NF; i++)
            if ($i ~ /^elapsed_s=/) printf " %s", $i
          printf "\n"
          fflush()
        }'
  ) || return 1
  display_pid=$!
  run_simulation_driver "${cmd[@]}" </dev/null >&"$display_fd" 2>&1 || status=$?
  exec {display_fd}>&-
  wait "$display_pid" || status=1
  if (( status == 0 )); then
    printf '[done] group=%s scenario=%s\n' "$run_group" "$scenario" >>"$log_file"
    return 0
  fi

  printf '[fail] group=%s scenario=%s\n' "$run_group" "$scenario" >>"$log_file"
  return 1
}

generate_traces() {
  local trace_root="$1"
  local log_file="$RUN_ROOT/logs/trace-generation.log"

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
topology_name=$(topology_id)
for profile in "${profiles[@]}"; do
  profile_output_root=$(profile_run_root "$profile")
  build_logs+=("$profile_output_root/$(scenario_config_dir_name)/$destination_result_dir/logs/build.log")
done
primary_build_log="${build_logs[0]}"
mkdir -p "$(dirname "$primary_build_log")"
build_failed=0

if [[ "$PLOT_ONLY" == "1" ]]; then
  binary="$BINARY_DIR/ns3.37-${PROGRAM}-optimized"
elif [[ "$DRY_RUN" != "1" ]]; then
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

if [[ "$PLOT_ONLY" != "1" ]]; then
  for build_log in "${build_logs[@]:1}"; do
    mkdir -p "$(dirname "$build_log")"
    cp -- "$primary_build_log" "$build_log"
  done
fi

if [[ "$build_failed" == "1" ]]; then
  exit 1
fi
if [[ "$PLOT_ONLY" != "1" && "$DRY_RUN" != "1" ]]; then
  binary=$(resolve_binary "$PROGRAM")
fi

if [[ "$SKIP_GENERATE" == "0" && -n "${TRACE_ROOT:-}" ]]; then
  generate_traces "$TRACE_ROOT"
fi

all_pipelines_started_at="$EPOCHREALTIME"
print_terminal_stage "all-pipelines" "unified" "start"
for profile in "${profiles[@]}"; do
  scenario="star-sim-backbone-trace-${topology_name}-${profile}"
  enable_8qos=$(enable_8qos_for_profile "$profile")
  sim_output_root=$(profile_run_root "$profile")
  run_group="unified"
  bm_default_profile_map=$(bm_default_traffic_class_map_for_profile "$profile")
  log_file="$sim_output_root/$(scenario_config_dir_name)/$destination_result_dir/logs/pipeline-$run_group.log"

  if ! run_pipeline "$scenario" "$binary" "$log_file" "$sim_output_root" "$TRACE_ROOT" "$TOPOLOGY_YAML" "$enable_8qos" "$bm_default_profile_map" "$run_group" "$PARALLEL"; then
    print_terminal_stage "all-pipelines" "unified" "failed" \
      "$(stage_elapsed_s "$all_pipelines_started_at")" >&2
    exit 1
  fi
done

print_terminal_stage "all-pipelines" "unified" "done" \
  "$(stage_elapsed_s "$all_pipelines_started_at")"
