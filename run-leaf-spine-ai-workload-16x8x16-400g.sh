#!/usr/bin/env bash

set -euo pipefail

ROOT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
TOPOLOGY_NAME="16x8x16-400g"
TOPOLOGY_YAML="${ROOT_DIR}/examples/hybrid-buffer/leaf-spine-ai-workload/scenarios/topology400GLeafSpine16x8x16.yaml"
RESULTS_ROOT="${ROOT_DIR}/results/leaf-spine-ai-workload/${TOPOLOGY_NAME}"
PROGRAM="hybrid-buffer-test-leaf-spine-ai-workload"
BINARY_PATH_OPTIMIZED="${ROOT_DIR}/build/examples/hybrid-buffer/ns3.37-${PROGRAM}-optimized"
BINARY_PATH_DEFAULT="${ROOT_DIR}/build/examples/hybrid-buffer/ns3.37-${PROGRAM}-default"
DEFAULT_GROUP_MODE_LIST="leaf-balanced8 leaf-balanced16 leaf-balanced32 leaf-balanced64 leaf-balanced128"
DEFAULT_RUN_MODE="comparison"
DEFAULT_ABLATION_BMS="dt dt-spill dt-bandwidth-aware dt-proactive bbm bbm-reactive bbm-pushout bbm-bandwidth-agnostic"
DEFAULT_THEMIS_FIXED_OUT_O8_CASES="8:1 8:0.5 8:0.25 8:0.125"
DEFAULT_THEMIS_FIXED_OUT_O4_CASES="4:1 4:0.5 4:0.25 4:0.125"
DEFAULT_THEMIS_FIXED_OUT_O2_CASES="2:1 2:0.5 2:0.25 2:0.125"
LIST_THEMIS_CASES=0
LIST_ABLATION_BMS=0

usage() {
  cat <<EOF
Usage: $(basename "$0") [options]

Options:
  --workloads VALUE             Workloads to run, e.g. "alltoall alltoallv"
  --message-size-mb VALUE                 Message sizes in MB, e.g. "32 64 128 256"
  --run-mode VALUE              comparison, ablation, or themis-sweep. Default: ${DEFAULT_RUN_MODE}
  --bms VALUE                   Algorithms/cases to run, e.g. "dt-sram dt"; in ablation,
                                accepts configured DT/BBM variants; in themis-sweep, accepts
                                themis-sbm-o*-i* case IDs and themis
  --bm-profiles VALUE           Per-BM threshold profile map, e.g. "dt=dt-2,occamy=dt-8"
  --rdma-data-tc VALUE          Override RDMA data traffic class for all BMs, e.g. 7
  --leaf-bms VALUE              Leaf buffer managers for layered BM runs
  --spine-bms VALUE             Spine buffer managers for layered BM runs
  --group-mode VALUE            One group mode, e.g. leaf-balanced8
  --group-mode-list VALUE       Group modes, e.g. "leaf-balanced8 leaf-balanced16"
  --num-rounds VALUE            Number of workload rounds
  --stop-time-ms VALUE          Simulation stop time in ms
  --measure-window-us VALUE     MMU sampling window in us
  --progress-interval-us VALUE  Progress log interval in us
  --rdma-window-bdps VALUE      RDMA window in BDPs
  --alltoallv-skew VALUE        AllToAllV Zipfian skew alpha
  --bm-profile-labels VALUE     Append threshold profile/TC to output BM labels, 0 or 1
  --rdma-initial-rate VALUE     Optional RDMA initial rate, e.g. 400Gbps
  --themis-fixed-out-o8-cases VALUE
                                Themis OUT:IN pairs for fixed-out-o8. Default: "${DEFAULT_THEMIS_FIXED_OUT_O8_CASES}"
  --themis-fixed-out-o4-cases VALUE
                                Themis OUT:IN pairs for fixed-out-o4. Default: "${DEFAULT_THEMIS_FIXED_OUT_O4_CASES}"
  --themis-fixed-out-o2-cases VALUE
                                Themis OUT:IN pairs for fixed-out-o2. Default: "${DEFAULT_THEMIS_FIXED_OUT_O2_CASES}"
  --themis-include-legacy VALUE Include legacy themis in themis-sweep, 0 or 1. Default: 1
  --list-ablation-bms           Print default ablation algorithms and exit
  --list-themis-cases           Print resolved sweep cases and exit
  --max-parallel VALUE          Maximum parallel simulations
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
    --run-mode)
      require_value "$1" "${2:-}"
      RUN_MODE="$2"
      shift 2
      ;;
    --run-mode=*)
      RUN_MODE="${1#*=}"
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
    --themis-fixed-out-o8-cases)
      require_value "$1" "${2:-}"
      THEMIS_FIXED_OUT_O8_CASES="$2"
      shift 2
      ;;
    --themis-fixed-out-o8-cases=*)
      THEMIS_FIXED_OUT_O8_CASES="${1#*=}"
      shift
      ;;
    --themis-fixed-out-o4-cases)
      require_value "$1" "${2:-}"
      THEMIS_FIXED_OUT_O4_CASES="$2"
      shift 2
      ;;
    --themis-fixed-out-o4-cases=*)
      THEMIS_FIXED_OUT_O4_CASES="${1#*=}"
      shift
      ;;
    --themis-fixed-out-o2-cases)
      require_value "$1" "${2:-}"
      THEMIS_FIXED_OUT_O2_CASES="$2"
      shift 2
      ;;
    --themis-fixed-out-o2-cases=*)
      THEMIS_FIXED_OUT_O2_CASES="${1#*=}"
      shift
      ;;
    --themis-include-legacy)
      require_value "$1" "${2:-}"
      THEMIS_INCLUDE_LEGACY="$2"
      shift 2
      ;;
    --themis-include-legacy=*)
      THEMIS_INCLUDE_LEGACY="${1#*=}"
      shift
      ;;
    --list-themis-cases)
      LIST_THEMIS_CASES=1
      shift
      ;;
    --list-ablation-bms)
      LIST_ABLATION_BMS=1
      shift
      ;;
    --max-parallel)
      require_value "$1" "${2:-}"
      MAX_PARALLEL="$2"
      shift 2
      ;;
    --max-parallel=*)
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

