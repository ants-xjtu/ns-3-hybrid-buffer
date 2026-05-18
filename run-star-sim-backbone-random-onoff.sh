#!/usr/bin/env bash

set -euo pipefail
shopt -s nullglob

REPO_ROOT=$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)
TEST_NAME="star-sim-backbone-matrix"
GEANT22_TOPOLOGY_YAML="$REPO_ROOT/examples/hybrid-buffer/star-sim-backbone-tests/scenarios/topologyBackboneStar22Port4MB.yaml"
GERMANY50_TOPOLOGY_YAML="$REPO_ROOT/examples/hybrid-buffer/star-sim-backbone-tests/scenarios/topologyBackboneStar50Port8MB.yaml"
RESULT_BASE="results/star-sim-backbone-random-onoff"
MATRIX_BASE="$REPO_ROOT/examples/hybrid-buffer/star-sim-backbone-tests/matrices/random-onoff"
OUTPUT_DIR=""
KIND="all"
TEST_BMS="dt-evict bbm occamy pushout themis"
LOADS="0.3 0.4 0.5 0.6 0.7 0.8 0.9"
PORT_RATE_GBPS="100"
EPOCH_DURATION_US="1000"
EPOCHS_PER_OUTPUT="1"
EPOCH_SAMPLE_COUNT="10"
EPOCH_SELECTION_STRATEGIES="worst random"
MATRIX_MODE="oversubscribed_dst"
PKT_SIZE="1000"
LINK_DELAY_US="1"
MEASURE_WINDOW_US="1"
TRACE_PORT_COUNT="auto"
ENABLE_TRACING="1"
PREPARE_ONLY="0"
PARALLEL="all"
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
  --matrix-base DIR         Matrix cache root. Default: $MATRIX_BASE
  --port-rate-gbps RATE     Matrix port rate. Default: $PORT_RATE_GBPS
  --epoch-duration-us US    Matrix epoch duration. Default: $EPOCH_DURATION_US
  --epochs-per-output N     XML epochs per converted matrix file. Default: $EPOCHS_PER_OUTPUT
  --epoch-sample-count N    Number of epoch files selected per load. Default: $EPOCH_SAMPLE_COUNT
  --epoch-selection-strategy "NAME..."
                            Epoch selection strategies: worst and/or random. Default: "$EPOCH_SELECTION_STRATEGIES"
  --matrix-mode MODE        feasible or oversubscribed_dst. Default: $MATRIX_MODE
  --pkt-size BYTES          Packet size / MTU. Default: $PKT_SIZE
  --link-delay-us US        One-way link delay. Default: $LINK_DELAY_US
  --measure-window-us US    Trace measure window. Default: $MEASURE_WINDOW_US
  --trace-port-count N|auto Number of initial switch ports to trace. Default: $TRACE_PORT_COUNT
  --geant22-topology-yaml FILE
                            Topology YAML for geant22. Default: $GEANT22_TOPOLOGY_YAML
  --germany50-topology-yaml FILE
                            Topology YAML for germany50. Default: $GERMANY50_TOPOLOGY_YAML
  --enable-tracing 0|1      Enable trace generation and plotting. Default: $ENABLE_TRACING
  --prepare-only 0|1        Generate missing matrix files without running ns-3. Default: $PREPARE_ONLY
  --parallel N|all          Number of kind/load groups to run at once. Each epoch runs all BMs in parallel. Default: $PARALLEL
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
    --epoch-selection-strategy)
      EPOCH_SELECTION_STRATEGIES="$2"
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
    --geant22-topology-yaml)
      GEANT22_TOPOLOGY_YAML="$2"
      shift 2
      ;;
    --germany50-topology-yaml)
      GERMANY50_TOPOLOGY_YAML="$2"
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

if [[ "$PARALLEL" != "all" ]] && { ! [[ "$PARALLEL" =~ ^[0-9]+$ ]] || [[ "$PARALLEL" -lt 1 ]]; }; then
  echo "--parallel must be 'all' or a positive integer" >&2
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

if [[ -z "$EPOCH_SELECTION_STRATEGIES" ]]; then
  echo "--epoch-selection-strategy must not be empty" >&2
  exit 1
fi

for selection_strategy in $EPOCH_SELECTION_STRATEGIES; do
  case "$selection_strategy" in
    worst|random) ;;
    *)
      echo "--epoch-selection-strategy must contain only worst and/or random" >&2
      exit 1
      ;;
  esac
done

