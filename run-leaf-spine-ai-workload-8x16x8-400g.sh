#!/usr/bin/env bash

set -euo pipefail

ROOT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
TOPOLOGY_NAME="8x16x8-400g"
TOPOLOGY_YAML="${ROOT_DIR}/examples/hybrid-buffer/leaf-spine-ai-workload/scenarios/topology400GLeafSpine8x16x8.yaml"
RESULTS_ROOT="${ROOT_DIR}/results/leaf-spine-ai-workload/${TOPOLOGY_NAME}"
PROGRAM="hybrid-buffer-test-leaf-spine-ai-workload"
BINARY_PATH_OPTIMIZED="${ROOT_DIR}/build/examples/hybrid-buffer/ns3.37-${PROGRAM}-optimized"
BINARY_PATH_DEFAULT="${ROOT_DIR}/build/examples/hybrid-buffer/ns3.37-${PROGRAM}-default"
DEFAULT_WORKLOADS="alltoallv"
DEFAULT_GROUP_MODE_LIST="leaf-balanced64"
DEFAULT_MESSAGE_SIZE_MB="32 64 128 256"
DEFAULT_NUM_ROUNDS="1"
DEFAULT_ALLTOALLV_SKEW="0.8"
DEFAULT_ENABLE_TRACING="0"
DEFAULT_BM_PROFILE_LABELS="0"
DEFAULT_MAX_PARALLEL="16"
SUPPORTED_BASE_BMS="dt-sram dt dt-evict dt-spill dt-bandwidth-aware dt-proactive bbm bbm-reactive bbm-pushout bbm-bandwidth-agnostic bbm-no-bandwidth occamy pushout themis"
LIST_BMS=0

usage() {
  cat <<EOF
Usage: $(basename "$0") [options]

Options:
  --workloads VALUE             Space-separated workloads. Default: ${DEFAULT_WORKLOADS}
  --message-size-mb VALUE       Message sizes in MiB. Default: "${DEFAULT_MESSAGE_SIZE_MB}"
  --bms VALUE                   Space-separated BMs to run, e.g. "dt bbm-reactive themis-sbm-o8-i0p75".
                                Default: dt-sram. Themis SBM uses themis-sbm-o<OUT>-i<IN>,
                                with p for decimal points and OUT > IN > 0.
  --bm-profiles VALUE           Per-BM threshold profile map, e.g. "dt=dt-2,occamy=dt-8"
  --rdma-data-tc VALUE          Override RDMA data traffic class for all BMs, e.g. 7
  --leaf-bms VALUE              Leaf buffer managers for layered BM runs
  --spine-bms VALUE             Spine buffer managers for layered BM runs
  --group-mode VALUE            One group mode, overriding the group mode list
  --group-mode-list VALUE       Space-separated group modes. Default: ${DEFAULT_GROUP_MODE_LIST}
  --num-rounds VALUE            Number of workload rounds. Default: ${DEFAULT_NUM_ROUNDS}
  --stop-time-ms VALUE          Simulation stop time in ms
  --measure-window-us VALUE     MMU sampling window in us
  --progress-interval-us VALUE  Progress log interval in us
  --rdma-window-bdps VALUE      RDMA window in BDPs
  --alltoallv-skew VALUE        AllToAllV Zipfian skew alpha. Default: ${DEFAULT_ALLTOALLV_SKEW}
  --enable-tracing VALUE        Enable MMU statistics tracing, 0 or 1. Default: ${DEFAULT_ENABLE_TRACING}
                                FCT/JCT and drop diagnostics stay enabled.
  --bm-profile-labels VALUE     Append threshold profile/TC to output BM labels, 0 or 1. Default: ${DEFAULT_BM_PROFILE_LABELS}
  --rdma-initial-rate VALUE     Optional RDMA initial rate, e.g. 400Gbps
  --list-bms                    Print supported base BMs and Themis SBM syntax, then exit
  --max-parallel VALUE          Maximum parallel simulations. Default: ${DEFAULT_MAX_PARALLEL}
  --parallel VALUE              Alias for --max-parallel
  -h, --help                    Show this help

Command-line options override environment variables with the same meaning.
EOF
}

require_value() {
  local option="$1"
  local value="${2:-}"
  if [[ -z "${value}" || "${value}" == --* ]]; then
    echo "Missing value for ${option}" >&2
    exit 1
  fi
}

