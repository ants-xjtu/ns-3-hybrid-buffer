#!/usr/bin/env bash

set -euo pipefail

ROOT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
RESULTS_ROOT="${ROOT_DIR}/results/leaf-spine-ai-workload/leaf-spine-ai-workload-8x8x16-pure-sram-dt-rx-sweep"

PROGRAMS=(
  "hybrid-buffer-test-leaf-spine-ai-workload-8x8x16-pure-sram-dt-128mb"
  "hybrid-buffer-test-leaf-spine-ai-workload-8x8x16-pure-sram-dt-64mb"
  "hybrid-buffer-test-leaf-spine-ai-workload-8x8x16-pure-sram-dt-32mb"
  "hybrid-buffer-test-leaf-spine-ai-workload-8x8x16-pure-sram-dt-16mb"
  "hybrid-buffer-test-leaf-spine-ai-workload-8x8x16-pure-sram-dt-8mb"
  "hybrid-buffer-test-leaf-spine-ai-workload-8x8x16-pure-sram-dt-4mb"
  "hybrid-buffer-test-leaf-spine-ai-workload-8x8x16-pure-sram-dt-1mb"
)

NUM_ROUNDS="${NUM_ROUNDS:-1}"
STOP_TIME_MS="${STOP_TIME_MS:-1000}"
MEASURE_WINDOW_US="${MEASURE_WINDOW_US:-10}"
PROGRESS_INTERVAL_US="${PROGRESS_INTERVAL_US:-0}"
RDMA_WINDOW_BYTES="${RDMA_WINDOW_BYTES:-0}"
ALLTOALLV_SKEW="${ALLTOALLV_SKEW:-0.8}"
RDMA_INITIAL_RATE="${RDMA_INITIAL_RATE:-}"
MAX_PARALLEL="${MAX_PARALLEL:-7}"

mkdir -p "${RESULTS_ROOT}"

cd "${ROOT_DIR}"

./ns3 build "${PROGRAMS[@]}"

resolve_binary_path() {
  local program="$1"
  local optimized="${ROOT_DIR}/build/examples/hybrid-buffer/ns3.37-${program}-optimized"
  local default="${ROOT_DIR}/build/examples/hybrid-buffer/ns3.37-${program}-default"

  if [[ -x "${optimized}" ]]; then
    printf '%s\n' "${optimized}"
  elif [[ -x "${default}" ]]; then
    printf '%s\n' "${default}"
  else
    echo "Expected built binary not found: ${optimized} or ${default}" >&2
    return 1
  fi
}

run_case() {
  local program="$1"
  local binary_path
  binary_path="$(resolve_binary_path "${program}")"

  local sim_name="${program#hybrid-buffer-test-}"
  local case_dir="${RESULTS_ROOT}/${sim_name}"
  local jct_file="${case_dir}/ai-jct-${sim_name}.csv"
  local run_log="${case_dir}/run.log"

  echo "Running ${sim_name}"
  mkdir -p "${case_dir}"

  local cmd=(
    "${binary_path}"
    "--SelfTest=0"
    "--SimName=${sim_name}"
    "--OutputDir=${case_dir}"
    "--JctOutputFile=${jct_file}"
    "--NumRounds=${NUM_ROUNDS}"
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

for program in "${PROGRAMS[@]}"; do
  launch_case "${program}"
done

wait

echo "results root: ${RESULTS_ROOT}"
