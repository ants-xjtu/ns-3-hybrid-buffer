#!/usr/bin/env bash

set -euo pipefail

REPO_ROOT=$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)
source "$REPO_ROOT/examples/hybrid-buffer/tools/simulation_scheduler.sh"
RUNNER="$REPO_ROOT/run-star-sim-backbone-traffic-matrix.sh"
BRAIN_INPUT_DIR="$REPO_ROOT/examples/hybrid-buffer/sndlib/directed-brain-1hour-over-375day"

START_MONTH="2012-04"
END_MONTH="2013-01"
ENABLE_BASELINE="1"
ENABLE_ABLATION="1"
ENABLE_THEMIS_VARIENTS="0"
BASELINE_BMS="bbm dt occamy pushout themis themis-sbm-o4-i0p125"
ABLATION_BMS="dt dt-spill dt-bandwidth-aware dt-proactive bbm bbm-reactive"
ABLATION_BMS+=" bbm-pushout bbm-bandwidth-agnostic"
THEMIS_VARIENTS_BMS="themis themis-sbm-o16-i1 themis-sbm-o16-i0p5 themis-sbm-o16-i0p25 themis-sbm-o16-i0p125 themis-sbm-o8-i1 themis-sbm-o8-i0p5 themis-sbm-o8-i0p25 themis-sbm-o8-i0p125"
THEMIS_VARIENTS_BMS+=" themis-sbm-o4-i1 themis-sbm-o4-i0p5 themis-sbm-o4-i0p25 themis-sbm-o4-i0p125"
THEMIS_VARIENTS_BMS+=" themis-sbm-o2-i1 themis-sbm-o2-i0p5 themis-sbm-o2-i0p25 themis-sbm-o2-i0p125"
LOADS="20 30 40 50 60 70 80 90"
PORT_RATE_GBPS="50"
PORT_COUNT="128"
MATRIX_MODE="group_weighted"
GROUP_HASH_MODE="direct-no-source-prefix"
FLOW_START_MODE="random"
FLOW_START_MEAN_US="20"
EPOCH_DURATION_US="400"
AGGREGATE_EPOCH_COUNT="720"
EPOCH_SAMPLE_COUNT="1"
RNG_SEED="1"
RNG_RUN="1"
PARALLEL="$DEFAULT_SIMULATION_PARALLEL"
MATRIX_PREPARE_PARALLEL="64"
SUMMARY_PARALLEL="64"
PLOT_PARALLEL="64"
RESULT_BASE=""
MATRIX_BASE=""
TOPOLOGY_YAML="$REPO_ROOT/examples/hybrid-buffer/star-sim-backbone-tests/scenarios/topologyBackBoneStar128x50G.yaml"
ENABLE_BASELINE_PLOT="1"
ENABLE_ABLATION_PLOT="1"
ENABLE_THEMIS_VARIENTS_PLOT="0"
ENABLE_TRAFFIC_ANALYSIS_PLOT="1"
DRY_RUN="0"