while (($#)); do
  case "$1" in
    --workloads)
      require_value "$1" "${2:-}"
      WORKLOADS="$2"
      shift 2
      ;;
    --workloads=*)
      WORKLOADS="${1#*=}"
      shift
      ;;
    --message-size-mb)
      require_value "$1" "${2:-}"
      MESSAGE_SIZE_MB="$2"
      shift 2
      ;;
    --message-size-mb=*)
      MESSAGE_SIZE_MB="${1#*=}"
      shift
      ;;
    --bms)
      require_value "$1" "${2:-}"
      BMS="$2"
      shift 2
      ;;
    --bms=*)
      BMS="${1#*=}"
      shift
      ;;
    --bm-profiles)
      require_value "$1" "${2:-}"
      BM_PROFILES="$2"
      shift 2
      ;;
    --bm-profiles=*)
      BM_PROFILES="${1#*=}"
      shift
      ;;
    --rdma-data-tc)
      require_value "$1" "${2:-}"
      RDMA_DATA_TC="$2"
      shift 2
      ;;
    --rdma-data-tc=*)
      RDMA_DATA_TC="${1#*=}"
      shift
      ;;
    --leaf-bms)
      require_value "$1" "${2:-}"
      LEAF_BMS="$2"
      shift 2
      ;;
    --leaf-bms=*)
      LEAF_BMS="${1#*=}"
      shift
      ;;
    --spine-bms)
      require_value "$1" "${2:-}"
      SPINE_BMS="$2"
      shift 2
      ;;
    --spine-bms=*)
      SPINE_BMS="${1#*=}"
      shift
      ;;
    --group-mode)
      require_value "$1" "${2:-}"
      GROUP_MODE="$2"
      shift 2
      ;;
    --group-mode=*)
      GROUP_MODE="${1#*=}"
      shift
      ;;
    --group-mode-list)
      require_value "$1" "${2:-}"
      GROUP_MODE_LIST="$2"
      shift 2
      ;;
    --group-mode-list=*)
      GROUP_MODE_LIST="${1#*=}"
      shift
      ;;
    --num-rounds)
      require_value "$1" "${2:-}"
      NUM_ROUNDS="$2"
      shift 2
      ;;
    --num-rounds=*)
      NUM_ROUNDS="${1#*=}"
      shift
      ;;
    --stop-time-ms)
      require_value "$1" "${2:-}"
      STOP_TIME_MS="$2"
      shift 2
      ;;
    --stop-time-ms=*)
      STOP_TIME_MS="${1#*=}"
      shift
      ;;
    --measure-window-us)
      require_value "$1" "${2:-}"
      MEASURE_WINDOW_US="$2"
      shift 2
      ;;
    --measure-window-us=*)
      MEASURE_WINDOW_US="${1#*=}"
      shift
      ;;
    --progress-interval-us)
      require_value "$1" "${2:-}"
      PROGRESS_INTERVAL_US="$2"
      shift 2
      ;;
    --progress-interval-us=*)
      PROGRESS_INTERVAL_US="${1#*=}"
      shift
      ;;
    --rdma-window-bdps)
      require_value "$1" "${2:-}"
      RDMA_WINDOW_BDPS="$2"
      shift 2
      ;;
    --rdma-window-bdps=*)
      RDMA_WINDOW_BDPS="${1#*=}"
      shift
      ;;
    --alltoallv-skew)
      require_value "$1" "${2:-}"
      ALLTOALLV_SKEW="$2"
      shift 2
      ;;
    --alltoallv-skew=*)
      ALLTOALLV_SKEW="${1#*=}"
      shift
      ;;
    --enable-tracing)
      require_value "$1" "${2:-}"
      ENABLE_TRACING="$2"
      shift 2
      ;;
    --enable-tracing=*)
      ENABLE_TRACING="${1#*=}"
      shift
      ;;
    --bm-profile-labels)
      require_value "$1" "${2:-}"
      BM_PROFILE_LABELS="$2"
      shift 2
      ;;
    --bm-profile-labels=*)
      BM_PROFILE_LABELS="${1#*=}"
      shift
      ;;
    --rdma-initial-rate)
      require_value "$1" "${2:-}"
      RDMA_INITIAL_RATE="$2"
      shift 2
      ;;
    --rdma-initial-rate=*)
      RDMA_INITIAL_RATE="${1#*=}"
      shift
      ;;
    --list-bms)
      LIST_BMS=1
      shift
      ;;
    --max-parallel|--parallel)
      require_value "$1" "${2:-}"
      MAX_PARALLEL="$2"
      shift 2
      ;;
    --max-parallel=*|--parallel=*)
      require_value "${1%%=*}" "${1#*=}"
      MAX_PARALLEL="${1#*=}"
      shift
      ;;
    -h|--help)
      usage
      exit 0
      ;;
    *)
      echo "Unknown option: $1" >&2
      usage >&2
      exit 1
      ;;
  esac
