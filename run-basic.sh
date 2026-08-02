#!/usr/bin/env bash

set -euo pipefail

ROOT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
RESULTS_ROOT="${ROOT_DIR}/results/star-sim-basic"
PROGRAMS_STR="${PROGRAMS:-star-sim-basic-01 star-sim-basic-02 star-sim-basic-03}"
BMS_STR="${BMS:-dt-evict dt-spill dt-bandwidth-aware dt-proactive occamy pushout bbm bbm-reactive bbm-pushout bbm-bandwidth-agnostic}"
MAX_PARALLEL="${MAX_PARALLEL:-35}"
TOPOLOGY_YAML="${TOPOLOGY_YAML:-}"

declare -A DEFAULT_SIM_NAME=(
  [star-sim-basic-01]="star-sim-test-01"
  [star-sim-basic-02]="star-sim-test-02"
  [star-sim-basic-03]="star-sim-test-03"
)

declare -A DEFAULT_TOPOLOGY=(
  [star-sim-basic-01]="${ROOT_DIR}/examples/hybrid-buffer/star-sim-basic-tests/scenarios/topologyStar6Host.yaml"
  [star-sim-basic-02]="${ROOT_DIR}/examples/hybrid-buffer/star-sim-basic-tests/scenarios/topologyStar9Host.yaml"
  [star-sim-basic-03]="${ROOT_DIR}/examples/hybrid-buffer/star-sim-basic-tests/scenarios/topologyStar8Host.yaml"
)

if ! [[ "${MAX_PARALLEL}" =~ ^[0-9]+$ ]] || [[ "${MAX_PARALLEL}" -lt 1 ]]; then
  echo "MAX_PARALLEL must be a positive integer" >&2
  exit 1
fi

read -r -a PROGRAMS <<< "${PROGRAMS_STR}"
read -r -a BMS <<< "${BMS_STR}"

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

declare -A PROGRAM_BINARY=()
for program in "${PROGRAMS[@]}"; do
  if [[ -z "${DEFAULT_SIM_NAME[$program]+x}" ]]; then
    echo "unsupported program: ${program}" >&2
    exit 1
  fi
  ./ns3 build "${program}"
  PROGRAM_BINARY["${program}"]="$(resolve_binary "${program}")"
done

run_case() {
  local program="$1"
  local bm="$2"
  local binary="${PROGRAM_BINARY[$program]}"
  local sim_name="${DEFAULT_SIM_NAME[$program]}-${bm}"
  local case_dir="${RESULTS_ROOT}/${program}/${bm}"
  local run_log="${case_dir}/run.log"
  local topology_yaml="${TOPOLOGY_YAML:-${DEFAULT_TOPOLOGY[$program]}}"

  mkdir -p "${case_dir}"
  echo "running ${program} bm=${bm} output=${case_dir}"

  local cmd=(
    "${binary}"
    "--SelfTest=0"
    "--SimName=${sim_name}"
    "--bm=${bm}"
    "--OutputDir=${case_dir}"
  )
  if [[ -n "${topology_yaml}" ]]; then
    cmd+=("--TopologyYaml=${topology_yaml}")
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
  for bm in "${BMS[@]}"; do
    launch_case "${program}" "${bm}"
  done
done

wait

echo "results root: ${RESULTS_ROOT}"
