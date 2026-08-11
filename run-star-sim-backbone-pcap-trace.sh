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
COMPARISON_BMS="dt bbm occamy pushout themis"
ABLATION_BMS="dt dt-spill dt-bandwidth-aware dt-proactive bbm bbm-reactive bbm-pushout bbm-bandwidth-agnostic"
RUN_MODE="comparison"
BM_PROFILES="dt-sram=dt-2,dt=dt-2,bbm=dt-2,bbm-reactive=dt-2,bbm-pushout=dt-2,bbm-bandwidth-agnostic=dt-2,bbm-no-bandwidth=dt-2,occamy=dt-8,pushout=dt-2,dt-spill=dt-2,dt-bandwidth-aware=dt-2,dt-proactive=dt-2,themis=dt-2"
LINK_GBPS="100"
START_LOAD_PERCENT="20"
END_LOAD_PERCENT="90"
STEP_LOAD_PERCENT="10"
NUM_SEGMENTS="32"
SEGMENTS_PER_TRACE="1"
SEGMENT_US="1000"
INPUT_BIN_US="10"
SCALE_WINDOW_US="1000"
MIN_TOTAL_BYTES="1"
SEED="11"
PARALLEL="35"
PORT_COUNT="64"
LINK_DELAY_US="1"
MTU="1024"
PKT_SIZE="996"
HOST_QUEUE_MB="64"
DRAIN_GUARD_US="10000"
ENABLE_TRACING="1"
POSTPROCESS="${POSTPROCESS:-0}"
AUTO_SUMMARY="0"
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
  --result-base DIR         Root for per-scenario outputs. Default: $RESULT_BASE
  --trace-root DIR          Trace root shared by pcap-trace scenarios. Default: $TRACE_ROOT
  --run-root DIR            Root for per-scenario simulation outputs. Default: $RUN_ROOT
  --binary-dir DIR          Directory containing built scenario binaries. Default: $BINARY_DIR
  --capacities "LIST"       Space-separated scenarios: sram256MB sram32MB-dram8GB. Default: "$CAPACITIES"
  --profiles "LIST"         Space-separated profiles: default 8qos dt-8 dt-4 dt-2. Default: "$PROFILES"
  --run-mode MODE           comparison, ablation, or all. Default: $RUN_MODE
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
  --parallel N              Maximum concurrent runs in comparison/ablation mode. In all mode,
                            every BM x load task is started concurrently. Default: $PARALLEL
  --port-count N            Number of star ports / hosts. Default: $PORT_COUNT
  --link-delay-us N         One-way link delay. Default: $LINK_DELAY_US
  --mtu BYTES               Link MTU. Default: $MTU
  --pkt-size BYTES          UDP payload size. Default: $PKT_SIZE
  --host-queue-mb MB        Sender host queue size. Default: $HOST_QUEUE_MB
  --drain-guard-us N        Extra drain time after the last event. Default: $DRAIN_GUARD_US
  --topology-sram256mb FILE           Topology YAML for pure 256MB SRAM scenario. Default: $TOPOLOGY_SRAM256MB
  --topology-sram32mb-dram8gb FILE  Topology YAML for 32MB SRAM + 8GB DRAM scenario. Default: $TOPOLOGY_SRAM32MB_DRAM8GB
  --enable-tracing 0|1      Enable scenario tracing and postprocess. Default: $ENABLE_TRACING
  --postprocess 0|1         Split traces, render plots, and summarize runs after simulation. Default: $POSTPROCESS
  --auto-summary             Automatically render summary plots after simulations complete.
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

validate_bm() {
  case "$1" in
    dt-sram|dt|bbm|bbm-reactive|bbm-pushout|bbm-bandwidth-agnostic|bbm-no-bandwidth|occamy|pushout|dt-spill|dt-bandwidth-aware|dt-proactive|themis) ;;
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

for numeric_name in LINK_GBPS START_LOAD_PERCENT END_LOAD_PERCENT STEP_LOAD_PERCENT NUM_SEGMENTS SEGMENTS_PER_TRACE SEGMENT_US INPUT_BIN_US SCALE_WINDOW_US MIN_TOTAL_BYTES SEED PARALLEL PORT_COUNT LINK_DELAY_US MTU PKT_SIZE HOST_QUEUE_MB DRAIN_GUARD_US; do
  numeric_value="${!numeric_name}"
  if ! [[ "$numeric_value" =~ ^[0-9]+$ ]] || [[ "$numeric_value" -lt 1 ]]; then
    echo "${numeric_name,,} must be a positive integer" >&2
    exit 1
  fi