done

read -r -a SUPPORTED_BASE_BM_LIST <<< "${SUPPORTED_BASE_BMS}"
declare -A SUPPORTED_BASE_BM_SET=()
for bm in "${SUPPORTED_BASE_BM_LIST[@]}"; do
  SUPPORTED_BASE_BM_SET["${bm}"]=1
done

if (( LIST_BMS )); then
  printf 'supported base BMs:\n'
  printf '%s\n' "${SUPPORTED_BASE_BM_LIST[@]}"
  printf 'parameterized Themis BM: themis-sbm-o<OUT>-i<IN>\n'
  printf '  use p for decimal points; values must satisfy OUT > IN > 0\n'
  exit 0
fi

validate_themis_bm() {
  local bm="$1"
  local swap_out swap_in
  if [[ ! "${bm}" =~ ^themis-sbm-o([0-9]+([p][0-9]+)?)-i([0-9]+([p][0-9]+)?)$ ]]; then
    return 1
  fi
  swap_out="${BASH_REMATCH[1]//p/.}"
  swap_in="${BASH_REMATCH[3]//p/.}"
  python3 - "${swap_out}" "${swap_in}" >/dev/null 2>&1 <<'PY'
import math
import sys

try:
    swap_out = float(sys.argv[1])
    swap_in = float(sys.argv[2])
except (ValueError, OverflowError):
    raise SystemExit(1)

if not math.isfinite(swap_out) or not math.isfinite(swap_in):
    raise SystemExit(1)
if swap_out <= 0 or swap_in <= 0 or swap_in >= swap_out:
    raise SystemExit(1)
PY
}

validate_bm_name() {
  local bm="${1,,}"
  if [[ -n "${SUPPORTED_BASE_BM_SET[${bm}]+x}" ]]; then
    return 0
  fi
  validate_themis_bm "${bm}"
}

parse_bm_list() {
  local option="$1"
  local value="$2"
  local output_array_name="$3"
  local -n output_array="${output_array_name}"
  local -a entries=()

  if [[ -z "${value//[[:space:]]/}" ]]; then
    echo "${option} must contain at least one BM" >&2
    exit 1
  fi
  read -r -a entries <<< "${value}"
  if [[ "${#entries[@]}" -eq 0 ]]; then
    echo "${option} must contain at least one BM" >&2
    exit 1
  fi

  declare -A seen=()
  output_array=()
  for bm_index in "${!entries[@]}"; do
    local bm="${entries[bm_index],,}"
    if ! validate_bm_name "${bm}"; then
      echo "Unsupported BM in ${option}: ${bm}" >&2
      echo "Use --list-bms to show supported base names and Themis syntax." >&2
      exit 1
    fi
    if [[ -n "${seen[${bm}]+x}" ]]; then
      echo "Duplicate BM in ${option}: ${bm}" >&2
      exit 1
    fi
    seen["${bm}"]=1
    output_array+=("${bm}")
  done
}

themis_alpha_for_bm() {
  local bm="$1"
  local side="$2"
  if [[ "${bm}" =~ ^themis-sbm-o([0-9]+([p][0-9]+)?)-i([0-9]+([p][0-9]+)?)$ ]]; then
    if [[ "${side}" == "out" ]]; then
      printf '%s\n' "${BASH_REMATCH[1]//p/.}"
    else
      printf '%s\n' "${BASH_REMATCH[3]//p/.}"
    fi
  else
    printf '<default>\n'
  fi
}

WORKLOADS_STR="${WORKLOADS:-${DEFAULT_WORKLOADS}}"
MESSAGE_SIZE_MB_STR="${MESSAGE_SIZE_MB:-${DEFAULT_MESSAGE_SIZE_MB}}"
read -r -a WORKLOADS <<< "${WORKLOADS_STR}"
read -r -a MESSAGE_SIZE_MB <<< "${MESSAGE_SIZE_MB_STR}"

if [[ -v BMS ]]; then
  BASE_BMS_STR="${BMS}"
else
  BASE_BMS_STR="dt-sram"
