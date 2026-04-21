#!/usr/bin/env bash

set -euo pipefail
shopt -s nullglob

REPO_ROOT=$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)
TEST_NAME="star-sim-test-03-matrix"
RESULT_BASE="results/star-sim-backbone-random-onoff"
MATRIX_BASE=""
OUTPUT_DIR=""
KIND="all"
TEST_BMS="dt-evict bbm occamy pushout dt-spill"
LOADS="0.3 0.4 0.5 0.6 0.7 0.8 0.9"
PORT_RATE_GBPS="100"
EPOCH_DURATION_US="100"
EPOCHS_PER_OUTPUT="1"
EPOCH_SAMPLE_COUNT="10"
MATRIX_MODE="oversubscribed_dst"
PKT_SIZE="1000"
LINK_DELAY_US="1"
MEASURE_WINDOW_US="1"
TRACE_PORT_COUNT="auto"
ENABLE_TRACING="1"
PREPARE_ONLY="0"
PARALLEL="1"
MEAN_ON_TIME_US="50"
PARETO_HURST="0.8"
HOST_QUEUE_MB="64"

GEANT22_INPUT_DIR="$REPO_ROOT/examples/hybrid-buffer/sndlib/directed-geant-uhlig-15min-over-4months-ALL"
GERMANY50_INPUT_DIR="$REPO_ROOT/examples/hybrid-buffer/sndlib/directed-germany50-DFN-aggregated-5min-over-1day"

usage() {
  cat <<EOF
usage: $0 [options]

Options:
  --kind KIND               all, geant22, or germany50. Default: $KIND
  --bm "BM..."              Buffer managers passed to ns-3. Default: "$TEST_BMS"
  --loads "L..."            Space-separated load list. Default: "$LOADS"
  --result-base DIR         Output root. Default: $RESULT_BASE
  --output-dir DIR          Exact output dir for a single kind/load/bm run. Default: derived from --result-base
  --matrix-base DIR         Matrix cache root. Default: <result-base>/matrices
  --port-rate-gbps RATE     Matrix port rate. Default: $PORT_RATE_GBPS
  --epoch-duration-us US    Matrix epoch duration. Default: $EPOCH_DURATION_US
  --epochs-per-output N     XML epochs per converted matrix file. Default: $EPOCHS_PER_OUTPUT
  --epoch-sample-count N    Random epoch files sampled per load. Default: $EPOCH_SAMPLE_COUNT
  --matrix-mode MODE        feasible or oversubscribed_dst. Default: $MATRIX_MODE
  --pkt-size BYTES          Packet size / MTU. Default: $PKT_SIZE
  --link-delay-us US        One-way link delay. Default: $LINK_DELAY_US
  --measure-window-us US    Trace measure window. Default: $MEASURE_WINDOW_US
  --trace-port-count N|auto Number of initial switch ports to trace. Default: $TRACE_PORT_COUNT
  --enable-tracing 0|1      Enable trace generation and plotting. Default: $ENABLE_TRACING
  --prepare-only 0|1        Generate missing matrix files without running ns-3. Default: $PREPARE_ONLY
  --parallel N              Number of experiments to run at once. Default: $PARALLEL
  --mean-on-time-us US      Mean Pareto OnTime in microseconds. Default: $MEAN_ON_TIME_US
  --pareto-hurst H          Pareto Hurst parameter for OnTime. Default: $PARETO_HURST
  --host-queue-mb MB        Sender host queue size in MiB. Default: $HOST_QUEUE_MB
  -h, --help                Show this help.
EOF
}

