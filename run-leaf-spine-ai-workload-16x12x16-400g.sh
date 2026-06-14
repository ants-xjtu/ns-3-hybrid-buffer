#!/usr/bin/env bash

set -euo pipefail

ROOT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
TOPOLOGY_NAME="16x12x16-400g"
TOPOLOGY_YAML="${ROOT_DIR}/examples/hybrid-buffer/leaf-spine-ai-workload/scenarios/topology400GLeafSpine16x12x16.yaml"
RESULTS_ROOT="${ROOT_DIR}/results/leaf-spine-ai-workload/${TOPOLOGY_NAME}"
PROGRAM="hybrid-buffer-test-leaf-spine-ai-workload"
BINARY_PATH_OPTIMIZED="${ROOT_DIR}/build/examples/hybrid-buffer/ns3.37-${PROGRAM}-optimized"
BINARY_PATH_DEFAULT="${ROOT_DIR}/build/examples/hybrid-buffer/ns3.37-${PROGRAM}-default"
DEFAULT_GROUP_MODE_LIST="leaf-balanced12 leaf-balanced24 leaf-balanced48 leaf-balanced96 leaf-balanced192"

usage() {
  cat <<EOF
Usage: $(basename "$0") [options]

Options:
  --workloads VALUE             Workloads to run, e.g. "alltoall alltoallv"
  --message-size-mb VALUE                 Message sizes in MB, e.g. "32 64 128 256"
  --bms VALUE                   Shared leaf/spine buffer managers, e.g. "dt-sram dt-evict"
  --leaf-bms VALUE              Leaf buffer managers for layered BM runs
  --spine-bms VALUE             Spine buffer managers for layered BM runs
  --group-mode VALUE            One group mode, e.g. leaf-balanced24
  --group-mode-list VALUE       Group modes, e.g. "leaf-balanced24 leaf-balanced48"
  --num-rounds VALUE            Number of workload rounds
  --stop-time-ms VALUE          Simulation stop time in ms
  --measure-window-us VALUE     MMU sampling window in us
  --progress-interval-us VALUE  Progress log interval in us
  --rdma-window-bdps VALUE      RDMA window in BDPs
  --alltoallv-skew VALUE        AllToAllV Zipfian skew alpha
  --rdma-initial-rate VALUE     Optional RDMA initial rate, e.g. 400Gbps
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
    --bms)
      require_value "$1" "${2:-}"
      BMS="$2"
      shift 2
      ;;
    --bms=*)
      BMS="${1#*=}"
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
    --rdma-initial-rate)
      require_value "$1" "${2:-}"
      RDMA_INITIAL_RATE="$2"
      shift 2
      ;;
    --rdma-initial-rate=*)
      RDMA_INITIAL_RATE="${1#*=}"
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

WORKLOADS_STR="${WORKLOADS:-alltoall alltoallv}"
MESSAGE_SIZE_MB_STR="${MESSAGE_SIZE_MB:-2 4 8 16 32 64 128 256 512}"
read -r -a WORKLOADS <<< "${WORKLOADS_STR}"
read -r -a MESSAGE_SIZE_MB <<< "${MESSAGE_SIZE_MB_STR}"

BASE_BMS_STR="${BMS:-dt-sram}"
LEAF_BMS_STR="${LEAF_BMS:-}"
SPINE_BMS_STR="${SPINE_BMS:-}"
USE_LAYER_BMS=0
BMS=()
LEAF_BMS=()
SPINE_BMS=()
if [[ -n "${LEAF_BMS_STR}" || -n "${SPINE_BMS_STR}" ]]; then
  USE_LAYER_BMS=1
  LEAF_BMS_STR="${LEAF_BMS_STR:-${BASE_BMS_STR}}"
  SPINE_BMS_STR="${SPINE_BMS_STR:-${BASE_BMS_STR}}"
  read -r -a LEAF_BMS <<< "${LEAF_BMS_STR}"
  read -r -a SPINE_BMS <<< "${SPINE_BMS_STR}"
else
  read -r -a BMS <<< "${BASE_BMS_STR}"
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
RDMA_INITIAL_RATE="${RDMA_INITIAL_RATE:-}"
MAX_PARALLEL="${MAX_PARALLEL:-35}"

mkdir -p "${RESULTS_ROOT}"

cd "${ROOT_DIR}"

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
  local message_size_bytes=$((message_size_mb * 1024 * 1024))
  local tag="${workload}-${group_label}-msg${message_size_mb}mb"
  if [[ "${workload}" == "alltoallv" ]]; then
    tag="${workload}-${group_label}-skew${ALLTOALLV_SKEW/./}-msg${message_size_mb}mb"
  fi

  local bm_label="${leaf_bm}"
  if [[ "${leaf_bm}" != "${spine_bm}" ]]; then
    bm_label="leaf-${leaf_bm}-spine-${spine_bm}"
  fi

  local sim_name="leaf-spine-ai-${TOPOLOGY_NAME}-${tag}-${bm_label}"
  local case_dir="${RESULTS_ROOT}/${tag}/${bm_label}"
  local jct_file="${case_dir}/ai-jct-${sim_name}.csv"
  local run_log="${case_dir}/run.log"

  echo "Running ${sim_name}"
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
    "--AllToAllVSkew=${ALLTOALLV_SKEW}"
  )

  if [[ -n "${RDMA_INITIAL_RATE}" ]]; then
    cmd+=("--RdmaInitialRate=${RDMA_INITIAL_RATE}")
  fi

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
              "${GROUP_MODES[group_index]}" "${GROUP_LABELS[group_index]}"
          done
        done
      done
    done
  else
    for bm in "${BMS[@]}"; do
      for group_index in "${!GROUP_MODES[@]}"; do
        for message_size_mb in "${MESSAGE_SIZE_MB[@]}"; do
          launch_case "${workload}" "${bm}" "${bm}" "${message_size_mb}" \
            "${GROUP_MODES[group_index]}" "${GROUP_LABELS[group_index]}"
        done
      done
    done
  fi
done

wait

echo "results root: ${RESULTS_ROOT}"
