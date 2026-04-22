#!/usr/bin/env bash

set -euo pipefail

ROOT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
RESULTS_ROOT="${ROOT_DIR}/results/leaf-spine-ai-workload/leaf-spine-ai-workload-8x8x16-rx-sweep"
PROGRAM="hybrid-buffer-test-leaf-spine-ai-workload-8x8x16"
BINARY_PATH_OPTIMIZED="${ROOT_DIR}/build/examples/hybrid-buffer/ns3.37-${PROGRAM}-optimized"
BINARY_PATH_DEFAULT="${ROOT_DIR}/build/examples/hybrid-buffer/ns3.37-${PROGRAM}-default"

RX_MB_VALUES_STR="${RX_MB_VALUES:-256 128 64 32 16 8 4 2}"
read -r -a RX_MB_VALUES <<< "${RX_MB_VALUES_STR}"
BMS_STR="${BMS:-dt-evict bbm occamy pushout themis}"
read -r -a BMS <<< "${BMS_STR}"
NUM_ROUNDS="${NUM_ROUNDS:-1}"
STOP_TIME_MS="${STOP_TIME_MS:-1000}"
MEASURE_WINDOW_US="${MEASURE_WINDOW_US:-10}"
PROGRESS_INTERVAL_US="${PROGRESS_INTERVAL_US:-0}"
RDMA_WINDOW_BYTES="${RDMA_WINDOW_BYTES:-0}"
ALLTOALLV_SKEW="${ALLTOALLV_SKEW:-0.8}"
RDMA_INITIAL_RATE="${RDMA_INITIAL_RATE:-}"
MAX_PARALLEL="${MAX_PARALLEL:-40}"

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
  local rx_mb="$1"
  local bm="$2"
  local rx_bytes=$((rx_mb * 1024 * 1024))
  local tag="alltoallv-g8-skew08-rx${rx_mb}mb"
  local sim_name="leaf-spine-ai-${tag}-${bm}"
  local case_dir="${RESULTS_ROOT}/${tag}/${bm}"
  local jct_file="${case_dir}/ai-jct-${sim_name}.csv"
  local run_log="${case_dir}/run.log"

  echo "Running ${sim_name}"
  mkdir -p "${case_dir}"

  local cmd=(
    "${BINARY_PATH}"
    "--SelfTest=0"
    "--SimName=${sim_name}"
    "--bm=${bm}"
    "--OutputDir=${case_dir}"
    "--JctOutputFile=${jct_file}"
    "--NumRounds=${NUM_ROUNDS}"
    "--MaxNodeRxBytes=${rx_bytes}"
    "--StopTimeMs=${STOP_TIME_MS}"
    "--MeasureWindowUs=${MEASURE_WINDOW_US}"
    "--ProgressIntervalUs=${PROGRESS_INTERVAL_US}"
    "--RdmaWindowBytes=${RDMA_WINDOW_BYTES}"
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

for rx_mb in "${RX_MB_VALUES[@]}"; do
  for bm in "${BMS[@]}"; do
    launch_case "${rx_mb}" "${bm}"
  done
done

wait

echo "results root: ${RESULTS_ROOT}"