fi
HAS_LEAF_BMS=0
HAS_SPINE_BMS=0
LEAF_BMS_STR=""
SPINE_BMS_STR=""
if [[ -v LEAF_BMS ]]; then
  HAS_LEAF_BMS=1
  LEAF_BMS_STR="${LEAF_BMS}"
fi
if [[ -v SPINE_BMS ]]; then
  HAS_SPINE_BMS=1
  SPINE_BMS_STR="${SPINE_BMS}"
fi
USE_LAYER_BMS=0
BMS=()
LEAF_BMS=()
SPINE_BMS=()
BASE_BMS_LIST=()
parse_bm_list "--bms" "${BASE_BMS_STR}" BASE_BMS_LIST
if (( HAS_LEAF_BMS || HAS_SPINE_BMS )); then
  USE_LAYER_BMS=1
  if (( HAS_LEAF_BMS )); then
    parse_bm_list "--leaf-bms" "${LEAF_BMS_STR}" LEAF_BMS
  else
    LEAF_BMS=("${BASE_BMS_LIST[@]}")
  fi
  if (( HAS_SPINE_BMS )); then
    parse_bm_list "--spine-bms" "${SPINE_BMS_STR}" SPINE_BMS
  else
    SPINE_BMS=("${BASE_BMS_LIST[@]}")
  fi
else
  BMS=("${BASE_BMS_LIST[@]}")
fi

GROUP_MODES=()
GROUP_LABELS=()
if [[ -n "${GROUP_MODE:-}" ]]; then
  GROUP_MODES=("${GROUP_MODE}")
  GROUP_LABELS=("${GROUP_MODE}")
else
  GROUP_MODE_LIST_STR="${GROUP_MODE_LIST:-${DEFAULT_GROUP_MODE_LIST}}"
  read -r -a GROUP_MODES <<< "${GROUP_MODE_LIST_STR}"
  for group_mode in "${GROUP_MODES[@]}"; do
    if [[ -z "${group_mode}" ]]; then
      echo "Invalid GROUP_MODE_LIST entry: empty value" >&2
      exit 1
    fi
    GROUP_LABELS+=("${group_mode}")
  done
fi

NUM_ROUNDS="${NUM_ROUNDS:-${DEFAULT_NUM_ROUNDS}}"
STOP_TIME_MS="${STOP_TIME_MS:-1000}"
MEASURE_WINDOW_US="${MEASURE_WINDOW_US:-1}"
PROGRESS_INTERVAL_US="${PROGRESS_INTERVAL_US:-0}"
RDMA_WINDOW_BDPS="${RDMA_WINDOW_BDPS:-2}"
ALLTOALLV_SKEW="${ALLTOALLV_SKEW:-${DEFAULT_ALLTOALLV_SKEW}}"
BM_PROFILES_STR="${BM_PROFILES:-dt-sram=dt-2,dt=dt-2,bbm=dt-2,bbm-reactive=dt-2,bbm-pushout=dt-2,bbm-bandwidth-agnostic=dt-2,bbm-no-bandwidth=dt-2,occamy=dt-8,pushout=dt-2,dt-spill=dt-2,dt-bandwidth-aware=dt-2,dt-proactive=dt-2,themis=dt-2,themis-sbm-o16-i1=dt-2,themis-sbm-o16-i0p5=dt-2,themis-sbm-o16-i0p25=dt-2,themis-sbm-o16-i0p125=dt-2,themis-sbm-o8-i1=dt-2,themis-sbm-o8-i0p5=dt-2,themis-sbm-o8-i0p25=dt-2,themis-sbm-o8-i0p125=dt-2,themis-sbm-o4-i1=dt-2,themis-sbm-o4-i0p5=dt-2,themis-sbm-o4-i0p25=dt-2,themis-sbm-o4-i0p125=dt-2,themis-sbm-o2-i1=dt-2,themis-sbm-o2-i0p5=dt-2,themis-sbm-o2-i0p25=dt-2,themis-sbm-o2-i0p125=dt-2}"
RDMA_DATA_TC_STR="${RDMA_DATA_TC:-}"
ENABLE_TRACING="${ENABLE_TRACING-${DEFAULT_ENABLE_TRACING}}"
BM_PROFILE_LABELS="${BM_PROFILE_LABELS:-${DEFAULT_BM_PROFILE_LABELS}}"
RDMA_INITIAL_RATE="${RDMA_INITIAL_RATE:-}"
MAX_PARALLEL="${MAX_PARALLEL:-${DEFAULT_MAX_PARALLEL}}"