usage() {
  cat <<EOF
usage: $0 [options]

Run one BRAIN traffic-matrix pipeline per month, serially. Every month receives
the same experiment parameters; only --epoch-xml changes to that month's first
hour. Defaults reproduce the 30-day (720 hourly epochs) command for 2012-04
through 2013-01. A failed month is reported and skipped so later months still run.

Options:
  --start-month YYYY-MM     First month, inclusive. Default: $START_MONTH
  --end-month YYYY-MM       Last month, inclusive. Default: $END_MONTH
  --enable-baseline         Run the BMs listed by --baseline-bm. Default: $ENABLE_BASELINE
  --enable-ablation         Run the BMs listed by --ablation-bm. Default: $ENABLE_ABLATION
  --enable-themis-varients  Run the BMs listed by --themis-varients-bm. Default: $ENABLE_THEMIS_VARIENTS
  --baseline-bm "BM..."    Baseline buffer managers. Default: "$BASELINE_BMS"
  --ablation-bm "BM..."    Ablation buffer managers. Default: "$ABLATION_BMS"
  --themis-varients-bm "BM..."
                            Themis reference and SBM variants. Default: "$THEMIS_VARIENTS_BMS"
  --loads "PERCENT..."      Common load percentages. Default: "$LOADS"
  --port-rate-gbps RATE     Common logical-port rate. Default: $PORT_RATE_GBPS
  --port-count N            Common logical-port count. Default: $PORT_COUNT
  --topology-yaml FILE      Common topology YAML. Default: $TOPOLOGY_YAML
  --matrix-mode MODE        Common matrix conversion mode. Default: $MATRIX_MODE
  --group-hash-mode MODE    Common group-weighted hash mode. Default: $GROUP_HASH_MODE
  --flow-start-mode MODE    Common flow-start mode. Default: $FLOW_START_MODE
  --flow-start-mean-us US   Common random flow-start mean. Default: $FLOW_START_MEAN_US
  --epoch-duration-us US    Common simulated epoch duration. Default: $EPOCH_DURATION_US
  --aggregate-epoch-count N
                            Hourly XML epochs aggregated per month. Default: $AGGREGATE_EPOCH_COUNT
  --epoch-sample-count N    Common epoch sample count. Default: $EPOCH_SAMPLE_COUNT
  --rng-seed N              Common ns-3 RNG seed. Default: $RNG_SEED
  --rng-run N               Common ns-3 RNG run/substream. Default: $RNG_RUN
  --parallel N              Per-month ns-3 case parallelism. Default: $PARALLEL
  --matrix-prepare-parallel N
                            Per-month matrix conversion parallelism.
                            Default: $MATRIX_PREPARE_PARALLEL
  --summary-parallel N      Per-month summary worker count. Default: $SUMMARY_PARALLEL
  --plot-parallel N         Per-month plot worker count. Default: $PLOT_PARALLEL
  --result-base DIR         Override the child runner result root for every month.
  --matrix-base DIR         Override the child runner matrix cache root for every month.
  --enable-baseline-plot    Render baseline summary plots.
  --enable-ablation-plot    Render ablation summary and module-order plots.
  --enable-themis-varients-plot
                            Render Themis reference and SBM variant summary plots.
  --enable-traffic-analysis-plot
                            Render flow-size CDF, heatmap, and hotspot plots.
  --dry-run                 Validate month inputs and print the child commands only.
  -h, --help                Show this help.
EOF
}

require_value() {
  if [[ $# -lt 2 ]]; then
    echo "$1 requires a value" >&2
    exit 1
  fi
}

while [[ $# -gt 0 ]]; do
  case "$1" in
    --start-month)
      require_value "$@"
      START_MONTH="$2"
      shift 2
      ;;
    --end-month)
      require_value "$@"
      END_MONTH="$2"
      shift 2
      ;;
    --enable-baseline)
      ENABLE_BASELINE="1"
      shift
      ;;
    --enable-ablation)
      ENABLE_ABLATION="1"
      shift
      ;;
    --enable-themis-varients)
      ENABLE_THEMIS_VARIENTS="1"
      shift
      ;;
    --baseline-bm)
      require_value "$@"
      BASELINE_BMS="$2"
      shift 2
      ;;
    --ablation-bm)
      require_value "$@"
      ABLATION_BMS="$2"
      shift 2
      ;;
    --themis-varients-bm)
      require_value "$@"
      THEMIS_VARIENTS_BMS="$2"
      shift 2
      ;;
    --loads)
      require_value "$@"
      LOADS="$2"
      shift 2
      ;;
    --port-rate-gbps)
      require_value "$@"
      PORT_RATE_GBPS="$2"
      shift 2
      ;;
    --port-count)
      require_value "$@"
      PORT_COUNT="$2"
      shift 2
      ;;
    --topology-yaml)
      require_value "$@"
      TOPOLOGY_YAML="$2"
      shift 2
      ;;
    --matrix-mode)
      require_value "$@"
      MATRIX_MODE="$2"
      shift 2
      ;;
    --group-hash-mode)
      require_value "$@"
      GROUP_HASH_MODE="$2"
      shift 2
      ;;
    --flow-start-mode)
      require_value "$@"
      FLOW_START_MODE="$2"
      shift 2
      ;;
    --flow-start-mean-us)
      require_value "$@"
      FLOW_START_MEAN_US="$2"
      shift 2
      ;;
    --epoch-duration-us)
      require_value "$@"
      EPOCH_DURATION_US="$2"
      shift 2
      ;;
    --aggregate-epoch-count)
      require_value "$@"
      AGGREGATE_EPOCH_COUNT="$2"
      shift 2
      ;;
    --epoch-sample-count)
      require_value "$@"
      EPOCH_SAMPLE_COUNT="$2"
      shift 2
      ;;
    --rng-seed)
      require_value "$@"
      RNG_SEED="$2"
      shift 2
      ;;
    --rng-run)
      require_value "$@"
      RNG_RUN="$2"
      shift 2
      ;;
    --parallel)
      require_value "$@"
      PARALLEL="$2"
      shift 2
      ;;
    --matrix-prepare-parallel)
      require_value "$@"
      MATRIX_PREPARE_PARALLEL="$2"
      shift 2
      ;;
    --summary-parallel)
      require_value "$@"
      SUMMARY_PARALLEL="$2"
      shift 2
      ;;
    --plot-parallel)
      require_value "$@"
      PLOT_PARALLEL="$2"
      shift 2
      ;;
    --result-base)
      require_value "$@"
      RESULT_BASE="$2"
      shift 2
      ;;
    --matrix-base)
      require_value "$@"
      MATRIX_BASE="$2"
      shift 2
      ;;
    --enable-baseline-plot)
      ENABLE_BASELINE_PLOT="1"
      shift
      ;;
    --enable-ablation-plot)
      ENABLE_ABLATION_PLOT="1"
      shift
      ;;
    --enable-themis-varients-plot)
      ENABLE_THEMIS_VARIENTS_PLOT="1"
      shift
      ;;
    --enable-traffic-analysis-plot)
      ENABLE_TRAFFIC_ANALYSIS_PLOT="1"
      shift
      ;;
    --dry-run)
      DRY_RUN="1"
      shift
      ;;
    -h|--help)
      usage
      exit 0
      ;;
    *)
      echo "unknown parameter: $1" >&2
      usage >&2
      exit 1
      ;;
  esac