RUN_MODE="${RUN_MODE:-${DEFAULT_RUN_MODE}}"
THEMIS_FIXED_OUT_O8_CASES="${THEMIS_FIXED_OUT_O8_CASES:-${DEFAULT_THEMIS_FIXED_OUT_O8_CASES}}"
THEMIS_FIXED_OUT_O4_CASES="${THEMIS_FIXED_OUT_O4_CASES:-${DEFAULT_THEMIS_FIXED_OUT_O4_CASES}}"
THEMIS_FIXED_OUT_O2_CASES="${THEMIS_FIXED_OUT_O2_CASES:-${DEFAULT_THEMIS_FIXED_OUT_O2_CASES}}"
THEMIS_INCLUDE_LEGACY="${THEMIS_INCLUDE_LEGACY:-1}"

case "${RUN_MODE}" in
  comparison|ablation|themis-sweep) ;;
  *)
    echo "--run-mode must be comparison, ablation, or themis-sweep, got ${RUN_MODE}" >&2
    exit 1
    ;;
esac

if [[ ! "${THEMIS_INCLUDE_LEGACY}" =~ ^[01]$ ]]; then
  echo "--themis-include-legacy must be 0 or 1, got ${THEMIS_INCLUDE_LEGACY}" >&2
  exit 1
fi

read -r -a DEFAULT_ABLATION_BM_LIST <<< "${DEFAULT_ABLATION_BMS}"
declare -A ALLOWED_ABLATION_BMS=()
for bm in "${DEFAULT_ABLATION_BM_LIST[@]}"; do
  ALLOWED_ABLATION_BMS["${bm}"]=1
done

if (( LIST_ABLATION_BMS )); then
  printf 'algorithm\n'
  printf '%s\n' "${DEFAULT_ABLATION_BM_LIST[@]}"
  exit 0
fi

format_number() {
  python3 - "$1" <<'PY'
from decimal import Decimal
import sys

value = Decimal(sys.argv[1])
if not value.is_finite():
    raise SystemExit("Themis sweep values must be finite")
text = format(value, "f")
if "." in text:
    text = text.rstrip("0").rstrip(".")
print(text or "0")
PY
}

themis_case_id() {
  local normalized_out normalized_in
  normalized_out="$(format_number "$1")"
  normalized_in="$(format_number "$2")"
  printf 'themis-sbm-o%s-i%s\n' "${normalized_out//./p}" "${normalized_in//./p}"
}

validate_themis_sweep_pair() {
  local pair="$1"
  local swap_out swap_in
  if [[ "${pair}" != *:* || "${pair}" == *:*:* ]]; then
    echo "Themis sweep pairs must use OUT:IN: ${pair}" >&2
    exit 1
  fi
  swap_out="${pair%%:*}"
  swap_in="${pair#*:}"
  if [[ -z "${swap_out}" || -z "${swap_in}" ]] ||
     ! [[ "${swap_out}" =~ ^([0-9]+([.][0-9]*)?|[.][0-9]+)([eE][-+]?[0-9]+)?$ ]] ||
     ! [[ "${swap_in}" =~ ^([0-9]+([.][0-9]*)?|[.][0-9]+)([eE][-+]?[0-9]+)?$ ]] ||
     ! awk -v swap_out="${swap_out}" -v swap_in="${swap_in}" \
       'BEGIN { exit !(swap_out > 0 && swap_in > 0 && swap_out > swap_in) }'; then
    echo "Themis sweep pairs require positive numeric OUT > IN values: ${pair}" >&2
    exit 1
  fi
}

