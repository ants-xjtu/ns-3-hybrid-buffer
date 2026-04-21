#!/usr/bin/env bash

set -euo pipefail
shopt -s nullglob

REPO_ROOT=$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)
PIPELINE_SCRIPT="$REPO_ROOT/examples/hybrid-buffer/tools/run_relative_udp_pipeline.py"
TRACE_SCRIPT="$REPO_ROOT/examples/hybrid-buffer/tools/batch_sample_single_node_backbone_segments.py"
DEFAULT_INPUT=""
RESULT_BASE="$REPO_ROOT/results/star-sim-backbone-tests/relative-udp-variants"
TRACE_ROOT="$REPO_ROOT/results"
RUN_ROOT="$RESULT_BASE/runs"
BINARY_DIR="$REPO_ROOT/build/examples/hybrid-buffer"
INPUT="$DEFAULT_INPUT"
CAPACITIES="4MB 8MB 16MB"
PROFILES="8qos dt-8 dt-4 dt-2"
BMS="dt-evict bbm occamy pushout themis"
START_GBPS="30"
END_GBPS="90"
STEP_GBPS="10"
NUM_SEGMENTS="32"
SEGMENT_US="1000"
INPUT_BIN_US="10"
SCALE_WINDOW_US="1000"
MIN_TOTAL_BYTES="1"
SEED="11"
JOBS="35"
PARALLEL="2"
PORT_COUNT="32"
LINK_DELAY_US="1"
MTU="1000"
PKT_SIZE="972"
HOST_QUEUE_MB="64"
DRAIN_GUARD_US="10000"
ENABLE_TRACING="1"
PROGRESS="0"
SKIP_GENERATE="1"
DRY_RUN="0"

usage() {
  cat <<EOF
usage: $0 [options]

Generate relative-UDP traces once, then run all selected backbone scenario variants by reusing
examples/hybrid-buffer/tools/run_relative_udp_pipeline.py underneath.

Options:
  --input FILE              Wide backbone CSV input. Only used when --skip-generate=0.
  --result-base DIR         Root for traces and per-scenario outputs. Default: $RESULT_BASE
  --trace-root DIR          Shared generated trace root consumed by run_relative_udp_pipeline.py. Default: $TRACE_ROOT
  --run-root DIR            Root for per-scenario simulation outputs. Default: $RUN_ROOT
  --binary-dir DIR          Directory containing built scenario binaries. Default: $BINARY_DIR
  --capacities "LIST"       Space-separated capacities: 4MB 8MB 16MB. Default: "$CAPACITIES"
  --profiles "LIST"         Space-separated profiles: 8qos dt-8 dt-4 dt-2. Default: "$PROFILES"
  --bm "LIST"               Space-separated buffer managers. Default: "$BMS"
  --start-gbps N            Inclusive start bandwidth. Default: $START_GBPS
  --end-gbps N              Inclusive end bandwidth. Default: $END_GBPS
  --step-gbps N             Bandwidth step. Default: $STEP_GBPS
  --num-segments N          Number of sampled segments. Default: $NUM_SEGMENTS
  --segment-us N            Segment duration in microseconds. Default: $SEGMENT_US
  --input-bin-us N          Input bin size in microseconds. Default: $INPUT_BIN_US
  --scale-window-us N       Scaling window in microseconds. Default: $SCALE_WINDOW_US
  --min-total-bytes N       Minimum bytes per sampled segment. Default: $MIN_TOTAL_BYTES
  --seed N                  Sampling seed. Default: $SEED
  --jobs N                  Parallel jobs inside each scenario pipeline. Default: $JOBS
  --parallel N              Number of scenario pipelines to run concurrently. Default: $PARALLEL
  --port-count N            Number of star ports / hosts. Default: $PORT_COUNT
  --link-delay-us N         One-way link delay. Default: $LINK_DELAY_US
  --mtu BYTES               Link MTU. Default: $MTU
  --pkt-size BYTES          UDP payload size. Default: $PKT_SIZE
  --host-queue-mb MB        Sender host queue size. Default: $HOST_QUEUE_MB
  --drain-guard-us N        Extra drain time after the last event. Default: $DRAIN_GUARD_US
  --enable-tracing 0|1      Enable scenario tracing and postprocess. Default: $ENABLE_TRACING
  --progress 0|1            Pass progress output to trace generation. Default: $PROGRESS
  --skip-generate 0|1       Reuse existing traces in --trace-root. Default: $SKIP_GENERATE
  --dry-run                 Print commands without executing them.
  -h, --help                Show this help.

Examples:
  $0 --trace-root /path/to/generated-traces
  $0 --trace-root /path/to/generated-traces --parallel 2 --jobs 3
  $0 --trace-root /path/to/generated-traces --capacities "4MB 8MB" --profiles "8qos dt-8" --bm "dt-evict themis"
EOF
}

