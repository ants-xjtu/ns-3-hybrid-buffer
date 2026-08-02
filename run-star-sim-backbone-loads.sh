#!/usr/bin/env bash

set -euo pipefail
shopt -s nullglob

REPO_ROOT=$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)
TEST_NAME="star-sim-backbone-matrix"
GEANT22_TOPOLOGY_YAML="$REPO_ROOT/examples/hybrid-buffer/star-sim-backbone-tests/scenarios/topologyBackboneStarGeant22Port4MB.yaml"
GERMANY17_TOPOLOGY_YAML="$REPO_ROOT/examples/hybrid-buffer/star-sim-backbone-tests/scenarios/topologyBackboneStarGermany17Port4MB.yaml"
BRAIN_TOPOLOGY_YAML="$REPO_ROOT/examples/hybrid-buffer/star-sim-backbone-tests/scenarios/topologyBackboneStarBrain152Port4MB.yaml"
GERMANY50_TOPOLOGY_YAML="$REPO_ROOT/examples/hybrid-buffer/star-sim-backbone-tests/scenarios/topologyBackboneStarGermany50Port8MB.yaml"
RESULT_BASE="$REPO_ROOT/results/star-sim-backbone/traffic-matrix"
MATRIX_BASE="$REPO_ROOT/examples/hybrid-buffer/star-sim-backbone-tests/matrices/loads"
OUTPUT_DIR=""
KIND="all"
TEST_BMS="dt-evict bbm bbm-reactive bbm-pushout bbm-bandwidth-agnostic occamy pushout dt-spill dt-bandwidth-aware dt-proactive"
LOADS="0.3 0.4 0.5 0.6 0.7 0.8 0.9"
PORT_RATE_GBPS="100"
EPOCH_DURATION_US="100"
EPOCHS_PER_OUTPUT="100"
MATRIX_MODE="oversubscribed_dst"
ZIPF_ALPHA="0.8"
MTU="1000"
PKT_SIZE="972"
LINK_DELAY_US="1"
MEASURE_WINDOW_US="1"
TRACE_PORT_COUNT="auto"
ENABLE_TRACING="1"
PREPARE_ONLY="0"
PARALLEL="1"

GEANT22_INPUT_DIR="$REPO_ROOT/examples/hybrid-buffer/sndlib/directed-geant-uhlig-15min-over-4months-ALL"
GERMANY17_INPUT_DIR="$REPO_ROOT/examples/hybrid-buffer/sndlib/directed-nobel-germany-DFN-aggregated-5min-over-1day"
BRAIN_INPUT_DIR="$REPO_ROOT/examples/hybrid-buffer/sndlib/directed-brain-1hour-over-375day"
GERMANY50_INPUT_DIR="$REPO_ROOT/examples/hybrid-buffer/sndlib/directed-germany50-DFN-aggregated-5min-over-1day"

usage() {
  cat <<EOF
usage: $0 [options]

Options:
  --kind KIND               all, brain, geant22, germany17, or germany50. Default: $KIND
  --bm "BM..."              Buffer managers passed to ns-3. Default: "$TEST_BMS"
  --loads "L..."            Space-separated load list. Default: "$LOADS"
  --result-base DIR         Output root. Default: $RESULT_BASE
  --output-dir DIR          Exact output dir for a single kind/load run. Default: derived from --result-base
  --matrix-base DIR         Matrix cache root. Default: $MATRIX_BASE
  --port-rate-gbps RATE     Matrix port rate. Default: $PORT_RATE_GBPS
  --epoch-duration-us US    Matrix epoch duration. Default: $EPOCH_DURATION_US
  --epochs-per-output N     XML epochs per converted matrix file. Default: $EPOCHS_PER_OUTPUT
  --matrix-mode MODE        feasible, oversubscribed_dst, balanced_incast, or zipf_incast. Default: $MATRIX_MODE
  --zipf-alpha A           Zipf alpha for zipf_incast. Default: $ZIPF_ALPHA
  --mtu BYTES               Link MTU. Default: $MTU
  --pkt-size BYTES          UDP payload size. Default: $PKT_SIZE
  --link-delay-us US        One-way link delay. Default: $LINK_DELAY_US
  --measure-window-us US    Trace measure window. Default: $MEASURE_WINDOW_US
  --trace-port-count N|auto Number of initial switch ports to trace. Default: $TRACE_PORT_COUNT
  --brain-topology-yaml FILE
                            Topology YAML for brain. Default: $BRAIN_TOPOLOGY_YAML
  --geant22-topology-yaml FILE
                            Topology YAML for geant22. Default: $GEANT22_TOPOLOGY_YAML
  --germany17-topology-yaml FILE
                            Topology YAML for germany17. Default: $GERMANY17_TOPOLOGY_YAML
  --germany50-topology-yaml FILE
                            Topology YAML for germany50. Default: $GERMANY50_TOPOLOGY_YAML
  --enable-tracing 0|1      Enable trace generation and plotting. Default: $ENABLE_TRACING
  --prepare-only 0|1        Generate missing matrix files without running ns-3. Default: $PREPARE_ONLY
  --parallel N              Number of experiments to run at once. Default: $PARALLEL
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
    --matrix-mode)
      MATRIX_MODE="$2"
      shift 2
      ;;
    --zipf-alpha)
      ZIPF_ALPHA="$2"
      shift 2
      ;;
    --mtu)
      MTU="$2"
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
    --brain-topology-yaml)
      BRAIN_TOPOLOGY_YAML="$2"
      shift 2
      ;;
    --geant22-topology-yaml)
      GEANT22_TOPOLOGY_YAML="$2"
      shift 2
      ;;
    --germany17-topology-yaml)
      GERMANY17_TOPOLOGY_YAML="$2"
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
  all|brain|geant22|germany17|germany50) ;;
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