declare -a THEMIS_SWEEP_CASE_IDS=()
declare -A THEMIS_SWEEP_CASE_OUT=()
declare -A THEMIS_SWEEP_CASE_IN=()
declare -A THEMIS_SWEEP_CASE_GROUP=()

initialize_themis_sweep_cases() {
  local group pair swap_out swap_in case_id
  local pairs_string
  local -a pairs=()
  for group in fixed-out-o8 fixed-out-o4 fixed-out-o2; do
    case "${group}" in
      fixed-out-o8) pairs_string="${THEMIS_FIXED_OUT_O8_CASES}" ;;
      fixed-out-o4) pairs_string="${THEMIS_FIXED_OUT_O4_CASES}" ;;
      fixed-out-o2) pairs_string="${THEMIS_FIXED_OUT_O2_CASES}" ;;
    esac
    read -r -a pairs <<< "${pairs_string}"
    if [[ "${#pairs[@]}" -eq 0 ]]; then
      echo "Themis sweep group ${group} must contain at least one OUT:IN pair" >&2
      exit 1
    fi
    for pair in "${pairs[@]}"; do
      validate_themis_sweep_pair "${pair}"
      swap_out="${pair%%:*}"
      swap_in="${pair#*:}"
      case_id="$(themis_case_id "${swap_out}" "${swap_in}")"
      if [[ -z "${THEMIS_SWEEP_CASE_OUT[${case_id}]+x}" ]]; then
        THEMIS_SWEEP_CASE_IDS+=("${case_id}")
        THEMIS_SWEEP_CASE_OUT["${case_id}"]="$(format_number "${swap_out}")"
        THEMIS_SWEEP_CASE_IN["${case_id}"]="$(format_number "${swap_in}")"
        THEMIS_SWEEP_CASE_GROUP["${case_id}"]="${group}"
      fi
    done
  done
  if [[ "${THEMIS_INCLUDE_LEGACY}" == "1" ]]; then
    THEMIS_SWEEP_CASE_IDS+=(themis)
  fi
}

initialize_themis_sweep_cases

if (( LIST_THEMIS_CASES )); then
  printf 'case_id\tbase_bm\tswap_out_alpha\tswap_in_alpha\tgroup\n'
  for case_id in "${THEMIS_SWEEP_CASE_IDS[@]}"; do
    if [[ "${case_id}" == "themis" ]]; then
      printf 'themis\tthemis\t<legacy>\t<legacy>\tlegacy\n'
    else
      printf '%s\t%s\t%s\t%s\t%s\n' \
        "${case_id}" "${case_id}" "${THEMIS_SWEEP_CASE_OUT[${case_id}]}" \
        "${THEMIS_SWEEP_CASE_IN[${case_id}]}" \
        "${THEMIS_SWEEP_CASE_GROUP[${case_id}]}"
    fi
  done
  exit 0
fi

WORKLOADS_STR="${WORKLOADS:-alltoall alltoallv}"
MESSAGE_SIZE_MB_STR="${MESSAGE_SIZE_MB:-2 4 8 16 32 64 128 256 512}"
read -r -a WORKLOADS <<< "${WORKLOADS_STR}"
read -r -a MESSAGE_SIZE_MB <<< "${MESSAGE_SIZE_MB_STR}"

REQUESTED_BMS_STR="${BMS:-}"
BASE_BMS_STR="${REQUESTED_BMS_STR:-dt-sram}"
LEAF_BMS_STR="${LEAF_BMS:-}"
SPINE_BMS_STR="${SPINE_BMS:-}"
USE_LAYER_BMS=0
BMS=()
LEAF_BMS=()
SPINE_BMS=()
if [[ "${RUN_MODE}" != "comparison" &&
      ( -n "${LEAF_BMS_STR}" || -n "${SPINE_BMS_STR}" ) ]]; then
  echo "--leaf-bms and --spine-bms can only be used with --run-mode comparison" >&2
  exit 1