if [[ "$EPOCHS_PER_OUTPUT" -ne 1 ]]; then
  echo "--epochs-per-output must be 1 for per-epoch incast ranking" >&2
  exit 1
fi

if [[ "$TRACE_PORT_COUNT" != "auto" ]] && ! [[ "$TRACE_PORT_COUNT" =~ ^[0-9]+$ ]]; then
  echo "--trace-port-count must be auto or a non-negative integer" >&2
  exit 1
fi

kinds_to_run=()
if [[ "$KIND" == "all" ]]; then
  kinds_to_run=(geant22 germany50)
else
  kinds_to_run=("$KIND")
fi

test_name_for_kind() {
  echo "$TEST_NAME"
}

LOAD_GROUP_COUNT=$(( ${#kinds_to_run[@]} * $(wc -w <<< "$LOADS") ))
LOAD_GROUP_COUNT=$(( LOAD_GROUP_COUNT * $(wc -w <<< "$EPOCH_SELECTION_STRATEGIES") ))
if [[ "$PARALLEL" == "all" ]]; then
  PARALLEL_GROUP_LIMIT="$LOAD_GROUP_COUNT"
else
  PARALLEL_GROUP_LIMIT="$PARALLEL"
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

topology_yaml_for_kind() {
  case "$1" in
    geant22)
      echo "$GEANT22_TOPOLOGY_YAML"
      ;;
    germany50)
      echo "$GERMANY50_TOPOLOGY_YAML"
      ;;
    *)
      echo "unsupported kind: $1" >&2
      exit 1
      ;;
  esac
}