if [[ "$TRACE_PORT_COUNT" != "auto" ]] && ! [[ "$TRACE_PORT_COUNT" =~ ^[0-9]+$ ]]; then
  echo "--trace-port-count must be auto or a non-negative integer" >&2
  exit 1
fi

kinds_to_run=()
if [[ "$KIND" == "all" ]]; then
  kinds_to_run=(brain geant22 germany17 germany50)
else
  kinds_to_run=("$KIND")
fi

test_name_for_kind() {
  echo "$TEST_NAME"
}

input_dir_for_kind() {
  case "$1" in
    brain)
      echo "$BRAIN_INPUT_DIR"
      ;;
    geant22)
      echo "$GEANT22_INPUT_DIR"
      ;;
    germany17)
      echo "$GERMANY17_INPUT_DIR"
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

host_node_id_regex_for_kind() {
  case "$1" in
    brain)
      echo ".*[0-9]+"
      ;;
    *)
      echo ".*"
      ;;
  esac
}

prefix_isolated_port_count_for_kind() {
  if [[ "$1" == "brain" ]] && (( PORT_COUNT >= 9 && PORT_COUNT < 152 )); then
    echo "$PORT_COUNT"
  else
    echo 0
  fi
}

matrix_kind_arg_for_kind() {
  case "$1" in
    brain)
      echo "auto"
      ;;
    geant22)
      echo "geant22"
      ;;
    germany17)
      # The simulator currently validates named 22- and 50-port matrices only.
      # auto still validates the converted matrix against the 17-host topology.
      echo "auto"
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
    brain)
      echo 152
      ;;
    geant22)
      echo 22
      ;;
    germany17)
      echo 17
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
    brain)
      echo "$BRAIN_TOPOLOGY_YAML"
      ;;
    geant22)
      echo "$GEANT22_TOPOLOGY_YAML"
      ;;
    germany17)
      echo "$GERMANY17_TOPOLOGY_YAML"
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

archive_new_results() {
  local marker="$1"
  local target_dir="$2"

  mkdir -p "$target_dir"
  find . -maxdepth 1 -type f -newer "$marker" \
    \( -name "*.pcap" -o -name "*.tr" -o -name "*.csv" -o -name "*.plt" -o -name "*.xml" -o -name "*.png" \) \
    -exec mv {} "$target_dir/" \;
}