done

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
    if [[ "$requested_profile" == "default" ]]; then
      resolved_profile="${BM_PROFILE[$bm]}"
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
    "--port-count" "$PORT_COUNT"
    "--link-delay-us" "$LINK_DELAY_US"
    "--mtu" "$MTU"
    "--pkt-size" "$PKT_SIZE"
    "--host-queue-mb" "$HOST_QUEUE_MB"
    "--drain-guard-us" "$DRAIN_GUARD_US"
    "--bm" "$bm_csv"
    "--skip-generate"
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
  if [[ "$ENABLE_TRACING" == "1" ]]; then
    cmd+=("--enable-tracing")
  fi
  if [[ "$AUTO_SUMMARY" == "1" ]]; then
    cmd+=("--auto-summary")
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

  printf '[run] %s\n' "$scenario"
  printf '  %q' "${cmd[@]}"
  printf '\n'

  if [[ "$DRY_RUN" == "1" ]]; then
    return 0
  fi

  mkdir -p "$(dirname "$log_file")"
  if (
    set -euo pipefail
    "${cmd[@]}"
  ) >"$log_file" 2>&1; then
    printf '[done] %s\n' "$scenario"
    return 0
  fi

  printf '[fail] %s\n' "$scenario" >&2
  printf '  log: %s\n' "$log_file" >&2
  return 1
}

generate_traces() {
  local trace_root="$1"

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

  mkdir -p "$trace_root"
  "${cmd[@]}"
}

scenario_count=0
bandwidth_count=$(( (END_LOAD_PERCENT - START_LOAD_PERCENT) / STEP_LOAD_PERCENT + 1 ))
run_count=0

if [[ "$DRY_RUN" != "1" ]]; then
  (cd "$REPO_ROOT" && ./ns3 build "$PROGRAM")
  binary=$(resolve_binary "$PROGRAM")
else
  binary="$BINARY_DIR/ns3.37-${PROGRAM}-optimized"
fi

if [[ "$SKIP_GENERATE" == "0" && -n "${TRACE_ROOT:-}" ]]; then
  generate_traces "$TRACE_ROOT"
fi

for capacity in "${capacities[@]}"; do
  for profile in "${profiles[@]}"; do
    scenario="star-sim-backbone-trace-${capacity}-${profile}"
    topology_yaml=$(topology_yaml_for_capacity "$capacity")
    enable_8qos=$(enable_8qos_for_profile "$profile")
    sim_output_root="$RUN_ROOT/$scenario"
    pipeline_pids=()
    pipeline_groups=()
    pipeline_logs=()

    for run_group in "${run_groups[@]}"; do
      case "$run_group" in
        comparison)
          bms=("${comparison_bms[@]}")
          ;;
        ablation)
          bms=("${ablation_bms[@]}")
          ;;
      esac

      group_task_count=$(( ${#bms[@]} * bandwidth_count ))
      pipeline_parallel="$PARALLEL"
      if [[ "$RUN_MODE" == "all" ]]; then
        pipeline_parallel="$group_task_count"
      fi
      bm_default_profile_map=$(bm_default_traffic_class_map_for_profile "$profile")
      log_file="$sim_output_root/$(scenario_config_dir_name)/$run_group/pipeline.log"

      printf '[mode] %s (bm: %s, parallel: %s)\n' "$run_group" "${bms[*]}" "$pipeline_parallel"
      (
        run_pipeline "$run_group/$scenario" "$binary" "$log_file" "$sim_output_root" "$TRACE_ROOT" "$topology_yaml" "$enable_8qos" "$bm_default_profile_map" "$run_group" "$pipeline_parallel"
      ) &
      pipeline_pids+=("$!")
      pipeline_groups+=("$run_group")
      pipeline_logs+=("$log_file")
      scenario_count=$((scenario_count + 1))
      run_count=$((run_count + group_task_count))
    done

    pipeline_failed=0
    for index in "${!pipeline_pids[@]}"; do
      if ! wait "${pipeline_pids[$index]}"; then
        printf '[fail] %s/%s\n' "${pipeline_groups[$index]}" "$scenario" >&2
        printf '  log: %s\n' "${pipeline_logs[$index]}" >&2
        pipeline_failed=1
      fi
    done
    if [[ "$pipeline_failed" -ne 0 ]]; then
      exit 1
    fi
  done
done

printf '[summary] completed %d scenario pipeline(s), %d total ns-3 runs\n' "$scenario_count" "$run_count"