fi
if [[ -n "${LEAF_BMS_STR}" || -n "${SPINE_BMS_STR}" ]]; then
  USE_LAYER_BMS=1
  LEAF_BMS_STR="${LEAF_BMS_STR:-${BASE_BMS_STR}}"
  SPINE_BMS_STR="${SPINE_BMS_STR:-${BASE_BMS_STR}}"
  read -r -a LEAF_BMS <<< "${LEAF_BMS_STR}"
  read -r -a SPINE_BMS <<< "${SPINE_BMS_STR}"
else
  if [[ "${RUN_MODE}" == "themis-sweep" ]]; then
    if [[ -n "${REQUESTED_BMS_STR}" ]]; then
      read -r -a BMS <<< "${REQUESTED_BMS_STR}"
    else
      BMS=("${THEMIS_SWEEP_CASE_IDS[@]}")
    fi
    declare -A seen_themis_sweep_bms=()
    for bm_index in "${!BMS[@]}"; do
      case_id="${BMS[bm_index],,}"
      BMS[bm_index]="${case_id}"
      if [[ "${case_id}" != "themis" &&
            -z "${THEMIS_SWEEP_CASE_OUT[${case_id}]+x}" ]]; then
        echo "Unsupported --bms entry for themis-sweep: ${case_id}" >&2
        echo "Use --list-themis-cases to show configured case IDs." >&2
        exit 1
      fi
      if [[ -n "${seen_themis_sweep_bms[${case_id}]+x}" ]]; then
        echo "Duplicate --bms entry for themis-sweep: ${case_id}" >&2
        exit 1
      fi
      seen_themis_sweep_bms["${case_id}"]=1
    done
    unset seen_themis_sweep_bms
  elif [[ "${RUN_MODE}" == "ablation" ]]; then
    if [[ -n "${REQUESTED_BMS_STR}" ]]; then
      read -r -a BMS <<< "${REQUESTED_BMS_STR}"
    else
      BMS=("${DEFAULT_ABLATION_BM_LIST[@]}")
    fi
    declare -A seen_ablation_bms=()
    for bm_index in "${!BMS[@]}"; do
      bm="${BMS[bm_index],,}"
      BMS[bm_index]="${bm}"
      if [[ -z "${ALLOWED_ABLATION_BMS[${bm}]+x}" ]]; then
        echo "Unsupported --bms entry for ablation: ${bm}" >&2
        echo "Use --list-ablation-bms to show supported algorithms." >&2
        exit 1
      fi
      if [[ -n "${seen_ablation_bms[${bm}]+x}" ]]; then
        echo "Duplicate --bms entry for ablation: ${bm}" >&2
        exit 1
      fi
      seen_ablation_bms["${bm}"]=1
    done
    unset seen_ablation_bms
  else
    read -r -a BMS <<< "${BASE_BMS_STR}"
  fi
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

NUM_ROUNDS="${NUM_ROUNDS:-1}"
STOP_TIME_MS="${STOP_TIME_MS:-1000}"
MEASURE_WINDOW_US="${MEASURE_WINDOW_US:-1}"
PROGRESS_INTERVAL_US="${PROGRESS_INTERVAL_US:-0}"
RDMA_WINDOW_BDPS="${RDMA_WINDOW_BDPS:-2}"
ALLTOALLV_SKEW="${ALLTOALLV_SKEW:-0.8}"
BM_PROFILES_STR="${BM_PROFILES:-dt-sram=dt-2,dt=dt-2,bbm=dt-2,bbm-reactive=dt-2,bbm-pushout=dt-2,bbm-bandwidth-agnostic=dt-2,bbm-no-bandwidth=dt-2,occamy=dt-8,pushout=dt-2,dt-spill=dt-2,dt-bandwidth-aware=dt-2,dt-proactive=dt-2,themis=dt-2,themis-sbm-o8-i1=dt-2,themis-sbm-o8-i0p5=dt-2,themis-sbm-o8-i0p25=dt-2,themis-sbm-o8-i0p125=dt-2,themis-sbm-o4-i1=dt-2,themis-sbm-o4-i0p5=dt-2,themis-sbm-o4-i0p25=dt-2,themis-sbm-o4-i0p125=dt-2,themis-sbm-o2-i1=dt-2,themis-sbm-o2-i0p5=dt-2,themis-sbm-o2-i0p25=dt-2,themis-sbm-o2-i0p125=dt-2}"
RDMA_DATA_TC_STR="${RDMA_DATA_TC:-}"
BM_PROFILE_LABELS="${BM_PROFILE_LABELS:-1}"
RDMA_INITIAL_RATE="${RDMA_INITIAL_RATE:-}"
MAX_PARALLEL="${MAX_PARALLEL:-35}"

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
  leaf_profile="$(bm_profile_for "${leaf_bm}")"
  spine_profile="$(bm_profile_for "${spine_bm}")"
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

