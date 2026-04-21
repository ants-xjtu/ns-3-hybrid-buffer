#!/usr/bin/env bash

set -euo pipefail

ROOT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
PROGRAM="hybrid-buffer-test-leaf-spine-ai-workload-8x8x16-pure-sram-dt"
RESULTS_ROOT="${ROOT_DIR}/results/leaf-spine-ai-workload/leaf-spine-ai-workload-8x8x16-pure-sram-dt"
BINARY_PATH_OPTIMIZED="${ROOT_DIR}/build/examples/hybrid-buffer/ns3.37-${PROGRAM}-optimized"
BINARY_PATH_DEFAULT="${ROOT_DIR}/build/examples/hybrid-buffer/ns3.37-${PROGRAM}-default"

SIM_NAME="${SIM_NAME:-leaf-spine-ai-workload-8x8x16-pure-sram-dt}"
NUM_ROUNDS="${NUM_ROUNDS:-1}"
MAX_NODE_RX_BYTES="${MAX_NODE_RX_BYTES:-157286400}"
STOP_TIME_MS="${STOP_TIME_MS:-1000}"
MEASURE_WINDOW_US="${MEASURE_WINDOW_US:-10}"
PROGRESS_INTERVAL_US="${PROGRESS_INTERVAL_US:-0}"
RDMA_WINDOW_BYTES="${RDMA_WINDOW_BYTES:-0}"
ALLTOALLV_SKEW="${ALLTOALLV_SKEW:-0.8}"
RDMA_INITIAL_RATE="${RDMA_INITIAL_RATE:-}"

CASE_DIR="${RESULTS_ROOT}/${SIM_NAME}"
JCT_FILE="${CASE_DIR}/ai-jct-${SIM_NAME}.csv"
RUN_LOG="${CASE_DIR}/run.log"

mkdir -p "${CASE_DIR}"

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

CMD=(
  "${BINARY_PATH}"
  "--SelfTest=0"
  "--SimName=${SIM_NAME}"
  "--OutputDir=${CASE_DIR}"
  "--JctOutputFile=${JCT_FILE}"
  "--NumRounds=${NUM_ROUNDS}"
  "--MaxNodeRxBytes=${MAX_NODE_RX_BYTES}"
  "--StopTimeMs=${STOP_TIME_MS}"
  "--MeasureWindowUs=${MEASURE_WINDOW_US}"
  "--ProgressIntervalUs=${PROGRESS_INTERVAL_US}"
  "--RdmaWindowBytes=${RDMA_WINDOW_BYTES}"
  "--AllToAllVSkew=${ALLTOALLV_SKEW}"
)

if [[ -n "${RDMA_INITIAL_RATE}" ]]; then
  CMD+=("--RdmaInitialRate=${RDMA_INITIAL_RATE}")
fi

"${CMD[@]}" >"${RUN_LOG}" 2>&1

echo "run log: ${RUN_LOG}"
echo "fct csv: ${CASE_DIR}/rdma/rdma-fct-${SIM_NAME}.csv"
echo "jct csv: ${JCT_FILE}"