while [[ $# -gt 0 ]]; do
  case "$1" in
    --kind)
      KIND="$2"
      shift 2
      ;;
    --bm)
      TEST_BMS="$2"
      shift 2
      ;;
    --loads)
      LOADS="$2"
      shift 2
      ;;
    --result-base)
      RESULT_BASE="$2"
      shift 2
      ;;
    --output-dir)
      OUTPUT_DIR="$2"
      shift 2
      ;;
    --matrix-base)
      MATRIX_BASE="$2"
      shift 2
      ;;
    --port-rate-gbps)
      PORT_RATE_GBPS="$2"
      shift 2
      ;;
    --epoch-duration-us)
      EPOCH_DURATION_US="$2"
      shift 2
      ;;
    --epochs-per-output)
      EPOCHS_PER_OUTPUT="$2"
      shift 2
      ;;
    --epoch-sample-count)
      EPOCH_SAMPLE_COUNT="$2"
      shift 2
      ;;
    --matrix-mode)
      MATRIX_MODE="$2"
      shift 2
      ;;
    --pkt-size)
      PKT_SIZE="$2"
      shift 2
      ;;
    --link-delay-us)
      LINK_DELAY_US="$2"
      shift 2
      ;;
    --measure-window-us)
      MEASURE_WINDOW_US="$2"
      shift 2
      ;;
    --trace-port-count)
      TRACE_PORT_COUNT="$2"
      shift 2
      ;;
    --enable-tracing)
      ENABLE_TRACING="$2"
      shift 2
      ;;
    --prepare-only)
      PREPARE_ONLY="$2"
      shift 2
      ;;
    --parallel)
      PARALLEL="$2"
      shift 2
      ;;
    --mean-on-time-us)
      MEAN_ON_TIME_US="$2"
      shift 2
      ;;
    --pareto-hurst)
      PARETO_HURST="$2"
      shift 2
      ;;
    --host-queue-mb)
      HOST_QUEUE_MB="$2"
      shift 2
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

case "$KIND" in
  all|geant22|germany50) ;;
  *)
    echo "unsupported --kind: $KIND" >&2
    exit 1
    ;;
esac

case "$ENABLE_TRACING" in
  0|1) ;;
  *)
    echo "--enable-tracing must be 0 or 1" >&2
    exit 1
    ;;
esac

case "$PREPARE_ONLY" in
  0|1) ;;
  *)
    echo "--prepare-only must be 0 or 1" >&2
    exit 1
    ;;
esac

if ! [[ "$PARALLEL" =~ ^[0-9]+$ ]] || [[ "$PARALLEL" -lt 1 ]]; then
  echo "--parallel must be a positive integer" >&2
  exit 1
fi

if ! [[ "$EPOCHS_PER_OUTPUT" =~ ^[0-9]+$ ]] || [[ "$EPOCHS_PER_OUTPUT" -lt 1 ]]; then
  echo "--epochs-per-output must be a positive integer" >&2
  exit 1
fi

if ! [[ "$EPOCH_SAMPLE_COUNT" =~ ^[0-9]+$ ]] || [[ "$EPOCH_SAMPLE_COUNT" -lt 1 ]]; then
  echo "--epoch-sample-count must be a positive integer" >&2
  exit 1
fi

if [[ "$EPOCHS_PER_OUTPUT" -ne 1 ]]; then
  echo "--epochs-per-output must be 1 for per-epoch random sampling" >&2
  exit 1
fi

if [[ "$TRACE_PORT_COUNT" != "auto" ]] && ! [[ "$TRACE_PORT_COUNT" =~ ^[0-9]+$ ]]; then
  echo "--trace-port-count must be auto or a non-negative integer" >&2
  exit 1
fi

if [[ -z "$MATRIX_BASE" ]]; then
  MATRIX_BASE="$RESULT_BASE/matrices"
fi

kinds_to_run=()
if [[ "$KIND" == "all" ]]; then
  kinds_to_run=(geant22 germany50)
else
  kinds_to_run=("$KIND")
fi

input_dir_for_kind() {
  case "$1" in
    geant22)
      echo "$GEANT22_INPUT_DIR"
      ;;
    germany50)
      echo "$GERMANY50_INPUT_DIR"
      ;;
    *)
      echo "unsupported kind: $1" >&2
      exit 1
      ;;
  esac
}

