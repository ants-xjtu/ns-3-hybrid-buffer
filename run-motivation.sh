#!/usr/bin/env bash

set -euo pipefail

ROOT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
RESULTS_ROOT="${ROOT_DIR}/results/star-sim-motivation"
PROGRAMS_STR="${PROGRAMS:-star-sim-motivation-01 star-sim-motivation-02 star-sim-motivation-03 star-sim-motivation-04}"
BMS_STR="${BMS:-}"
MAX_PARALLEL="${MAX_PARALLEL:-35}"
TOPOLOGY_YAML="${TOPOLOGY_YAML:-}"
SUMMARY=0
POST_PROCESS=0
PLOT_ONLY=0
BIN_US=1

usage() {
  cat <<'EOF'
Usage: ./run-motivation.sh [options]

Build and run motivation scenarios from the repository root.

Options:
  --programs LIST       Space-separated program names (quote multiple names).
                        Default: star-sim-motivation-01 through -04.
  --bms LIST            Space-separated buffer management policies.
                        Default: each scenario's own policy list.
  --max-parallel N      Maximum concurrent simulations (default: 35).
  --topology-yaml FILE  Use this topology/TM YAML for all selected scenarios.
                        Default: each scenario's own topologyMotivation0N.yaml.
  --summary            Plot cross-BM comparisons after simulations finish.
  --post-process       Plot detailed buffer/throughput/VOQ figures for each BM.
  --post-progress      Alias for --post-process.
  --plot-only          Skip builds and simulations; requires a plotting option.
  --bin-us N           Plot time bin in microseconds (default: 1).
  --results-root DIR   Result tree to write or read (default: results/star-sim-motivation).
  -h, --help           Show this help without building or running simulations.

Value options accept both --option VALUE and --option=VALUE.
Precedence: command line > PROGRAMS/BMS/MAX_PARALLEL/TOPOLOGY_YAML > defaults.
MAX_PARALLEL controls simulation concurrency, not build concurrency.
Results: results/star-sim-motivation/<program>/<bm>/ (including run.log).
Plots are opt-in. --summary writes <program>/plots/summary/;
--post-process writes <program>/<bm>/plots/single-switch-buffer/.

Examples:
  ./run-motivation.sh
  ./run-motivation.sh --programs star-sim-motivation-01 --bms "dt bbm"
  ./run-motivation.sh --bms="dt bbm" --max-parallel=4
  ./run-motivation.sh --bms "dt bbm" --summary --post-process
  ./run-motivation.sh --programs star-sim-motivation-01 --bms "dt bbm" --plot-only --summary
EOF
}

fail() {
  echo "error: $*" >&2
  echo "Use --help to see available options." >&2
  exit 2
}

while (( $# > 0 )); do
  option="${1%%=*}"
  case "${option}" in
    -h|--help)
      [[ "$1" == "${option}" ]] || fail "${option} does not take a value"
      usage
      exit 0
      ;;
    --summary|--post-process|--post-progress|--plot-only)
      [[ "$1" == "${option}" ]] || fail "${option} does not take a value"
      case "${option}" in
        --summary) SUMMARY=1 ;;
        --post-process|--post-progress) POST_PROCESS=1 ;;
        --plot-only) PLOT_ONLY=1 ;;
      esac
      shift
      ;;
    --programs|--bms|--max-parallel|--topology-yaml|--bin-us|--results-root)
      if [[ "$1" == *=* ]]; then
        value="${1#*=}"
        shift
      else
        (( $# >= 2 )) || fail "${option} requires a value"
        value="$2"
        shift 2
      fi
      [[ "${value}" =~ [^[:space:]] && "${value}" != --* ]] ||
        fail "${option} requires a non-empty value"
      case "${option}" in
        --programs) PROGRAMS_STR="${value}" ;;
        --bms) BMS_STR="${value}" ;;
        --max-parallel) MAX_PARALLEL="${value}" ;;
        --topology-yaml) TOPOLOGY_YAML="${value}" ;;
        --bin-us) BIN_US="${value}" ;;
        --results-root) RESULTS_ROOT="${value}" ;;
      esac
      ;;
    *) fail "unknown argument: $1" ;;
  esac