source "${ROOT_DIR}/examples/hybrid-buffer/tools/simulation_scheduler.sh"
MAX_PARALLEL=$(normalize_simulation_parallelism "$MAX_PARALLEL")

mkdir -p "${RESULTS_ROOT}"

cd "${ROOT_DIR}"

validate_bm_profile() {
  case "$1" in
    dt-8|dt-4|dt-2) ;;
    *)
      echo "Unsupported BM threshold profile: $1 (expected dt-8, dt-4, or dt-2)" >&2
      exit 1
      ;;
  esac
}

profile_to_rdma_data_tc() {
  local profile="$1"
  validate_bm_profile "${profile}"
  case "${profile}" in
    dt-8) echo 1 ;;
    dt-4) echo 4 ;;
    dt-2) echo 7 ;;
  esac
}

bm_profile_for() {
  local bm="$1"
  local entry key value
  local IFS=','
  for entry in ${BM_PROFILES_STR}; do
    if [[ "${entry}" != *=* ]]; then
      echo "Invalid BM profile entry: ${entry}" >&2
      exit 1
    fi
    key="${entry%%=*}"
    value="${entry#*=}"
    if [[ "${key}" == "${bm}" ]]; then
      validate_bm_profile "${value}"
      echo "${value}"
      return
    fi
  done
  echo "dt-2"
}

resolve_case_bm_profile() {
  local leaf_bm="$1"
  local spine_bm="$2"
  local leaf_profile spine_profile
  leaf_profile="$(bm_profile_for "${leaf_bm}")" || return 1
  spine_profile="$(bm_profile_for "${spine_bm}")" || return 1
  if [[ "${leaf_profile}" != "${spine_profile}" ]]; then
    echo "Layered BMs map to different threshold profiles (${leaf_bm}=${leaf_profile}, ${spine_bm}=${spine_profile}); using spine profile ${spine_profile} for RDMA data TC" >&2
  fi
  echo "${spine_profile}"
}

if [[ -n "${RDMA_DATA_TC_STR}" && ! "${RDMA_DATA_TC_STR}" =~ ^[0-7]$ ]]; then
  echo "--rdma-data-tc must be an integer in [0, 7], got ${RDMA_DATA_TC_STR}" >&2
  exit 1
fi

if [[ ! "${BM_PROFILE_LABELS}" =~ ^[01]$ ]]; then
  echo "--bm-profile-labels must be 0 or 1, got ${BM_PROFILE_LABELS}" >&2
  exit 1
fi

if [[ ! "${ENABLE_TRACING}" =~ ^[01]$ ]]; then
  echo "--enable-tracing must be 0 or 1, got ${ENABLE_TRACING}" >&2
  exit 1
fi

./ns3 build "${PROGRAM}"

if [[ -x "${BINARY_PATH_OPTIMIZED}" ]]; then
  BINARY_PATH="${BINARY_PATH_OPTIMIZED}"
elif [[ -x "${BINARY_PATH_DEFAULT}" ]]; then
  BINARY_PATH="${BINARY_PATH_DEFAULT}"
else
  echo "Expected built binary not found: ${BINARY_PATH_OPTIMIZED} or ${BINARY_PATH_DEFAULT}" >&2
  exit 1
fi