resolve_binary() {
  local program="$1"
  local optimized="$REPO_ROOT/build/examples/hybrid-buffer/ns3.37-${program}-optimized"
  local default="$REPO_ROOT/build/examples/hybrid-buffer/ns3.37-${program}-default"

  if [[ -x "$optimized" ]]; then
    printf '%s\n' "$optimized"
    return 0
  fi
  if [[ -x "$default" ]]; then
    printf '%s\n' "$default"
    return 0
  fi

  echo "expected built binary not found: $optimized or $default" >&2
  exit 1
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
  [[ -f "$matrix_dir/incast-eval.log" ]] || return 1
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

strategy_results_root() {
  local kind="$1"
  local selection_strategy="$2"

  echo "$RESULT_BASE/${kind}-${selection_strategy}"
}

run_case() {
  local binary_path="$1"
  local sim_name="$2"
  local target_dir="$3"
  local matrix_file="$4"
  local matrix_kind="$5"
  local bm="$6"
  local trace_port_count="$7"
  local sampled_parts_file="$8"
  local selection_strategy="$9"
  local topology_yaml="${10}"

  mkdir -p "$target_dir"
  echo "RUNNING" > "$target_dir/case.status"
  cp "$matrix_file" "$target_dir/input-matrix.txt"
  printf "%s\n" "$matrix_file" > "$target_dir/input-matrix-source.txt"
  if [[ -n "$sampled_parts_file" && -f "$sampled_parts_file" ]]; then
    cp "$sampled_parts_file" "$target_dir/input-epochs.txt"
    cp "$sampled_parts_file" "$target_dir/input-epochs-${selection_strategy}.txt"
  fi
  printf "%s\n" "$selection_strategy" > "$target_dir/epoch-selection-strategy.txt"

  "$binary_path" \
    "--SelfTest=0" \
    "--SimName=$sim_name" \
    "--OutputDir=$target_dir" \
    "--MatrixFile=$matrix_file" \
    "--MatrixKind=$matrix_kind" \
    "--bm=${bm,,}" \
    "--TopologyYaml=$topology_yaml" \
    "--PortRateGbps=$PORT_RATE_GBPS" \
    "--PktSize=$PKT_SIZE" \
    "--LinkDelayUs=$LINK_DELAY_US" \
    "--MeasureWindowUs=$MEASURE_WINDOW_US" \
    "--TracePortCount=$trace_port_count" \
    "--EnableTracing=$ENABLE_TRACING" \
    "--MeanOnTimeUs=$MEAN_ON_TIME_US" \
    "--ParetoHurst=$PARETO_HURST" \
    "--HostQueueMb=$HOST_QUEUE_MB"

  local flow_monitor="$target_dir/flow-monitor/flow-monitor-${sim_name}.xml"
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
    local tm_stats="$target_dir/tm-stats-${sim_name}.csv"
    if [[ ! -f "$tm_stats" || "$(wc -l < "$tm_stats")" -le 1 ]]; then
      echo "trace csv files contain no data rows in $target_dir" >&2
      echo "FAILED" > "$target_dir/case.status"
      return 1
    fi
  fi

  echo "OK" > "$target_dir/case.status"
}

PREPARED_MATRIX_DIR=""
SAMPLED_MATRIX_FILES=()
SAMPLED_MATRIX_FILE=""
SAMPLED_PARTS_FILE=""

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
        "$matrix_dir"/sampled-matrix*.txt \
        "$matrix_dir/incast-eval.log" \
        "$matrix_dir"/sampled-parts*.txt \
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
  local selection_strategy="$2"
  local selection_file="$matrix_dir/sampled-parts-${selection_strategy}.txt"
  local incast_log="$matrix_dir/incast-eval.log"
  local part_files=("$matrix_dir"/part-*.txt)
  local sample_count="$EPOCH_SAMPLE_COUNT"
  local selected_part_names=()
  local part_name

  if [[ "${#part_files[@]}" -eq 0 ]]; then
    echo "no part files found in $matrix_dir" >&2
    exit 1
  fi

  if [[ "$sample_count" -gt "${#part_files[@]}" ]]; then
    echo "requested $sample_count epochs, but only found ${#part_files[@]} in $matrix_dir; using all available" >&2
    sample_count="${#part_files[@]}"
  fi

  case "$selection_strategy" in
    worst)
      if [[ ! -f "$incast_log" ]]; then
        echo "missing incast evaluation log in $matrix_dir" >&2
        exit 1
      fi

      mapfile -t selected_part_names < <(
        awk '
          /^epoch [0-9]+ oversubscribed_receivers=[0-9]+ topk_oversubscribed=[0-9]+$/ {
            epoch = $2 + 0
            split($3, metric, "=")
            oversubscribed[epoch] = metric[2] + 0
            split($4, metric, "=")
            topk[epoch] = metric[2] + 0
            next
          }
          /part-[0-9]+\.txt kept_input_epochs=[0-9]+-[0-9]+$/ {
            part = $1
            sub(/^.*\//, "", part)
            split($2, mapping, "=")
            split(mapping[2], epoch_range, "-")
            if ((epoch_range[1] + 0) == (epoch_range[2] + 0)) {
              epoch_to_part[epoch_range[1] + 0] = part
            }
          }
          END {
            for (epoch in epoch_to_part) {
              printf "%09d %09d %09d %s\n", oversubscribed[epoch], topk[epoch], epoch, epoch_to_part[epoch]
            }
          }
        ' "$incast_log" \
          | sort -k1,1nr -k2,2nr -k3,3n \
          | head -n "$sample_count" \
          | awk '{ print $4 }'
      )
      ;;
    random)
      mapfile -t selected_part_names < <(
        printf "%s\n" "${part_files[@]##*/}" | shuf | head -n "$sample_count"
      )
      ;;
  esac

  if [[ "${#selected_part_names[@]}" -eq 0 ]]; then
    echo "failed to select epoch files in $matrix_dir with strategy $selection_strategy" >&2
    exit 1
  fi

  SAMPLED_MATRIX_FILES=()
  for part_name in "${selected_part_names[@]}"; do
    SAMPLED_MATRIX_FILES+=("$matrix_dir/$part_name")
  done

  printf "%s\n" "${SAMPLED_MATRIX_FILES[@]##*/}" > "$selection_file"
  cp "$selection_file" "$matrix_dir/sampled-parts.txt"
  SAMPLED_PARTS_FILE="$selection_file"
  echo "selected $sample_count $selection_strategy epoch file(s) for $matrix_dir"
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

target_root_dir() {
  local kind="$1"
  local bm="$2"
  local load="$3"
  local selection_strategy="$4"

  if [[ -n "$OUTPUT_DIR" ]]; then
    echo "$OUTPUT_DIR"
  else
    echo "$(strategy_results_root "$kind" "$selection_strategy")/$kind/${bm^^}/load-${load}"
  fi
}

prepare_group_output_dirs() {
  local kind="$1"
  local load="$2"
  local selection_file="$3"
  local selection_strategy="$4"
  local target_root
  local bm

  for bm in $TEST_BMS; do
    target_root=$(target_root_dir "$kind" "$bm" "$load" "$selection_strategy")
    rm -rf "$target_root"
    mkdir -p "$target_root"
    cp "$selection_file" "$target_root/selected-epochs.txt"
    cp "$selection_file" "$target_root/selected-epochs-${selection_strategy}.txt"
    printf "%s\n" "$selection_strategy" > "$target_root/epoch-selection-strategy.txt"
  done
}