matrix_kind_arg_for_kind() {
  case "$1" in
    geant22)
      echo "geant22"
      ;;
    germany50)
      echo "germany50"
      ;;
    *)
      echo "unsupported kind: $1" >&2
      exit 1
      ;;
  esac
}

trace_port_count_for_kind() {
  local kind="$1"
  if [[ "$TRACE_PORT_COUNT" != "auto" ]]; then
    echo "$TRACE_PORT_COUNT"
    return 0
  fi

  case "$kind" in
    geant22)
      echo 22
      ;;
    germany50)
      echo 50
      ;;
    *)
      echo "unsupported kind: $kind" >&2
      exit 1
      ;;
  esac
}

matrix_cache_config_text() {
  local input_dir="$1"
  local load="$2"
  cat <<EOF
input_dir=$input_dir
port_rate_gbps=$PORT_RATE_GBPS
epoch_duration_us=$EPOCH_DURATION_US
epochs_per_output=$EPOCHS_PER_OUTPUT
matrix_mode=$MATRIX_MODE
target_switch_load=$load
EOF
}

matrix_cache_matches_config() {
  local matrix_dir="$1"
  local input_dir="$2"
  local load="$3"
  local config_file="$matrix_dir/cache-config.txt"
  local part_files=("$matrix_dir"/part-*.txt)

  [[ -f "$config_file" ]] || return 1
  [[ -f "$matrix_dir/matrix.txt" ]] || return 1
  [[ "${#part_files[@]}" -gt 0 ]] || return 1
  [[ "$(< "$config_file")" == "$(matrix_cache_config_text "$input_dir" "$load")" ]]
}

plot_if_exists() {
  local input_file="$1"
  shift
  if [[ -f "$input_file" ]]; then
    python3 "$REPO_ROOT/scripts/plot-stats.py" -f "$input_file" "$@"
  fi
}

split_trace_files() {
  local test_name="$1"

  [[ -f "voq-stats-${test_name}.csv" ]] && \
    python "$REPO_ROOT/scripts/split-stats.py" -t "$test_name" -s voq-stats -k port priority
  [[ -f "packet-read-latency-${test_name}.csv" ]] && \
    python "$REPO_ROOT/scripts/split-stats.py" -t "$test_name" -s packet-read-latency -k port
  [[ -f "packet-admin-${test_name}.csv" ]] && \
    python "$REPO_ROOT/scripts/split-stats.py" -t "$test_name" -s packet-admin -k port
  [[ -f "egress-buffer-usage-${test_name}.csv" ]] && \
    python "$REPO_ROOT/scripts/split-stats.py" -t "$test_name" -s egress-buffer-usage -k port
  [[ -f "port-tx-complete-${test_name}.csv" ]] && \
    python "$REPO_ROOT/scripts/split-stats.py" -t "$test_name" -s port-tx-complete -k port

  return 0
}

