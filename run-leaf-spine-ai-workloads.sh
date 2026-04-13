#!/usr/bin/env bash

set -euo pipefail

ROOT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
RESULTS_DIR="${ROOT_DIR}/results/leaf-spine-ai-workload-16x16x16"
PROGRAM="hybrid-buffer-test-leaf-spine-ai-workload-16x16x16"
BINARY_PATH_OPTIMIZED="${ROOT_DIR}/build/examples/hybrid-buffer/ns3.37-${PROGRAM}-optimized"
BINARY_PATH_DEFAULT="${ROOT_DIR}/build/examples/hybrid-buffer/ns3.37-${PROGRAM}-default"

# Central experiment configuration.
# BMS=(dt-evict bbm occamy dt-spill)
BMS=(bbm)
MAX_NODE_RX_BYTES=$((150 * 1024 * 1024))
NUM_ROUNDS=1
STOP_TIME_MS=1000
MEASURE_WINDOW_US=10
PROGRESS_INTERVAL_US=10
RDMA_WINDOW_BYTES=0
ALLTOALLV_SKEW=0.8
RDMA_INITIAL_RATE=""
MAX_PARALLEL=12

mkdir -p "${RESULTS_DIR}"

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
  local bm="$1"
  local workload="$2"
  local group_mode="$3"
  local tag="$4"

  local sim_name="leaf-spine-ai-${tag}-${bm}"
  local case_dir="${RESULTS_DIR}/${tag}-${bm}"
  local jct_file="${case_dir}/jct-${tag}-${bm}.csv"
  local run_log="${case_dir}/run.log"

  echo "Running ${sim_name}"
  mkdir -p "${case_dir}"

  local cmd=(
    "${BINARY_PATH}"
    "--SelfTest=0"
    "--SimName=${sim_name}"
    "--Workload=${workload}"
    "--GroupMode=${group_mode}"
    "--bm=${bm}"
    "--OutputDir=${case_dir}"
    "--JctOutputFile=${jct_file}"
    "--NumRounds=${NUM_ROUNDS}"
    "--MaxNodeRxBytes=${MAX_NODE_RX_BYTES}"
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

for bm in "${BMS[@]}"; do
  launch_case "${bm}" "alltoall" "stride16" "alltoall-g16-rx150mb"
  launch_case "${bm}" "ring" "stride16" "ring-g16-rx150mb"
  launch_case "${bm}" "alltoallv" "stride16" "alltoallv-g16-skew08-rx150mb"
  # launch_case "${bm}" "alltoallv" "contiguous32" "alltoallv-g32-skew08-rx150mb"
  # launch_case "${bm}" "alltoallv" "contiguous64" "alltoallv-g64-skew08-rx150mb"
  # launch_case "${bm}" "alltoallv" "contiguous128" "alltoallv-g128-skew08-rx150mb"
done

wait
