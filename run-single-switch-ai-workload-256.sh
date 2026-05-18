#!/usr/bin/env bash

set -euo pipefail

ROOT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
PROGRAM="hybrid-buffer-test-single-switch-ai-workload-256"
RESULTS_ROOT="${ROOT_DIR}/results/single-switch-ai-workload-256"

SIM_NAME="${SIM_NAME:-single-switch-ai-workload-256}"
WORKLOAD="${WORKLOAD:-alltoallv}"
BM="${BM:-dt-evict}"
NUM_HOSTS="${NUM_HOSTS:-256}"
NUM_ROUNDS="${NUM_ROUNDS:-1}"
MESSAGE_SIZE_BYTES="${MESSAGE_SIZE_BYTES:-1024}"
MAX_NODE_RX_BYTES="${MAX_NODE_RX_BYTES:-157286400}"
STOP_TIME_MS="${STOP_TIME_MS:-200}"
RDMA_WINDOW_BYTES="${RDMA_WINDOW_BYTES:-0}"
RDMA_INITIAL_RATE="${RDMA_INITIAL_RATE:-}"
TOPOLOGY_YAML="${TOPOLOGY_YAML:-examples/hybrid-buffer/star-sim-backbone-tests/scenarios/topologySingleSwitch256.yaml}"

CASE_DIR="${RESULTS_ROOT}/${SIM_NAME}"
RUN_LOG="${CASE_DIR}/run.log"

mkdir -p "${CASE_DIR}"

cd "${ROOT_DIR}"

./ns3 build "${PROGRAM}"

CMD=(
  "./ns3" "run"
  "${PROGRAM} --SelfTest=0 --SimName=${SIM_NAME} --Workload=${WORKLOAD} --bm=${BM} --TopologyYaml=${TOPOLOGY_YAML} --NumHosts=${NUM_HOSTS} --NumRounds=${NUM_ROUNDS} --MessageSizeBytes=${MESSAGE_SIZE_BYTES} --MaxNodeRxBytes=${MAX_NODE_RX_BYTES} --StopTimeMs=${STOP_TIME_MS} --OutputDir=${CASE_DIR} --RdmaWindowBytes=${RDMA_WINDOW_BYTES}"
)

if [[ -n "${RDMA_INITIAL_RATE}" ]]; then
  CMD[2]+=" --RdmaInitialRate=${RDMA_INITIAL_RATE}"
fi

"${CMD[@]}" >"${RUN_LOG}" 2>&1

echo "run log: ${RUN_LOG}"
echo "fct csv: ${CASE_DIR}/rdma-fct-${SIM_NAME}.csv"
echo "jct csv: ${CASE_DIR}/ai-jct-${SIM_NAME}.csv"