plot_trace_files() {
  local test_name="$1"

  for file in voq-stats-"$test_name"-port-*-priority-*.csv; do
    local port
    local prio
    local base_out
    port=$(echo "$file" | sed -E "s/.*-port-([0-9]+)-.*/\1/")
    prio=$(echo "$file" | sed -E "s/.*-priority-([0-9]+)\.csv/\1/")
    base_out="port-${port}-priority-${prio}"

    plot_if_exists "$file" -x time -y sram_buffered_pkts dram_buffered_pkts total_buffered_pkts \
      -o "voq-buffered-pkts-${base_out}.png" --title "voq-buffered-pkts-${base_out}"
    plot_if_exists "$file" -x time -y sram_buffered_bytes dram_buffered_bytes total_buffered_bytes \
      -o "voq-buffered-bytes-${base_out}.png" --title "voq-buffered-bytes-${base_out}"
    plot_if_exists "$file" -x time -y total_dropped_bytes \
      -o "voq-drop-bytes-${base_out}.png" --title "voq-drop-bytes-${base_out}"
    plot_if_exists "$file" -x time -y total_dropped_pkts \
      -o "voq-drop-pkts-${base_out}.png" --title "voq-drop-pkts-${base_out}"
  done

  plot_if_exists "tm-stats-${test_name}.csv" -x time \
    -y sram_buffered_bytes dram_buffered_bytes total_buffered_bytes \
    -o tm-buffer-bytes.png --title tm-buffer-bytes
  plot_if_exists "tm-stats-${test_name}.csv" -x time \
    -y sram_buffered_pkts dram_buffered_pkts total_buffered_pkts \
    -o tm-buffer-pkts.png --title tm-buffer-pkts
  plot_if_exists "tm-stats-${test_name}.csv" -x time -y total_dropped_bytes \
    -o tm-drop-bytes.png --title tm-drop-bytes
  plot_if_exists "tm-stats-${test_name}.csv" -x time -y total_dropped_pkts \
    -o tm-drop-pkts.png --title tm-drop-pkts

  plot_if_exists "sram-buffer-usage-${test_name}.csv" -x time -y allocated_sram_bytes \
    -o sram-usage.png --title sram-usage
  plot_if_exists "sram-throughput-${test_name}.csv" -x end -y read_rate write_rate total_rate \
    -o sram-throughput.png --title sram-throughput
  plot_if_exists "dram-buffer-usage-${test_name}.csv" -x time -y allocated_dram_bytes \
    -o dram-usage.png --title dram-usage
  plot_if_exists "dram-throughput-${test_name}.csv" -x end -y read_rate write_rate total_rate \
    -o dram-throughput.png --title dram-throughput
  plot_if_exists "wcache-usage-${test_name}.csv" -x time -y allocated_wbuffer_bytes \
    -o wcache-usage.png --title wcache-usage
  plot_if_exists "wcache-throughput-${test_name}.csv" -x end -y read_rate write_rate total_rate \
    -o wcache-throughput.png --title wcache-throughput

  for file in port-throughput-"$test_name"-port-*.csv; do
    local port
    port=$(echo "$file" | sed -E "s/.*-port-([0-9]+)\.csv/\1/")
    plot_if_exists "$file" -x end -y send_rate \
      -o "port-${port}-throughput.png" --title "port-${port}-throughput"
  done

  for file in packet-read-latency-"$test_name"-port-*.csv; do
    local port
    port=$(echo "$file" | sed -E "s/.*-port-([0-9]+)\.csv/\1/")
    plot_if_exists "$file" -x time -y delay queuing_delay memory_delay actual_delay \
      -o "packet-read-latency-port-${port}.png" --title "packet-read-latency-port-${port}"
  done

  plot_if_exists "dram-scheduler-stats-${test_name}.csv" -x time \
    -y recv_write_bytes recv_write_pkts issue_write_bytes issue_write_pkts cancel_write_bytes cancel_write_pkts recv_read_bytes recv_read_pkts issue_read_bytes issue_read_pkts forward_read_bytes forward_read_pkts \
    -o "dram_scheduler-stats.png" --title "dram_scheduler-stats"

  for file in egress-buffer-usage-"$test_name"-port-*.csv; do
    local port
    port=$(echo "$file" | sed -E "s/.*-port-([0-9]+)\.csv/\1/")
    plot_if_exists "$file" -x time -y egress_buffer_usage \
      -o "egress-buffer-usage-port-${port}.png" --title "egress-buffer-usage-port-${port}"
  done

  return 0
}