validate_capacity() {
  case "$1" in
    4MB|8MB|16MB) ;;
    *)
      echo "unsupported capacity: $1" >&2
      exit 1
      ;;
  esac
}

validate_profile() {
  case "$1" in
    8qos|dt-8|dt-4|dt-2) ;;
    *)
      echo "unsupported profile: $1" >&2
      exit 1
      ;;
  esac
}

validate_bm() {
  case "$1" in
    dt-evict|bbm|occamy|pushout|dt-spill|themis) ;;
    *)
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
    --result-base)
      RESULT_BASE="$2"
      TRACE_ROOT="$RESULT_BASE/traces"
      RUN_ROOT="$RESULT_BASE/runs"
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
    --bm)
      BMS="$2"
      shift 2
      ;;
    --start-gbps)
      START_GBPS="$2"
      shift 2
      ;;
    --end-gbps)
      END_GBPS="$2"
      shift 2
      ;;
    --step-gbps)
      STEP_GBPS="$2"
      shift 2
      ;;
    --num-segments)
      NUM_SEGMENTS="$2"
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
    --jobs)
      JOBS="$2"
      shift 2
      ;;
    --parallel)
      PARALLEL="$2"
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

for required in "$PIPELINE_SCRIPT" "$TRACE_SCRIPT"; do
  if [[ ! -f "$required" ]]; then
    echo "required script does not exist: $required" >&2
    exit 1
  fi
done

if [[ ! -d "$BINARY_DIR" ]]; then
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

for numeric_name in START_GBPS END_GBPS STEP_GBPS NUM_SEGMENTS SEGMENT_US INPUT_BIN_US SCALE_WINDOW_US MIN_TOTAL_BYTES SEED JOBS PARALLEL PORT_COUNT LINK_DELAY_US MTU PKT_SIZE HOST_QUEUE_MB DRAIN_GUARD_US; do
  numeric_value="${!numeric_name}"
  if ! [[ "$numeric_value" =~ ^[0-9]+$ ]] || [[ "$numeric_value" -lt 1 ]]; then
    echo "${numeric_name,,} must be a positive integer" >&2
    exit 1
  fi
done

if [[ "$END_GBPS" -lt "$START_GBPS" ]]; then
  echo "--end-gbps must be >= --start-gbps" >&2
  exit 1
fi

if [[ "$SKIP_GENERATE" == "0" ]]; then
  if [[ -z "$INPUT" ]]; then
    echo "--input is required when --skip-generate=0" >&2
    exit 1
  fi
  if [[ ! -f "$INPUT" ]]; then
    echo "input CSV does not exist: $INPUT" >&2
    exit 1
  fi
else
  if [[ ! -d "$TRACE_ROOT" ]]; then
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

bms=()
for bm in $BMS; do
  validate_bm "$bm"
  bms+=("$bm")
done