done

declare -A DEFAULT_SIM_NAME=(
  [star-sim-motivation-01]="star-sim-test-04"
  [star-sim-motivation-02]="star-sim-test-05"
  [star-sim-motivation-03]="star-sim-test-06"
  [star-sim-motivation-04]="star-sim-test-07"
)

declare -A DEFAULT_BMS=(
  [star-sim-motivation-01]="dt dt-1s dt-2s dt-3s dt-spill dt-bandwidth-aware dt-proactive bbm bbm-reactive bbm-pushout bbm-bandwidth-agnostic"
  [star-sim-motivation-02]="dt dt-small-sram dt-large-sram dt-spill dt-bandwidth-aware dt-proactive bbm bbm-reactive bbm-pushout bbm-bandwidth-agnostic"
  [star-sim-motivation-03]="dt dt-1s dt-spill dt-bandwidth-aware dt-proactive bbm bbm-reactive bbm-pushout bbm-bandwidth-agnostic"
  [star-sim-motivation-04]="dt dt-1s dt-spill dt-bandwidth-aware dt-proactive bbm bbm-reactive bbm-pushout bbm-bandwidth-agnostic"
)

declare -A DEFAULT_TOPOLOGY=(
  [star-sim-motivation-01]="${ROOT_DIR}/examples/hybrid-buffer/star-sim-motivation-tests/scenarios/topologyMotivation01.yaml"
  [star-sim-motivation-02]="${ROOT_DIR}/examples/hybrid-buffer/star-sim-motivation-tests/scenarios/topologyMotivation02.yaml"
  [star-sim-motivation-03]="${ROOT_DIR}/examples/hybrid-buffer/star-sim-motivation-tests/scenarios/topologyMotivation03.yaml"
  [star-sim-motivation-04]="${ROOT_DIR}/examples/hybrid-buffer/star-sim-motivation-tests/scenarios/topologyMotivation04.yaml"
)

[[ "${MAX_PARALLEL}" =~ ^0*([1-9][0-9]*)$ ]] ||
  fail "MAX_PARALLEL / --max-parallel must be a positive integer"