run_case() {
  local target_dir="$1"
  local matrix_file="$2"
  local matrix_kind="$3"
  local bm="$4"
  local trace_port_count="$5"
  local sampled_parts_file="$6"

  mkdir -p "$target_dir"
  echo "RUNNING" > "$target_dir/case.status"
  cp "$REPO_ROOT/switch_HBM_config.yaml" "$target_dir/switch_HBM_config.yaml"
  cp "$matrix_file" "$target_dir/input-matrix.txt"
  printf "%s\n" "$matrix_file" > "$target_dir/input-matrix-source.txt"
  if [[ -n "$sampled_parts_file" && -f "$sampled_parts_file" ]]; then
    cp "$sampled_parts_file" "$target_dir/input-epochs.txt"
  fi

  "$REPO_ROOT/ns3" run --cwd="$target_dir" "$TEST_NAME --MatrixFile=$matrix_file --MatrixKind=$matrix_kind --bm=${bm^^} --PktSize=$PKT_SIZE --LinkDelayUs=$LINK_DELAY_US --MeasureWindowUs=$MEASURE_WINDOW_US --TracePortCount=$trace_port_count --EnableTracing=$ENABLE_TRACING --MeanOnTimeUs=$MEAN_ON_TIME_US --ParetoHurst=$PARETO_HURST --HostQueueMb=$HOST_QUEUE_MB"

  local flow_monitor="$target_dir/flow-monitor-${TEST_NAME}.xml"
  if [[ ! -s "$flow_monitor" ]]; then
    echo "missing or empty flow monitor output: $flow_monitor" >&2
    echo "FAILED" > "$target_dir/case.status"
    return 1
  fi
  if ! grep -q "<Flow " "$flow_monitor"; then
    echo "flow monitor has no flow records: $flow_monitor" >&2
    echo "FAILED" > "$target_dir/case.status"
    return 1
  fi

  if [[ "$ENABLE_TRACING" == "1" ]]; then
    local has_trace_data=0
    for trace_file in "$target_dir"/*-"$TEST_NAME".csv; do
      if [[ -f "$trace_file" && "$(wc -l < "$trace_file")" -gt 1 ]]; then
        has_trace_data=1
        break
      fi
    done
    if [[ "$has_trace_data" -eq 0 ]]; then
      echo "trace csv files contain no data rows in $target_dir" >&2
      echo "FAILED" > "$target_dir/case.status"
      return 1
    fi

    (
      cd "$target_dir"
      split_trace_files "$TEST_NAME"
      plot_trace_files "$TEST_NAME"
    )
  fi

  echo "OK" > "$target_dir/case.status"
}

PREPARED_MATRIX_DIR=""
SAMPLED_MATRIX_FILES=()
SAMPLED_MATRIX_FILE=""

prepare_matrix_files() {
  local kind="$1"
  local load="$2"
  local input_dir="$3"
  local matrix_dir="$MATRIX_BASE/$kind/load-${load}"
  local work_dir="$matrix_dir/convert-work"
  local generated_parts=()

  if matrix_cache_matches_config "$matrix_dir" "$input_dir" "$load"; then
    echo "using existing matrix files in: $matrix_dir"
    PREPARED_MATRIX_DIR="$matrix_dir"
    return 0
  fi

  echo "generating matrix files in: $matrix_dir"
  rm -rf "$work_dir"
  mkdir -p "$work_dir"

  python3 "$REPO_ROOT/examples/hybrid-buffer/tools/convert-sndlib-xml-to-backbone-matrix.py" \
    --input-dir "$input_dir" \
    --output-dir "$work_dir" \
    --epochs-per-output "$EPOCHS_PER_OUTPUT" \
    --mode "$MATRIX_MODE" \
    --port-rate-gbps "$PORT_RATE_GBPS" \
    --target-switch-load "$load" \
    --epoch-duration-us "$EPOCH_DURATION_US" \
    > "$work_dir/incast-eval.log" 2>&1

  generated_parts=("$work_dir"/part-*.txt)
  if [[ "${#generated_parts[@]}" -eq 0 ]]; then
    echo "converted matrix files not found in: $work_dir" >&2
    rm -rf "$work_dir"
    exit 1
  fi

  mkdir -p "$matrix_dir"
  rm -f "$matrix_dir"/part-*.txt \
        "$matrix_dir/matrix.txt" \
        "$matrix_dir/sampled-matrix.txt" \
        "$matrix_dir/incast-eval.log" \
        "$matrix_dir/sampled-parts.txt" \
        "$matrix_dir/cache-config.txt"
  mv "$work_dir"/part-*.txt "$matrix_dir"/
  mv "$work_dir/incast-eval.log" "$matrix_dir/incast-eval.log"
  cp "$matrix_dir/part-000.txt" "$matrix_dir/matrix.txt"
  matrix_cache_config_text "$input_dir" "$load" > "$matrix_dir/cache-config.txt"
  rm -rf "$work_dir"
  PREPARED_MATRIX_DIR="$matrix_dir"
}

sample_epoch_files() {
  local matrix_dir="$1"
  local selection_file="$matrix_dir/sampled-parts.txt"
  local part_files=("$matrix_dir"/part-*.txt)
  local sample_count="$EPOCH_SAMPLE_COUNT"

  if [[ "${#part_files[@]}" -eq 0 ]]; then
    echo "no part files found in $matrix_dir" >&2
    exit 1
  fi

  if [[ "$sample_count" -gt "${#part_files[@]}" ]]; then
    echo "requested $sample_count epochs, but only found ${#part_files[@]} in $matrix_dir; using all available" >&2
    sample_count="${#part_files[@]}"
  fi

  if [[ "$sample_count" -eq "${#part_files[@]}" ]]; then
    mapfile -t SAMPLED_MATRIX_FILES < <(printf "%s\n" "${part_files[@]}" | sort)
  else
    mapfile -t SAMPLED_MATRIX_FILES < <(printf "%s\n" "${part_files[@]}" | shuf -n "$sample_count" | sort)
  fi

  printf "%s\n" "${SAMPLED_MATRIX_FILES[@]##*/}" > "$selection_file"
  echo "selected $sample_count epoch file(s) for $matrix_dir"
  sed 's#^#  #' "$selection_file"
}

