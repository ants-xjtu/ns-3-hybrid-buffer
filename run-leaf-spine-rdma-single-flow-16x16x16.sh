#!/usr/bin/env bash

set -euo pipefail

ROOT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
PROGRAM="hybrid-buffer-test-leaf-spine-rdma-single-flow-16x16x16"
RESULTS_ROOT="${ROOT_DIR}/results/leaf-spine-rdma-single-flow-16x16x16"

BM="${BM:-dt-evict}"
SIM_NAME="${SIM_NAME:-leaf-spine-rdma-single-flow-16x16x16-${BM}}"
SRC_HOST="${SRC_HOST:-0}"
DST_HOST="${DST_HOST:-255}"
FLOW_SIZE_BYTES="${FLOW_SIZE_BYTES:-157286400}"
FLOW_START_TIME_NS="${FLOW_START_TIME_NS:-1000}"
STOP_TIME_MS="${STOP_TIME_MS:-1000}"
MEASURE_WINDOW_US="${MEASURE_WINDOW_US:-10}"
PROGRESS_INTERVAL_US="${PROGRESS_INTERVAL_US:-0}"
RDMA_WINDOW_BYTES="${RDMA_WINDOW_BYTES:-0}"
RDMA_INITIAL_RATE="${RDMA_INITIAL_RATE:-}"

resolve_binary() {
  local optimized="${ROOT_DIR}/build/examples/hybrid-buffer/ns3.37-${PROGRAM}-optimized"
  local default="${ROOT_DIR}/build/examples/hybrid-buffer/ns3.37-${PROGRAM}-default"

  if [[ -x "${optimized}" ]]; then
    printf '%s\n' "${optimized}"
    return 0
  fi
  if [[ -x "${default}" ]]; then
    printf '%s\n' "${default}"
    return 0
  fi

  echo "expected built binary not found: ${optimized} or ${default}" >&2
  exit 1
}

CASE_DIR="${RESULTS_ROOT}/${SIM_NAME}/${BM}"
RUN_LOG="${CASE_DIR}/run.log"

mkdir -p "${CASE_DIR}"

cd "${ROOT_DIR}"

./ns3 build "${PROGRAM}"
BINARY_PATH="$(resolve_binary)"

CMD=(
  "${BINARY_PATH}"
  "--SelfTest=0"
  "--SimName=${SIM_NAME}"
  "--bm=${BM}"
  "--OutputDir=${CASE_DIR}"
  "--SrcHost=${SRC_HOST}"
  "--DstHost=${DST_HOST}"
  "--FlowSizeBytes=${FLOW_SIZE_BYTES}"
  "--FlowStartTimeNs=${FLOW_START_TIME_NS}"
  "--StopTimeMs=${STOP_TIME_MS}"
  "--MeasureWindowUs=${MEASURE_WINDOW_US}"
  "--ProgressIntervalUs=${PROGRESS_INTERVAL_US}"
  "--RdmaWindowBytes=${RDMA_WINDOW_BYTES}"
)

if [[ -n "${RDMA_INITIAL_RATE}" ]]; then
  CMD+=("--RdmaInitialRate=${RDMA_INITIAL_RATE}")
fi

"${CMD[@]}" >"${RUN_LOG}" 2>&1

echo "run log: ${RUN_LOG}"
echo "flow csv: ${CASE_DIR}/rdma-flows-${SIM_NAME}.csv"
echo "fct csv: ${CASE_DIR}/rdma/rdma-fct-${SIM_NAME}.csv"