queue_case() {
  local workload="$1"
  local leaf_bm="$2"
  local spine_bm="$3"
  local message_size_mb="$4"
  local group_mode="$5"
  local group_label="$6"
  local message_size_bytes=$((message_size_mb * 1024 * 1024))
  local tag="${workload}-${group_label}-msg${message_size_mb}mb"
  if [[ "${workload}" == "alltoallv" ]]; then
    tag="${workload}-${group_label}-skew${ALLTOALLV_SKEW/./}-msg${message_size_mb}mb"
  fi

  local bm_profile rdma_data_tc profile_label
  if [[ -n "${RDMA_DATA_TC_STR}" ]]; then
    rdma_data_tc="${RDMA_DATA_TC_STR}"
    profile_label="tc${rdma_data_tc}"
  else
    bm_profile="$(resolve_case_bm_profile "${leaf_bm}" "${spine_bm}")" || return 1
    rdma_data_tc="$(profile_to_rdma_data_tc "${bm_profile}")" || return 1
    profile_label="${bm_profile}"
  fi

  local case_id="${leaf_bm}"
  if [[ "${leaf_bm}" != "${spine_bm}" ]]; then
    case_id="leaf-${leaf_bm}-spine-${spine_bm}"
  fi
  local bm_label="${case_id}"
  if (( BM_PROFILE_LABELS )); then
    bm_label="${bm_label}-${profile_label}"
  fi

  local sim_name="leaf-spine-ai-${TOPOLOGY_NAME}-${tag}-${bm_label}"
  local case_dir="${RESULTS_ROOT}/${tag}/${bm_label}"
  local jct_file="${case_dir}/ai-jct-${sim_name}.csv"
  local run_log="${case_dir}/run.log"

  local label="${sim_name} (rdma_data_tc=${rdma_data_tc}, profile=${profile_label}, ack_tc=0)"

  local cmd=(
    "${BINARY_PATH}"
    "--SelfTest=0"
    "--SimName=${sim_name}"
    "--Workload=${workload}"
    "--GroupMode=${group_mode}"
    "--LeafBm=${leaf_bm}"
    "--SpineBm=${spine_bm}"
    "--TopologyYaml=${TOPOLOGY_YAML}"
    "--OutputDir=${case_dir}"
    "--JctOutputFile=${jct_file}"
    "--NumRounds=${NUM_ROUNDS}"
    "--MessageSizeBytes=${message_size_bytes}"
    "--StopTimeMs=${STOP_TIME_MS}"
    "--MeasureWindowUs=${MEASURE_WINDOW_US}"
    "--ProgressIntervalUs=${PROGRESS_INTERVAL_US}"
    "--RdmaWindowBdps=${RDMA_WINDOW_BDPS}"
    "--RdmaDataTrafficClass=${rdma_data_tc}"
    "--AllToAllVSkew=${ALLTOALLV_SKEW}"
    "--EnableTracing=${ENABLE_TRACING}"
  )

  if [[ -n "${RDMA_INITIAL_RATE}" ]]; then
    cmd+=("--RdmaInitialRate=${RDMA_INITIAL_RATE}")
  fi
  local leaf_themis_swap_out_alpha
  local leaf_themis_swap_in_alpha
  local spine_themis_swap_out_alpha
  local spine_themis_swap_in_alpha
  leaf_themis_swap_out_alpha="$(themis_alpha_for_bm "${leaf_bm}" out)"
  leaf_themis_swap_in_alpha="$(themis_alpha_for_bm "${leaf_bm}" in)"
  spine_themis_swap_out_alpha="$(themis_alpha_for_bm "${spine_bm}" out)"
  spine_themis_swap_in_alpha="$(themis_alpha_for_bm "${spine_bm}" in)"
  local config
  config=$(
    echo "case_id=${case_id}"
    echo "leaf_bm=${leaf_bm}"
    echo "spine_bm=${spine_bm}"
    echo "leaf_themis_swap_out_alpha=${leaf_themis_swap_out_alpha}"
    echo "leaf_themis_swap_in_alpha=${leaf_themis_swap_in_alpha}"
    echo "spine_themis_swap_out_alpha=${spine_themis_swap_out_alpha}"
    echo "spine_themis_swap_in_alpha=${spine_themis_swap_in_alpha}"
    echo "enable_tracing=${ENABLE_TRACING}"
  ) || return 1

  queue_simulation_with_config "${label}" "${run_log}" \
    "${case_dir}/reproducibility-config.txt" "${config}" "${cmd[@]}"
}

queue_bm_cases() {
  local workload="$1" leaf_bm="$2" spine_bm="$3"
  local group_index message_size_mb
  for group_index in "${!GROUP_MODES[@]}"; do
    for message_size_mb in "${MESSAGE_SIZE_MB[@]}"; do
      queue_case "${workload}" "${leaf_bm}" "${spine_bm}" "${message_size_mb}" \
        "${GROUP_MODES[group_index]}" "${GROUP_LABELS[group_index]}" || return 1
    done
  done
}

enumerate_cases() {
  local workload leaf_bm spine_bm bm
  for workload in "${WORKLOADS[@]}"; do
    if (( USE_LAYER_BMS )); then
      for leaf_bm in "${LEAF_BMS[@]}"; do
        for spine_bm in "${SPINE_BMS[@]}"; do
          queue_bm_cases "${workload}" "${leaf_bm}" "${spine_bm}" || return 1
        done
      done
    else
      for bm in "${BMS[@]}"; do
        queue_bm_cases "${workload}" "${bm}" "${bm}" || return 1
      done
    fi
  done
}

run_simulation_batch "${MAX_PARALLEL}" enumerate_cases

echo "results root: ${RESULTS_ROOT}"