done

validate_month() {
  local value="$1"
  local option="$2"

  if ! [[ "$value" =~ ^[0-9]{4}-(0[1-9]|1[0-2])$ ]]; then
    echo "$option must use YYYY-MM with a month from 01 to 12: $value" >&2
    exit 1
  fi
}

month_key() {
  printf '%s\n' "${1//-/}"
}

next_month() {
  local value="$1"
  local year="${value%-*}"
  local month="${value#*-}"

  if [[ "$month" == "12" ]]; then
    printf '%04d-01\n' "$((10#$year + 1))"
  else
    printf '%04d-%02d\n' "$((10#$year))" "$((10#$month + 1))"
  fi
}

validate_positive_integer() {
  local value="$1"
  local option="$2"

  if ! [[ "$value" =~ ^[0-9]+$ ]] || [[ "$value" -lt 1 ]]; then
    echo "$option must be a positive integer: $value" >&2
    exit 1
  fi
}

validate_month "$START_MONTH" "--start-month"
validate_month "$END_MONTH" "--end-month"
if (( 10#$(month_key "$START_MONTH") > 10#$(month_key "$END_MONTH") )); then
  echo "--start-month must not be later than --end-month" >&2
  exit 1
fi

validate_positive_integer "$AGGREGATE_EPOCH_COUNT" "--aggregate-epoch-count"
if [[ "$AGGREGATE_EPOCH_COUNT" -lt 2 ]]; then
  echo "--aggregate-epoch-count must be at least 2 for monthly aggregation" >&2
  exit 1
fi
validate_positive_integer "$EPOCH_SAMPLE_COUNT" "--epoch-sample-count"
validate_positive_integer "$PARALLEL" "--parallel"
validate_positive_integer "$MATRIX_PREPARE_PARALLEL" "--matrix-prepare-parallel"
validate_positive_integer "$SUMMARY_PARALLEL" "--summary-parallel"
validate_positive_integer "$PLOT_PARALLEL" "--plot-parallel"

for enable in "$ENABLE_BASELINE" "$ENABLE_ABLATION" "$ENABLE_THEMIS_VARIENTS" \
  "$ENABLE_BASELINE_PLOT" "$ENABLE_ABLATION_PLOT" "$ENABLE_THEMIS_VARIENTS_PLOT" \
  "$ENABLE_TRAFFIC_ANALYSIS_PLOT"; do
  if [[ "$enable" != "0" && "$enable" != "1" ]]; then
    echo "plot and BM enable switches must be 0 or 1" >&2
    exit 1
  fi
done

if [[ ! -x "$RUNNER" ]]; then
  echo "traffic-matrix runner is missing or not executable: $RUNNER" >&2
  exit 1
fi
if [[ ! -d "$BRAIN_INPUT_DIR" ]]; then
  echo "BRAIN input directory does not exist: $BRAIN_INPUT_DIR" >&2
  exit 1
fi
months=()
epoch_xml_paths=()
current_month="$START_MONTH"
while (( 10#$(month_key "$current_month") <= 10#$(month_key "$END_MONTH") )); do
  month_stamp=${current_month//-/}
  epoch_xml="$BRAIN_INPUT_DIR/demandMatrix_1min_${month_stamp}01-0000_brain.xml"
  if [[ ! -f "$epoch_xml" ]]; then
    echo "missing first hourly XML for $current_month: $epoch_xml" >&2
    exit 1
  fi
  months+=("$current_month")
  epoch_xml_paths+=("$epoch_xml")
  current_month=$(next_month "$current_month")
done

common_args=(
  --kind brain
  --topology-yaml "$TOPOLOGY_YAML"
  --ablation-bm "$ABLATION_BMS"
  --baseline-bm "$BASELINE_BMS"
  --themis-varients-bm "$THEMIS_VARIENTS_BMS"
  --loads "$LOADS"
  --port-rate-gbps "$PORT_RATE_GBPS"
  --port-count "$PORT_COUNT"
  --matrix-mode "$MATRIX_MODE"
  --group-hash-mode "$GROUP_HASH_MODE"
  --flow-start-mode "$FLOW_START_MODE"
  --flow-start-mean-us "$FLOW_START_MEAN_US"
  --epoch-duration-us "$EPOCH_DURATION_US"
  --aggregate-epochs
  --aggregate-epoch-count "$AGGREGATE_EPOCH_COUNT"
  --epoch-sample-count "$EPOCH_SAMPLE_COUNT"
  --rng-seed "$RNG_SEED"
  --rng-run "$RNG_RUN"
  --parallel "$PARALLEL"
  --matrix-prepare-parallel "$MATRIX_PREPARE_PARALLEL"
  --summary-parallel "$SUMMARY_PARALLEL"
  --plot-parallel "$PLOT_PARALLEL"
)

[[ "$ENABLE_BASELINE" == "1" ]] && common_args+=(--enable-baseline)
[[ "$ENABLE_ABLATION" == "1" ]] && common_args+=(--enable-ablation)
[[ "$ENABLE_THEMIS_VARIENTS" == "1" ]] && common_args+=(--enable-themis-varients)
[[ "$ENABLE_BASELINE_PLOT" == "1" ]] && common_args+=(--enable-baseline-plot)
[[ "$ENABLE_ABLATION_PLOT" == "1" ]] && common_args+=(--enable-ablation-plot)
[[ "$ENABLE_THEMIS_VARIENTS_PLOT" == "1" ]] && common_args+=(--enable-themis-varients-plot)
[[ "$ENABLE_TRAFFIC_ANALYSIS_PLOT" == "1" ]] && common_args+=(--enable-traffic-analysis-plot)

[[ -z "$RESULT_BASE" ]] || common_args+=(--result-base "$RESULT_BASE")
[[ -z "$MATRIX_BASE" ]] || common_args+=(--matrix-base "$MATRIX_BASE")

printf '[monthly] status=start start=%s end=%s months=%s aggregate_epoch_count=%s\n' \
  "$START_MONTH" "$END_MONTH" "${#months[@]}" "$AGGREGATE_EPOCH_COUNT"

succeeded_months=0
failed_months=0
for index in "${!months[@]}"; do
  month="${months[$index]}"
  epoch_xml="${epoch_xml_paths[$index]}"
  command=("$RUNNER" "${common_args[@]}" --epoch-xml "$epoch_xml")

  if [[ "$DRY_RUN" == "1" ]]; then
    printf '[monthly] month=%s status=dry-run index=%d/%d command=' \
      "$month" "$((index + 1))" "${#months[@]}"
    printf '%q ' "${command[@]}"
    printf '\n'
    continue
  fi

  printf '[monthly] month=%s status=start index=%d/%d xml=%s\n' \
    "$month" "$((index + 1))" "${#months[@]}" "$epoch_xml"
  if ! "${command[@]}"; then
    failed_months=$((failed_months + 1))
    printf '[monthly] month=%s status=fail index=%d/%d\n' \
      "$month" "$((index + 1))" "${#months[@]}" >&2
    continue
  fi
  succeeded_months=$((succeeded_months + 1))
  printf '[monthly] month=%s status=done index=%d/%d\n' \
    "$month" "$((index + 1))" "${#months[@]}"
done

if [[ "$DRY_RUN" == "1" ]]; then
  printf '[monthly] status=dry-run-complete months=%s\n' "${#months[@]}"
else
  printf '[monthly] status=complete months=%s succeeded=%s failed=%s\n' \
    "${#months[@]}" "$succeeded_months" "$failed_months"
  if [[ "$failed_months" -gt 0 ]]; then
    exit 1
  fi
fi