MAX_PARALLEL="${BASH_REMATCH[1]}"
if (( ${#MAX_PARALLEL} > 10 )) || (( MAX_PARALLEL > 2147483647 )); then
  fail "MAX_PARALLEL / --max-parallel must not exceed 2147483647"
fi
[[ "${BIN_US}" =~ ^0*([1-9][0-9]*)$ ]] || fail "--bin-us must be a positive integer"
BIN_US="${BASH_REMATCH[1]}"
if (( ${#BIN_US} > 10 )) || (( BIN_US > 2147483647 )); then
  fail "--bin-us must not exceed 2147483647"
fi
if (( PLOT_ONLY && ! SUMMARY && ! POST_PROCESS )); then
  fail "--plot-only requires --summary or --post-process"
fi

read -r -a PROGRAMS <<< "${PROGRAMS_STR}"
(( ${#PROGRAMS[@]} > 0 )) || fail "PROGRAMS / --programs must not be empty"
if [[ -n "${BMS_STR}" ]]; then
  [[ "${BMS_STR}" =~ [^[:space:]] ]] || fail "BMS / --bms must not be empty"
fi
for program in "${PROGRAMS[@]}"; do
  [[ -n "${DEFAULT_SIM_NAME[$program]+x}" ]] || fail "unsupported program: ${program}"
done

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
if (( ! PLOT_ONLY )); then
  for program in "${PROGRAMS[@]}"; do
    ./ns3 build "${program}"
    PROGRAM_BINARY["${program}"]="$(resolve_binary "${program}")"
  done
fi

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

  "${binary}" \
    "--SelfTest=0" \
    "--SimName=${sim_name}" \
    "--bm=${bm}" \
    "--OutputDir=${case_dir}" \
    "--TopologyYaml=${topology_yaml}" \
    >"${run_log}" 2>&1
}

RUN_FAILED=0
RUN_PIDS=()
declare -A RUN_LABEL=()

wait_for_slot() {
  while (( $(jobs -pr | wc -l) >= MAX_PARALLEL )); do
    wait -n || RUN_FAILED=1
  done
}

launch_case() {
  wait_for_slot
  run_case "$@" &
  local pid=$!
  RUN_PIDS+=("${pid}")
  RUN_LABEL["${pid}"]="$1 bm=$2"
}

select_bms() {
  local program="$1"
  if [[ -n "${BMS_STR}" ]]; then
    read -r -a CASE_BMS <<< "${BMS_STR}"
  else
    read -r -a CASE_BMS <<< "${DEFAULT_BMS[$program]}"
  fi
}

if (( ! PLOT_ONLY )); then
  for program in "${PROGRAMS[@]}"; do
    select_bms "${program}"
    for bm in "${CASE_BMS[@]}"; do
      launch_case "${program}" "${bm}"
    done
  done
  for pid in "${RUN_PIDS[@]}"; do
    if ! wait "${pid}"; then
      echo "simulation failed: ${RUN_LABEL[$pid]}; check its run.log" >&2
      RUN_FAILED=1
    fi
  done
  if (( RUN_FAILED )); then
    echo "Simulation failures detected; plotting was not started." >&2
    exit 1
  fi
fi

for program in "${PROGRAMS[@]}"; do
  select_bms "${program}"
  scenario_dir="${RESULTS_ROOT}/${program}"
  if (( SUMMARY )); then
    [[ -d "${scenario_dir}" ]] || fail "result directory not found: ${scenario_dir}"
    echo "summary ${program}: ${scenario_dir}/plots/summary"
    if ! python3 "${ROOT_DIR}/examples/hybrid-buffer/tools/plot_motivation_summary.py" \
      --scenario-dir "${scenario_dir}" \
      --test-prefix "${DEFAULT_SIM_NAME[$program]}" \
      --bms "${CASE_BMS[*]}" --bin-us "${BIN_US}" \
      >"${scenario_dir}/summary.log" 2>&1; then
      echo "summary failed: ${scenario_dir}/summary.log" >&2
      exit 1
    fi
  fi
  if (( POST_PROCESS )); then
    processed=0
    for bm in "${CASE_BMS[@]}"; do
      case_dir="${scenario_dir}/${bm}"
      sim_name="${DEFAULT_SIM_NAME[$program]}-${bm}"
      if [[ ! -d "${case_dir}" ]]; then
        echo "warning: skipping missing result directory: ${case_dir}" >&2
        continue
      fi
      if [[ ! -f "${case_dir}/tm-stats-${sim_name}.csv" &&
            ! -f "${case_dir}/stats/voq-stats-${sim_name}.csv" &&
            ! -f "${case_dir}/sram/sram-buffer-usage-${sim_name}.csv" &&
            ! -f "${case_dir}/dram/dram-buffer-usage-${sim_name}.csv" ]]; then
        echo "warning: skipping result with no buffer/VOQ traces: ${case_dir}" >&2
        continue
      fi
      echo "post-process ${program} bm=${bm}: ${case_dir}/plots/single-switch-buffer"
      if ! python3 "${ROOT_DIR}/examples/hybrid-buffer/tools/plot_single_switch_buffer.py" \
        --run-dir "${case_dir}" --test-name "${sim_name}" --bin-us "${BIN_US}" \
        >"${case_dir}/post-process.log" 2>&1; then
        echo "post-process failed: ${case_dir}/post-process.log" >&2
        exit 1
      fi
      processed=$((processed + 1))
    done
    (( processed > 0 )) || fail "no results available for post-processing: ${program}"
  fi
done

echo "results root: ${RESULTS_ROOT}"