run_epoch_for_group() {
  local kind="$1"
  local load="$2"
  local test_name="$3"
  local matrix_kind="$4"
  local trace_port_count="$5"
  local matrix_file="$6"
  local selection_file="$7"
  local epoch_label="$8"
  local selection_strategy="$9"
  local topology_yaml="${10}"
  local target_root
  local target_dir
  local bm
  local pids=()
  local pids_bm=()
  local pids_target=()
  local failed=0
  local index
  local sim_name

  for bm in $TEST_BMS; do
    target_root=$(target_root_dir "$kind" "$bm" "$load" "$selection_strategy")
    target_dir="$target_root/$epoch_label"
    sim_name="${test_name}-${selection_strategy}-${kind}-load${load/./}-${bm,,}-${epoch_label}"
    mkdir -p "$target_dir"
    echo "started strategy=$selection_strategy kind=$kind load=$load epoch=$epoch_label bm=${bm^^} output=$target_dir log=$target_dir/run.log"
    (
      run_case "$BINARY_PATH" "$sim_name" "$target_dir" "$matrix_file" "$matrix_kind" "$bm" "$trace_port_count" "$selection_file" "$selection_strategy" "$topology_yaml"
      echo "saved results to $target_dir"
    ) > "$target_dir/run.log" 2>&1 &
    pids+=("$!")
    pids_bm+=("$bm")
    pids_target+=("$target_dir")
  done

  for index in "${!pids[@]}"; do
    if ! wait "${pids[$index]}"; then
      echo "failed strategy=$selection_strategy $kind bm=${pids_bm[$index]^^} load=$load epoch=$epoch_label. Check ${pids_target[$index]}/run.log" >&2
      failed=1
    fi
  done

  return "$failed"
}

run_kind_load_group() {
  local kind="$1"
  local load="$2"
  local input_dir="$3"
  local test_name="$4"
  local matrix_kind="$5"
  local trace_port_count="$6"
  local selection_strategy="$7"
  local topology_yaml="$8"
  local matrix_dir
  local selection_file
  local epoch_count
  local epoch_index=0
  local epoch_file
  local epoch_label
  local matrix_file

  prepare_matrix_files "$kind" "$load" "$input_dir"
  matrix_dir="$PREPARED_MATRIX_DIR"
  sample_epoch_files "$matrix_dir" "$selection_strategy"

  if [[ "$PREPARE_ONLY" == "1" ]]; then
    return 0
  fi

  selection_file="$SAMPLED_PARTS_FILE"
  prepare_group_output_dirs "$kind" "$load" "$selection_file" "$selection_strategy"
  epoch_count="${#SAMPLED_MATRIX_FILES[@]}"

  for epoch_file in "${SAMPLED_MATRIX_FILES[@]}"; do
    epoch_index=$((epoch_index + 1))
    epoch_label="$(basename "$epoch_file" .txt)"
    matrix_file=$(cd "$(dirname "$epoch_file")" && pwd)/$(basename "$epoch_file")

    echo "------------------------------------------"
    echo "running strategy=$selection_strategy kind=$kind load=$load epoch=$epoch_index/$epoch_count source=$epoch_label"
    echo "  algorithms: $TEST_BMS"
    echo "  matrix file: $matrix_file"
    echo "------------------------------------------"

    if ! run_epoch_for_group \
      "$kind" \
      "$load" \
      "$test_name" \
      "$matrix_kind" \
      "$trace_port_count" \
      "$matrix_file" \
      "$selection_file" \
      "$epoch_label" \
      "$selection_strategy" \
      "$topology_yaml"; then
      return 1
    fi
  done
}

run_summary() {
  local kind
  local test_name
  local selection_strategy
  local results_root
  local summary_dir
  local seen_run_roots=()
  local already_seen

  for selection_strategy in $EPOCH_SELECTION_STRATEGIES; do
    for kind in "${kinds_to_run[@]}"; do
      test_name=$(test_name_for_kind "$kind")
      results_root=$(strategy_results_root "$kind" "$selection_strategy")
      already_seen=0
      for seen_root in "${seen_run_roots[@]}"; do
        if [[ "$seen_root" == "$results_root" ]]; then
          already_seen=1
          break
        fi
      done
      if [[ "$already_seen" -eq 1 ]]; then
        continue
      fi
      seen_run_roots+=("$results_root")
      summary_dir="$results_root/summary-${selection_strategy}"

      echo "------------------------------------------"
      echo "generating summary"
      echo "  strategy: $selection_strategy"
      echo "  test: $test_name"
      echo "  results root: $results_root"
      echo "  summary dir: $summary_dir"
      echo "------------------------------------------"

      python3 "$REPO_ROOT/examples/hybrid-buffer/tools/plot_random_onoff_summary.py" \
        --results-root "$results_root" \
        --output-dir "$summary_dir" \
        --log-level INFO
    done
  done
}

