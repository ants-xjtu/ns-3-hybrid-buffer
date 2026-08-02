#!/usr/bin/env bash

set -euo pipefail

ROOT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
RESULTS_ROOT="${ROOT_DIR}/results/star-sim-motivation"
PROGRAMS_STR="${PROGRAMS:-star-sim-motivation-01 star-sim-motivation-02 star-sim-motivation-03 star-sim-motivation-04}"
BMS_STR="${BMS:-}"
MAX_PARALLEL="${MAX_PARALLEL:-35}"

declare -A DEFAULT_SIM_NAME=(
  [star-sim-motivation-01]="star-sim-test-04"
  [star-sim-motivation-02]="star-sim-test-05"
  [star-sim-motivation-03]="star-sim-test-06"
  [star-sim-motivation-04]="star-sim-test-07"
)

declare -A DEFAULT_BMS=(
  [star-sim-motivation-01]="dt-evict dt-1s dt-2s dt-3s dt-spill dt-bandwidth-aware dt-proactive bbm bbm-reactive bbm-pushout bbm-bandwidth-agnostic"
  [star-sim-motivation-02]="dt-evict dt-small-sram dt-large-sram dt-spill dt-bandwidth-aware dt-proactive bbm bbm-reactive bbm-pushout bbm-bandwidth-agnostic"
  [star-sim-motivation-03]="dt-evict dt-1s dt-spill dt-bandwidth-aware dt-proactive bbm bbm-reactive bbm-pushout bbm-bandwidth-agnostic"
  [star-sim-motivation-04]="dt-evict dt-1s dt-spill dt-bandwidth-aware dt-proactive bbm bbm-reactive bbm-pushout bbm-bandwidth-agnostic"
)

if ! [[ "${MAX_PARALLEL}" =~ ^[0-9]+$ ]] || [[ "${MAX_PARALLEL}" -lt 1 ]]; then
  echo "MAX_PARALLEL must be a positive integer" >&2
  exit 1
fi

read -r -a PROGRAMS <<< "${PROGRAMS_STR}"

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

  mkdir -p "${case_dir}"
  echo "running ${program} bm=${bm} output=${case_dir}"

  "${binary}" \
    "--SelfTest=0" \
    "--SimName=${sim_name}" \
    "--bm=${bm}" \
    "--OutputDir=${case_dir}" \
    >"${run_log}" 2>&1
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
  if [[ -n "${BMS_STR}" ]]; then
    read -r -a CASE_BMS <<< "${BMS_STR}"
  else
    read -r -a CASE_BMS <<< "${DEFAULT_BMS[$program]}"
  fi

  for bm in "${CASE_BMS[@]}"; do
    launch_case "${program}" "${bm}"
  done
done

wait

echo "results root: ${RESULTS_ROOT}"