run_case() {
  local binary_path="$1"
  local sim_name="$2"
  local target_dir="$3"
  local matrix_file="$4"
  local matrix_kind="$5"
  local bm="$6"
  local trace_port_count="$7"
  local topology_yaml="$8"

  mkdir -p "$target_dir"
  echo "RUNNING" > "$target_dir/case.status"

  "$binary_path" \
    "--SelfTest=0" \
    "--SimName=$sim_name" \
    "--OutputDir=$target_dir" \
    "--MatrixFile=$matrix_file" \
    "--MatrixKind=$matrix_kind" \
    "--bm=${bm,,}" \
    "--TopologyYaml=$topology_yaml" \
    "--PortRateGbps=$PORT_RATE_GBPS" \
    "--Mtu=$MTU" \
    "--PktSize=$PKT_SIZE" \
    "--LinkDelayUs=$LINK_DELAY_US" \
    "--MeasureWindowUs=$MEASURE_WINDOW_US" \
    "--TracePortCount=$trace_port_count" \
    "--EnableTracing=$ENABLE_TRACING"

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

PREPARED_MATRIX_FILE=""

prepare_matrix_file() {
  local kind="$1"
  local load="$2"
  local input_dir="$3"
  local prefix_isolated_port_count
  prefix_isolated_port_count=$(prefix_isolated_port_count_for_kind "$kind")
  local matrix_dir="$MATRIX_BASE/$kind/load-${load}"
  if (( prefix_isolated_port_count > 0 )); then
    matrix_dir="$MATRIX_BASE/$kind/prefix-ports-${prefix_isolated_port_count}/load-${load}"
  fi
  local work_dir="$matrix_dir/convert-work"
  local matrix_file="$matrix_dir/matrix.txt"

  if [[ -f "$matrix_file" ]]; then
    echo "using existing matrix file: $matrix_file"
    PREPARED_MATRIX_FILE="$matrix_file"
    return 0
  fi

  echo "generating matrix file: $matrix_file"
  rm -rf "$work_dir"
  mkdir -p "$work_dir"

  python3 "$REPO_ROOT/examples/hybrid-buffer/tools/convert-sndlib-xml-to-backbone-matrix.py" \
    --input-dir "$input_dir" \
    --host-node-id-regex "$(host_node_id_regex_for_kind "$kind")" \
    --prefix-isolated-port-count "$(prefix_isolated_port_count_for_kind "$kind")" \
    --output-dir "$work_dir" \
    --epochs-per-output "$EPOCHS_PER_OUTPUT" \
    --mode "$MATRIX_MODE" \
    --zipf-alpha "$ZIPF_ALPHA" \
    --port-rate-gbps "$PORT_RATE_GBPS" \
    --target-switch-load "$load" \
    --epoch-duration-us "$EPOCH_DURATION_US"

  if [[ ! -f "$work_dir/part-000.txt" ]]; then
    echo "converted matrix file not found: $work_dir/part-000.txt" >&2
    rm -rf "$work_dir"
    exit 1
  fi

  cp "$work_dir/part-000.txt" "$matrix_file"
  rm -rf "$work_dir"
  PREPARED_MATRIX_FILE="$matrix_file"
}

feature_dir_name() {
  local name="${MATRIX_MODE}-${PORT_RATE_GBPS}G-${EPOCH_DURATION_US}us-${EPOCHS_PER_OUTPUT}epochs"
  if [[ "$MATRIX_MODE" == "zipf_incast" ]]; then
    name+="-zipf-a${ZIPF_ALPHA}"
  fi
  echo "$name"
}

echo "------------------------------------------"
echo "configuration:"
echo "  test: $TEST_NAME"
echo "  brain topology: $BRAIN_TOPOLOGY_YAML"
echo "  geant22 topology: $GEANT22_TOPOLOGY_YAML"
echo "  germany17 topology: $GERMANY17_TOPOLOGY_YAML"
echo "  germany50 topology: $GERMANY50_TOPOLOGY_YAML"
echo "  kind: $KIND"
echo "  bm: $TEST_BMS"
echo "  loads: $LOADS"
  echo "  result base: $RESULT_BASE"
echo "  output dir: ${OUTPUT_DIR:-<derived>}"
echo "  matrix base: $MATRIX_BASE"
echo "  zipf alpha: $ZIPF_ALPHA"
echo "  trace port count: $TRACE_PORT_COUNT"
echo "  prepare only: $PREPARE_ONLY"
echo "  parallel: $PARALLEL"
echo "------------------------------------------"

if [[ "$PREPARE_ONLY" == "0" ]]; then
  (cd "$REPO_ROOT" && ./ns3 build "$TEST_NAME")
  BINARY_PATH="$(resolve_binary "$TEST_NAME")"
fi

running_jobs=0
failed=0

for kind in "${kinds_to_run[@]}"; do
  input_dir=$(input_dir_for_kind "$kind")
  if [[ "$kind" == "brain" && "$PORT_COUNT" != "0" ]] && (( PORT_COUNT < 9 )); then
    echo "--port-count for brain must be at least 9 or 0" >&2
    exit 1
  fi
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

  for bm in $TEST_BMS; do
    for load in $LOADS; do
      target_dir="$RESULT_BASE/$kind/$(feature_dir_name)/${bm,,}/load-${load}"
      if [[ -n "$OUTPUT_DIR" ]]; then
        if [[ "${#kinds_to_run[@]}" -ne 1 || "$(wc -w <<< "$TEST_BMS")" -ne 1 || "$(wc -w <<< "$LOADS")" -ne 1 ]]; then
          echo "--output-dir can only be used with one --kind, one --bm, and one --loads value" >&2
          exit 1
        fi
        target_dir="$OUTPUT_DIR"
      fi

      echo "------------------------------------------"
      echo "running kind=$kind load=$load bm=${bm^^}"
      echo "  output dir: $target_dir"
      echo "------------------------------------------"

      prepare_matrix_file "$kind" "$load" "$input_dir"
      matrix_file="$PREPARED_MATRIX_FILE"

      if [[ "$PREPARE_ONLY" == "1" ]]; then
        continue
      fi

      rm -rf "$target_dir"
      mkdir -p "$target_dir"
      sim_name="${test_name}-${kind}-load${load/./}-${bm,,}"

      if [[ "$PARALLEL" -eq 1 ]]; then
        echo "running foreground $kind bm=${bm^^} load=$load output=$target_dir log=$target_dir/run.log"
        if (
          run_case "$BINARY_PATH" "$sim_name" "$target_dir" "$matrix_file" "$matrix_kind" "$bm" "$trace_port_count" "$topology_yaml"
        ) > "$target_dir/run.log" 2>&1; then
          echo "saved results to $target_dir"
          echo "saved results to $target_dir" >> "$target_dir/run.log"
        else
          echo "failed $kind bm=${bm^^} load=$load. Check $target_dir/run.log" >&2
          exit 1
        fi
      else
        (
          run_case "$BINARY_PATH" "$sim_name" "$target_dir" "$matrix_file" "$matrix_kind" "$bm" "$trace_port_count" "$topology_yaml"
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
  echo "One or more experiments failed. Check run.log in each output directory." >&2
  exit 1
fi

echo "Done."