echo "------------------------------------------"
echo "configuration:"
echo "  test: $TEST_NAME"
echo "  geant22 topology: $GEANT22_TOPOLOGY_YAML"
echo "  germany50 topology: $GERMANY50_TOPOLOGY_YAML"
echo "  kind: $KIND"
echo "  bm: $TEST_BMS"
echo "  loads: $LOADS"
echo "  result base: $RESULT_BASE"
echo "  output dir: ${OUTPUT_DIR:-<derived>}"
echo "  matrix base: $MATRIX_BASE"
echo "  epoch duration us: $EPOCH_DURATION_US"
echo "  epoch sample count: $EPOCH_SAMPLE_COUNT"
echo "  epoch selection strategies: $EPOCH_SELECTION_STRATEGIES"
echo "  mean on-time us: $MEAN_ON_TIME_US"
echo "  pareto hurst: $PARETO_HURST"
echo "  host queue mb: $HOST_QUEUE_MB"
echo "  trace port count: $TRACE_PORT_COUNT"
echo "  prepare only: $PREPARE_ONLY"
echo "  parallel kind/load groups requested: $PARALLEL"
echo "  parallel kind/load groups active: $PARALLEL_GROUP_LIMIT"
echo "------------------------------------------"

if [[ "$PREPARE_ONLY" == "0" ]]; then
  (cd "$REPO_ROOT" && ./ns3 build "$TEST_NAME")
  BINARY_PATH="$(resolve_binary "$TEST_NAME")"
fi

running_jobs=0
failed=0

if [[ -n "$OUTPUT_DIR" ]]; then
  if [[ "${#kinds_to_run[@]}" -ne 1 || "$(wc -w <<< "$TEST_BMS")" -ne 1 || "$(wc -w <<< "$LOADS")" -ne 1 || "$(wc -w <<< "$EPOCH_SELECTION_STRATEGIES")" -ne 1 ]]; then
    echo "--output-dir can only be used with one --kind, one --bm, one --loads value, and one --epoch-selection-strategy" >&2
    exit 1
  fi
fi

for selection_strategy in $EPOCH_SELECTION_STRATEGIES; do
  for kind in "${kinds_to_run[@]}"; do
    input_dir=$(input_dir_for_kind "$kind")
    test_name=$(test_name_for_kind "$kind")
    matrix_kind=$(matrix_kind_arg_for_kind "$kind")
    trace_port_count=$(trace_port_count_for_kind "$kind")
    topology_yaml=$(topology_yaml_for_kind "$kind")

    if [[ ! -d "$input_dir" ]]; then
      echo "missing SNDlib input dir for $kind: $input_dir" >&2
      exit 1
    fi
    if [[ ! -f "$topology_yaml" ]]; then
      echo "missing topology YAML for $kind: $topology_yaml" >&2
      exit 1
    fi

    for load in $LOADS; do
      if [[ "$PARALLEL_GROUP_LIMIT" -eq 1 ]]; then
        if ! run_kind_load_group "$kind" "$load" "$input_dir" "$test_name" "$matrix_kind" "$trace_port_count" "$selection_strategy" "$topology_yaml"; then
          exit 1
        fi
        continue
      fi

      (
        run_kind_load_group "$kind" "$load" "$input_dir" "$test_name" "$matrix_kind" "$trace_port_count" "$selection_strategy" "$topology_yaml"
      ) &
      echo "started group strategy=$selection_strategy kind=$kind load=$load pid=$!"
      running_jobs=$((running_jobs + 1))

      if [[ "$running_jobs" -ge "$PARALLEL_GROUP_LIMIT" ]]; then
        if ! wait -n; then
          failed=1
        fi
        running_jobs=$((running_jobs - 1))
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

if [[ "$PREPARE_ONLY" == "1" ]]; then
  echo "prepare-only requested; no simulations launched"
  exit 0
fi

echo "automatic summary generation is disabled; run plot_random_onoff_summary.py explicitly if needed"
