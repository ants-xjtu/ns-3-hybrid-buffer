#!/usr/bin/env bash

set -euo pipefail

ROOT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
RESULTS_ROOT="${ROOT_DIR}/results/leaf-spine-basic"
SCENARIOS_STR="${SCENARIOS:-tc1-01 rdma-single-flow}"
TC1_BMS_STR="${TC1_BMS:-dt bbm bbm-reactive bbm-pushout bbm-bandwidth-agnostic occamy pushout dt-spill dt-bandwidth-aware dt-proactive themis themis-sbm-o4-i0p125}"
SINGLE_FLOW_BMS_STR="${SINGLE_FLOW_BMS:-dt themis themis-sbm-o4-i0p125}"
MAX_PARALLEL="${MAX_PARALLEL:-1}"
TC1_RDMA_FLOW_FILE="${TC1_RDMA_FLOW_FILE:-${ROOT_DIR}/examples/hybrid-buffer/leaf-spine-basic-tests/hybrid-buffer-test-leaf-spine-tc1-01-rdma.csv}"

SRC_HOST="${SRC_HOST:-0}"
DST_HOST="${DST_HOST:-255}"
FLOW_SIZE_BYTES="${FLOW_SIZE_BYTES:-157286400}"
FLOW_START_TIME_NS="${FLOW_START_TIME_NS:-1000}"
STOP_TIME_MS="${STOP_TIME_MS:-1000}"
MEASURE_WINDOW_US="${MEASURE_WINDOW_US:-10}"
PROGRESS_INTERVAL_US="${PROGRESS_INTERVAL_US:-0}"
RDMA_WINDOW_BYTES="${RDMA_WINDOW_BYTES:-0}"
RDMA_INITIAL_RATE="${RDMA_INITIAL_RATE:-}"

PROGRAM_TC1="hybrid-buffer-test-leaf-spine-tc1-01"
PROGRAM_SINGLE="hybrid-buffer-test-leaf-spine-rdma-single-flow-16x16x16"

if ! [[ "${MAX_PARALLEL}" =~ ^[0-9]+$ ]] || [[ "${MAX_PARALLEL}" -lt 1 ]]; then
  echo "MAX_PARALLEL must be a positive integer" >&2
  exit 1
fi

read -r -a SCENARIOS <<< "${SCENARIOS_STR}"
read -r -a TC1_BMS <<< "${TC1_BMS_STR}"
read -r -a SINGLE_FLOW_BMS <<< "${SINGLE_FLOW_BMS_STR}"

resolve_binary() {
  local program="$1"
  local optimized="${ROOT_DIR}/build/examples/hybrid-buffer/ns3.37-${program}-optimized"
  local default="${ROOT_DIR}/build/examples/hybrid-buffer/ns3.37-${program}-default"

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

needs_tc1=0
needs_single=0
for scenario in "${SCENARIOS[@]}"; do
  case "${scenario}" in
    tc1-01)
      needs_tc1=1
      ;;
    rdma-single-flow)
      needs_single=1
      ;;
    *)
      echo "unsupported scenario: ${scenario}" >&2
      exit 1
      ;;
  esac
done

declare -A PROGRAM_BINARY=()
if [[ "${needs_tc1}" -eq 1 ]]; then
  ./ns3 build "${PROGRAM_TC1}"
  PROGRAM_BINARY["${PROGRAM_TC1}"]="$(resolve_binary "${PROGRAM_TC1}")"
fi
if [[ "${needs_single}" -eq 1 ]]; then
  ./ns3 build "${PROGRAM_SINGLE}"
  PROGRAM_BINARY["${PROGRAM_SINGLE}"]="$(resolve_binary "${PROGRAM_SINGLE}")"
fi

run_tc1_case() {
  local bm="$1"
  local sim_name="leaf-spine-basic-tc1-01-${bm}"
  local case_dir="${RESULTS_ROOT}/tc1-01/${bm}"
  local run_log="${case_dir}/run.log"

  mkdir -p "${case_dir}"
  echo "running tc1-01 bm=${bm} output=${case_dir}"

  "${PROGRAM_BINARY[$PROGRAM_TC1]}" \
    "--SelfTest=0" \
    "--SimName=${sim_name}" \
    "--bm=${bm}" \
    "--OutputDir=${case_dir}" \
    "--RdmaFlowFile=${TC1_RDMA_FLOW_FILE}" \
    >"${run_log}" 2>&1
}

run_single_flow_case() {
  local bm="$1"
  local sim_name="leaf-spine-rdma-single-flow-16x16x16-src${SRC_HOST}-dst${DST_HOST}-${bm}"
  local case_dir="${RESULTS_ROOT}/rdma-single-flow/${bm}/${sim_name}"
  local run_log="${case_dir}/run.log"

  mkdir -p "${case_dir}"
  echo "running rdma-single-flow bm=${bm} output=${case_dir}"

  local cmd=(
    "${PROGRAM_BINARY[$PROGRAM_SINGLE]}"
    "--SelfTest=0"
    "--SimName=${sim_name}"
    "--bm=${bm}"
    "--OutputDir=${case_dir}"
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
  "$@" &
}

for scenario in "${SCENARIOS[@]}"; do
  case "${scenario}" in
    tc1-01)
      for bm in "${TC1_BMS[@]}"; do
        launch_case run_tc1_case "${bm}"
      done
      ;;
    rdma-single-flow)
      for bm in "${SINGLE_FLOW_BMS[@]}"; do
        launch_case run_single_flow_case "${bm}"
      done
      ;;
  esac
done

wait

echo "results root: ${RESULTS_ROOT}"