./ns3 build "${PROGRAM}"

if [[ -x "${BINARY_PATH_OPTIMIZED}" ]]; then
  BINARY_PATH="${BINARY_PATH_OPTIMIZED}"
elif [[ -x "${BINARY_PATH_DEFAULT}" ]]; then
  BINARY_PATH="${BINARY_PATH_DEFAULT}"
else
  echo "Expected built binary not found: ${BINARY_PATH_OPTIMIZED} or ${BINARY_PATH_DEFAULT}" >&2
  exit 1
fi

run_case() {
  local workload="$1"
  local leaf_bm="$2"
  local spine_bm="$3"
  local message_size_mb="$4"
  local group_mode="$5"
  local group_label="$6"
  local case_id="$7"
  local themis_swap_out_alpha="$8"
  local themis_swap_in_alpha="$9"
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
    bm_profile="$(resolve_case_bm_profile "${leaf_bm}" "${spine_bm}")"
    rdma_data_tc="$(profile_to_rdma_data_tc "${bm_profile}")"
    profile_label="${bm_profile}"
  fi

  local bm_label="${case_id}"
  if [[ "${leaf_bm}" != "${spine_bm}" ]]; then
    bm_label="leaf-${leaf_bm}-spine-${spine_bm}"
  fi
  if (( BM_PROFILE_LABELS )); then
    bm_label="${bm_label}-${profile_label}"
  fi

  local sim_name="leaf-spine-ai-${TOPOLOGY_NAME}-${tag}-${bm_label}"
  local case_dir="${RESULTS_ROOT}/${tag}/${bm_label}"
  local jct_file="${case_dir}/ai-jct-${sim_name}.csv"
  local run_log="${case_dir}/run.log"

  echo "Running ${sim_name} (rdma_data_tc=${rdma_data_tc}, profile=${profile_label}, ack_tc=0)"
  mkdir -p "${case_dir}"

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
  )

  if [[ -n "${RDMA_INITIAL_RATE}" ]]; then
    cmd+=("--RdmaInitialRate=${RDMA_INITIAL_RATE}")
  fi
  {
    echo "case_id=${case_id}"
    echo "leaf_bm=${leaf_bm}"
    echo "spine_bm=${spine_bm}"
    echo "themis_swap_out_alpha=${themis_swap_out_alpha:-<default>}"
    echo "themis_swap_in_alpha=${themis_swap_in_alpha:-<default>}"
    echo "themis_group=${THEMIS_SWEEP_CASE_GROUP[${case_id}]-<none>}"
  } > "${case_dir}/reproducibility-config.txt"

  "${cmd[@]}" >"${run_log}" 2>&1
}

wait_for_slot() {
  while (( $(jobs -pr | wc -l) >= MAX_PARALLEL )); do
    wait -n
  done
}

launch_case() {
  wait_for_slot
  run_case "$@" &
}

for workload in "${WORKLOADS[@]}"; do
  if (( USE_LAYER_BMS )); then
    for leaf_bm in "${LEAF_BMS[@]}"; do
      for spine_bm in "${SPINE_BMS[@]}"; do
        for group_index in "${!GROUP_MODES[@]}"; do
          for message_size_mb in "${MESSAGE_SIZE_MB[@]}"; do
            launch_case "${workload}" "${leaf_bm}" "${spine_bm}" "${message_size_mb}" \
              "${GROUP_MODES[group_index]}" "${GROUP_LABELS[group_index]}" \
              "${leaf_bm}" "" ""
          done
        done
      done
    done
  else
    for bm in "${BMS[@]}"; do
      case_id="${bm}"
      actual_bm="${bm}"
      themis_swap_out_alpha=""
      themis_swap_in_alpha=""
      if [[ -n "${THEMIS_SWEEP_CASE_OUT[${case_id}]+x}" ]]; then
        themis_swap_out_alpha="${THEMIS_SWEEP_CASE_OUT[${case_id}]}"
        themis_swap_in_alpha="${THEMIS_SWEEP_CASE_IN[${case_id}]}"
      fi
      for group_index in "${!GROUP_MODES[@]}"; do
        for message_size_mb in "${MESSAGE_SIZE_MB[@]}"; do
          launch_case "${workload}" "${actual_bm}" "${actual_bm}" "${message_size_mb}" \
            "${GROUP_MODES[group_index]}" "${GROUP_LABELS[group_index]}" "${case_id}" \
            "${themis_swap_out_alpha}" "${themis_swap_in_alpha}"
        done
      done
    done
  fi
done

wait

echo "results root: ${RESULTS_ROOT}"