build_sampled_matrix() {
  local matrix_dir="$1"
  local output_file="$matrix_dir/sampled-matrix.txt"
  local first_file
  local num_ports
  local port_rate_gbps
  local epoch_duration_us
  local mode
  local index
  local sampled_count="${#SAMPLED_MATRIX_FILES[@]}"

  if [[ "$sampled_count" -eq 0 ]]; then
    echo "no sampled epoch files selected for $matrix_dir" >&2
    exit 1
  fi

  first_file="${SAMPLED_MATRIX_FILES[0]}"
  num_ports=$(awk '$1=="num_ports"{print $2; exit}' "$first_file")
  port_rate_gbps=$(awk '$1=="port_rate_gbps"{print $2; exit}' "$first_file")
  epoch_duration_us=$(awk '$1=="epoch_duration_us"{print $2; exit}' "$first_file")
  mode=$(awk '$1=="mode"{print $2; exit}' "$first_file")

  {
    echo "num_ports $num_ports"
    echo "port_rate_gbps $port_rate_gbps"
    echo "num_epochs $sampled_count"
    echo "epoch_duration_us $epoch_duration_us"
    echo "mode $mode"
    echo

    for index in "${!SAMPLED_MATRIX_FILES[@]}"; do
      echo "epoch $index"
      awk '
        BEGIN { capture = 0 }
        /^epoch / { capture = 1; next }
        capture && NF > 0 { print }
      ' "${SAMPLED_MATRIX_FILES[$index]}"
      if [[ "$index" -lt $((sampled_count - 1)) ]]; then
        echo
      fi
    done
  } > "$output_file"

  SAMPLED_MATRIX_FILE="$output_file"
}

echo "------------------------------------------"
echo "configuration:"
echo "  test: $TEST_NAME"
echo "  kind: $KIND"
echo "  bm: $TEST_BMS"
echo "  loads: $LOADS"
echo "  result base: $RESULT_BASE"
echo "  output dir: ${OUTPUT_DIR:-<derived>}"
echo "  matrix base: $MATRIX_BASE"
echo "  epoch duration us: $EPOCH_DURATION_US"
echo "  epoch sample count: $EPOCH_SAMPLE_COUNT"
echo "  mean on-time us: $MEAN_ON_TIME_US"
echo "  pareto hurst: $PARETO_HURST"
echo "  host queue mb: $HOST_QUEUE_MB"
echo "  trace port count: $TRACE_PORT_COUNT"
echo "  prepare only: $PREPARE_ONLY"
echo "  parallel: $PARALLEL"
echo "------------------------------------------"