if [[ ${#capacities[@]} -eq 0 || ${#profiles[@]} -eq 0 || ${#bms[@]} -eq 0 ]]; then
  echo "scenario or algorithm selection is empty" >&2
  exit 1
fi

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

declare -A PID_TO_SCENARIO=()
declare -A PID_TO_LOG=()

drain_running_jobs() {
  local pid=""
  for pid in "${!PID_TO_SCENARIO[@]}"; do
    kill "$pid" 2>/dev/null || true
  done
}

trap 'drain_running_jobs' INT TERM

run_pipeline() {
  local scenario="$1"
  local binary="$2"
  local log_file="$3"
  local sim_output_root="$4"

  local bm_csv
  bm_csv=$(join_csv "${bms[@]}")

  local cmd=(
    python3
    -u
    "$PIPELINE_SCRIPT"
    "--results-root" "$TRACE_ROOT"
    "--sim-output-root" "$sim_output_root"
    "--binary" "$binary"
    "--start-gbps" "$START_GBPS"
    "--end-gbps" "$END_GBPS"
    "--step-gbps" "$STEP_GBPS"
    "--num-segments" "$NUM_SEGMENTS"
    "--segment-us" "$SEGMENT_US"
    "--input-bin-us" "$INPUT_BIN_US"
    "--scale-window-us" "$SCALE_WINDOW_US"
    "--min-total-bytes" "$MIN_TOTAL_BYTES"
    "--seed" "$SEED"
    "--jobs" "$JOBS"
    "--port-count" "$PORT_COUNT"
    "--link-delay-us" "$LINK_DELAY_US"
    "--mtu" "$MTU"
    "--pkt-size" "$PKT_SIZE"
    "--host-queue-mb" "$HOST_QUEUE_MB"
    "--drain-guard-us" "$DRAIN_GUARD_US"
    "--bm" "$bm_csv"
    "--skip-generate"
  )

  if [[ "$INPUT" != "" ]]; then
    cmd+=("--input" "$INPUT")
  fi
  if [[ "$ENABLE_TRACING" == "1" ]]; then
    cmd+=("--enable-tracing")
  fi
  if [[ "$PROGRESS" == "1" ]]; then
    cmd+=("--progress")
  fi
  if [[ "$DRY_RUN" == "1" ]]; then
    cmd+=("--dry-run")
  fi

  printf '[run] %s\n' "$scenario"
  printf '  %q' "${cmd[@]}"
  printf '\n'

  if [[ "$DRY_RUN" == "1" ]]; then
    return 0
  fi

  mkdir -p "$sim_output_root"
  (
    set -euo pipefail
    "${cmd[@]}"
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
generate_traces() {
  local cmd=(
    python3
    -u
    "$TRACE_SCRIPT"
    "--input" "$INPUT"
    "--results-root" "$TRACE_ROOT"
    "--start-gbps" "$START_GBPS"
    "--end-gbps" "$END_GBPS"
    "--step-gbps" "$STEP_GBPS"
    "--num-segments" "$NUM_SEGMENTS"
    "--segment-us" "$SEGMENT_US"
    "--input-bin-us" "$INPUT_BIN_US"
    "--scale-window-us" "$SCALE_WINDOW_US"
    "--min-total-bytes" "$MIN_TOTAL_BYTES"
    "--seed" "$SEED"
  )

  if [[ "$PROGRESS" == "1" ]]; then
    cmd+=("--progress")
  fi
  if [[ "$DRY_RUN" == "1" ]]; then
    cmd+=("--dry-run")
  fi

  printf '[generate]\n'
  printf '  %q' "${cmd[@]}"
  printf '\n'

  if [[ "$DRY_RUN" == "1" ]]; then
    return 0
  fi

  mkdir -p "$TRACE_ROOT"
  "${cmd[@]}"
}

scenario_count=0
bandwidth_count=$(( (END_GBPS - START_GBPS) / STEP_GBPS + 1 ))
run_count=$(( ${#capacities[@]} * ${#profiles[@]} * ${#bms[@]} * bandwidth_count ))

if [[ "$SKIP_GENERATE" == "0" ]]; then
  generate_traces
fi

for capacity in "${capacities[@]}"; do
  for profile in "${profiles[@]}"; do
    scenario="star-sim-test-relative-udp-${capacity}-${profile}"
    binary=$(resolve_binary "$scenario")
    log_file="$RUN_ROOT/$scenario/pipeline.log"
    sim_output_root="$RUN_ROOT/$scenario"
    run_pipeline "$scenario" "$binary" "$log_file" "$sim_output_root"
    scenario_count=$((scenario_count + 1))

    while [[ ${#PID_TO_SCENARIO[@]} -ge $PARALLEL ]]; do
      wait_for_one
    done
  done
done

while [[ ${#PID_TO_SCENARIO[@]} -gt 0 ]]; do
  wait_for_one
done

printf '[summary] launched %d scenario pipeline(s), %d total ns-3 runs\n' "$scenario_count" "$run_count"