if [[ "$PREPARE_ONLY" == "0" ]]; then
  (cd "$REPO_ROOT" && ./ns3 build "$TEST_NAME")
fi

running_jobs=0
failed=0

if [[ -n "$OUTPUT_DIR" ]]; then
  if [[ "${#kinds_to_run[@]}" -ne 1 || "$(wc -w <<< "$TEST_BMS")" -ne 1 || "$(wc -w <<< "$LOADS")" -ne 1 ]]; then
    echo "--output-dir can only be used with one --kind, one --bm, and one --loads value" >&2
    exit 1
  fi
fi

for kind in "${kinds_to_run[@]}"; do
  input_dir=$(input_dir_for_kind "$kind")
  matrix_kind=$(matrix_kind_arg_for_kind "$kind")
  trace_port_count=$(trace_port_count_for_kind "$kind")

  if [[ ! -d "$input_dir" ]]; then
    echo "missing SNDlib input dir for $kind: $input_dir" >&2
    exit 1
  fi

  for load in $LOADS; do
    prepare_matrix_files "$kind" "$load" "$input_dir"
    matrix_dir="$PREPARED_MATRIX_DIR"
    sample_epoch_files "$matrix_dir"
    build_sampled_matrix "$matrix_dir"
    matrix_file=$(cd "$(dirname "$SAMPLED_MATRIX_FILE")" && pwd)/$(basename "$SAMPLED_MATRIX_FILE")

    if [[ "$PREPARE_ONLY" == "1" ]]; then
      continue
    fi

    for bm in $TEST_BMS; do
      target_dir="$RESULT_BASE/$TEST_NAME/$kind/${bm^^}/load-${load}"
      if [[ -n "$OUTPUT_DIR" ]]; then
        target_dir="$OUTPUT_DIR"
      fi

      echo "------------------------------------------"
      echo "running kind=$kind load=$load bm=${bm^^}"
      echo "  sampled epochs: ${#SAMPLED_MATRIX_FILES[@]}"
      echo "  matrix file: $matrix_file"
      echo "  output dir: $target_dir"
      echo "------------------------------------------"

      rm -rf "$target_dir"
      mkdir -p "$target_dir"

      if [[ "$PARALLEL" -eq 1 ]]; then
        echo "running foreground $kind bm=${bm^^} load=$load output=$target_dir log=$target_dir/run.log"
        if (
          run_case "$target_dir" "$matrix_file" "$matrix_kind" "$bm" "$trace_port_count" "$matrix_dir/sampled-parts.txt"
        ) > "$target_dir/run.log" 2>&1; then
          echo "saved results to $target_dir"
          echo "saved results to $target_dir" >> "$target_dir/run.log"
        else
          echo "failed $kind bm=${bm^^} load=$load. Check $target_dir/run.log" >&2
          exit 1
        fi
      else
        (
          run_case "$target_dir" "$matrix_file" "$matrix_kind" "$bm" "$trace_port_count" "$matrix_dir/sampled-parts.txt"
          echo "saved results to $target_dir"
        ) > "$target_dir/run.log" 2>&1 &
        echo "started $kind bm=${bm^^} load=$load pid=$! output=$target_dir log=$target_dir/run.log"
        running_jobs=$((running_jobs + 1))

        if [[ "$running_jobs" -ge "$PARALLEL" ]]; then
          if ! wait -n; then
            failed=1
          fi
          running_jobs=$((running_jobs - 1))
        fi
      fi
    done
  done
done

while [[ "$running_jobs" -gt 0 ]]; do
  if ! wait -n; then
    failed=1
  fi
  running_jobs=$((running_jobs - 1))
done

if [[ "$failed" -ne 0 ]]; then
  echo "one or more background runs failed" >&2
  exit 1
fi
