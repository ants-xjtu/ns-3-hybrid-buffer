#!/usr/bin/env bash

set -euo pipefail

SCRIPT_DIR=$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)
REPO_ROOT=$(cd "$SCRIPT_DIR/../../.." && pwd)
RUNNER="$REPO_ROOT/run-star-sim-backbone-traffic-matrix.sh"
TEST_ROOT=$(mktemp -d "${TMPDIR:-/tmp}/traffic-matrix-shell-test.XXXXXX")
trap 'rm -rf "$TEST_ROOT"' EXIT

bash -n "$RUNNER"

XML_PATH=$(find "$REPO_ROOT/examples/hybrid-buffer/sndlib/directed-nobel-germany-DFN-aggregated-5min-over-1day" \
  -maxdepth 1 -type f -name '*.xml' -print -quit)
if [[ -z "$XML_PATH" ]]; then
  echo "no germany17 XML fixture found" >&2
  exit 1
fi

GROUP_XML_PATH=$(find "$REPO_ROOT/examples/hybrid-buffer/sndlib/directed-brain-1hour-over-375day" \
  -maxdepth 1 -type f -name '*.xml' -print -quit)
if [[ -z "$GROUP_XML_PATH" ]]; then
  echo "no brain XML fixture found for group_weighted" >&2
  exit 1
fi

GROUP_XML_NAME=${GROUP_XML_PATH##*/}
if [[ "$GROUP_XML_NAME" =~ ([0-9]{6})[0-9]{2}-[0-9]{4} ]]; then
  GROUP_EXPECTED_MONTH=${BASH_REMATCH[1]}
else
  echo "cannot derive group fixture month from $GROUP_XML_NAME" >&2
  exit 1
fi

XML_NAME=${XML_PATH##*/}
if [[ "$XML_NAME" =~ ([0-9]{6})[0-9]{2}-[0-9]{4} ]]; then
  EXPECTED_MONTH=${BASH_REMATCH[1]}
else
  echo "cannot derive fixture month from $XML_NAME" >&2
  exit 1
fi

assert_compact_terminal_output() {
  local output_log="$1"
  local label="$2"

  if awk '
    !NF { next }
    $1 == "[info]" {
      if (NF < 2 || $2 != "experiment=traffic-matrix") exit 1
      info_lines++
      next
    }
    $1 == "[stage:build]" {
      if ((NF != 2 && NF != 3) || $2 !~ /^status=[^[:space:]]+$/) exit 1
      if (NF == 3 && $3 !~ /^elapsed_s=[0-9]+([.][0-9]+)?$/) exit 1
      next
    }
    $1 ~ /^\[stage:/ {
      if ((NF != 3 && NF != 4) || $2 !~ /^group=[^[:space:]]+$/ ||
          $3 !~ /^status=[^[:space:]]+$/) exit 1
      if (NF == 4 && $4 !~ /^elapsed_s=[0-9]+([.][0-9]+)?$/) exit 1
      next
    }
    { exit 1 }
    END { if (info_lines != 1) exit 1 }
  ' "$output_log"; then
    :
  else
    echo "traffic-matrix terminal output is not a compact info/stage line for $label" >&2
    cat "$output_log" >&2
    exit 1
  fi

  if grep -Eq '^\[stage:(scenario-pipeline|run-group)\]' "$output_log"; then
    echo "pipeline stage leaked to the traffic-matrix terminal for $label" >&2
    exit 1
  fi
  if grep -Eq '^\[stage:simulation-(load|run)\]' "$output_log"; then
    echo "per-load or per-run simulation stage leaked to the terminal for $label" >&2
    exit 1
  fi
  if grep -Eq '^\[stage:(matrix-prebuild|matrix-preparation-load)\]' "$output_log"; then
    echo "per-load matrix preparation stage leaked to the terminal for $label" >&2
    exit 1
  fi
  [[ "$(grep -Ec '^\[stage:matrix-preparation\] group=shared status=start( elapsed_s=[0-9]+([.][0-9]+)?)?$' "$output_log")" -eq 1 ]]
  [[ "$(grep -Ec '^\[stage:matrix-preparation\] group=shared status=done( elapsed_s=[0-9]+([.][0-9]+)?)?$' "$output_log")" -eq 1 ]]

}

run_view_test() {
  local view="$1"
  local view_root="$TEST_ROOT/$view"
  local stdout_log="$view_root/stdout.log"
  local stderr_log="$view_root/stderr.log"
  local pipeline_log
  local preparation_log
  local scenario_root
  local plot_args=()
  local split_args=()
  local split_alpha="0.8"
  local split_selection="heat"
  local flow_start_args=()
  local flow_start_mode="random"
  local flow_start_mean_args=()
  local flow_start_mean_us="auto"
  local cache_config

  local load
  local load_log
  local matrix_dir
  local enable_flag
  local bm_flag
  local expected_bms

  if [[ "$view" == "baseline" ]]; then
    enable_flag=--enable-baseline
    bm_flag=--baseline-bm
    expected_bms=dt
    plot_args=(--enable-baseline-plot --enable-traffic-analysis-plot)
    split_args=(--split-alpha 0.6 --split-selection receive)
    split_selection="receive"
    split_alpha="0.6"
    flow_start_args=(--flow-start-mode load-aware)
    flow_start_mode="load-aware"
  else
    enable_flag=--enable-ablation
    bm_flag=--ablation-bm
    expected_bms=dt
    plot_args=(--enable-ablation-plot)
    flow_start_mean_args=(--flow-start-mean-us 50)
    flow_start_mean_us="50"
  fi

  mkdir -p "$view_root"
  bash "$RUNNER" \
    --kind germany17 \
    --port-rate-gbps 100 \
    --epoch-duration-us 1000 \
    "$enable_flag" \
    "$bm_flag" "$expected_bms" \
    --topology-yaml "$REPO_ROOT/examples/hybrid-buffer/star-sim-backbone-tests/scenarios/topologyBackBoneStar128x50G.yaml" \
    --loads "30 40" \
    --epoch-sample-count 1 \
    --epoch-xml "$XML_PATH" \
    --run-root "$view_root/results" \
    --port-count 18 \
    --matrix-base "$view_root/matrix" \
    "${flow_start_mean_args[@]}" \
    --prepare-only 1 \
    --matrix-prepare-parallel 2 \
    "${plot_args[@]}" \
    "${split_args[@]}" \
    "${flow_start_args[@]}" \
    >"$view_root/stdout.log" \
    2>"$view_root/stderr.log"

  if [[ -s "$view_root/stderr.log" ]]; then
    cat "$view_root/stderr.log" >&2
    exit 1
  fi
  assert_compact_terminal_output "$view_root/stdout.log" "$view"
  grep -Fq "run_group=unified" "$view_root/stdout.log"
  grep -Fq "enable_${view}=1" "$view_root/stdout.log"
  grep -Fq "${view}_bms=$expected_bms" "$view_root/stdout.log"
  grep -Fq "run_bms=$expected_bms" "$view_root/stdout.log"
  grep -Fq "topology_yaml=$REPO_ROOT/examples/hybrid-buffer/star-sim-backbone-tests/scenarios/topologyBackBoneStar128x50G.yaml" \
    "$view_root/stdout.log"
  grep -Fq "split_alpha=$split_alpha" "$view_root/stdout.log"
  grep -Fq "split_selection=$split_selection" "$view_root/stdout.log"
  grep -Fq "flow_start_mode=$flow_start_mode" "$view_root/stdout.log"
  grep -Fq "flow_start_value_us=$flow_start_mean_us" "$view_root/stdout.log"
  grep -Fq "reduction_method=drop-coldest" "$view_root/stdout.log"
  if grep -Eq 'run_mode=|auto_summary=|auto_flow_size_cdf=|auto_heatmap=' "$view_root/stdout.log"; then
    echo "removed traffic-matrix interface leaked into $view output" >&2
    exit 1
  fi
  grep -Fq "matrix_prepare_parallel=2" "$view_root/stdout.log"
  grep -Fq "no_summary_data=0" "$view_root/stdout.log"
  grep -Eq '^\[info\].* kinds=germany17([[:space:]]|$)' "$view_root/stdout.log"

  pipeline_log=$(find "$view_root/results" -type f -path '*/logs/pipeline-unified.log' -print -quit)
  if [[ -z "$pipeline_log" || ! -s "$pipeline_log" ]]; then
    echo "missing unified pipeline log for $view" >&2
    exit 1
  fi
  scenario_root=$(dirname "$(dirname "$pipeline_log")")
  [[ -d "$scenario_root/data/runs" ]]
  [[ -d "$scenario_root/logs" ]]
  grep -Eq '^\[run\] group=unified scenario=germany17$' "$pipeline_log"
  grep -Eq '^\[stage:simulation\] group=unified scenario=germany17 status=(start|done) ' "$pipeline_log"
  grep -Eq '^\[stage:simulation-load\] group=unified scenario=germany17 status=(start|done) ' "$pipeline_log"
  if grep -Eq 'run_mode=|auto_summary=|auto_flow_size_cdf=|auto_heatmap=' "$pipeline_log"; then
    echo "removed traffic-matrix configuration leaked into $view pipeline log" >&2
    exit 1
  fi
  if [[ "$flow_start_mode" == "load-aware" ]]; then
    grep -Fq '[flow-start] requested_mode=load-aware resolved_mode=load-aware load=30% matrix_duration_us=1000 total_idle_us=700' \
      "$pipeline_log"
    grep -Fq '[flow-start] requested_mode=load-aware resolved_mode=load-aware load=40% matrix_duration_us=1000 total_idle_us=600' \
      "$pipeline_log"
  fi

  preparation_log=$(find "$view_root/results" -type f -path '*/logs/matrix-preparation.log' -print -quit)
  if [[ -z "$preparation_log" || ! -s "$preparation_log" ]]; then
    echo "missing matrix preparation log for $view" >&2
    exit 1
  fi
  grep -Fq "[configuration]" "$preparation_log"
  grep -Fq "run_group=unified" "$preparation_log"
  grep -Fq "enable_${view}=1" "$preparation_log"
  grep -Fq "${view}_bm=$expected_bms" "$preparation_log"
  grep -Fq "topology_yaml=$REPO_ROOT/examples/hybrid-buffer/star-sim-backbone-tests/scenarios/topologyBackBoneStar128x50G.yaml" \
    "$preparation_log"
  if grep -Eq 'run_mode=|auto_summary=|auto_flow_size_cdf=|auto_heatmap=' "$preparation_log"; then
    echo "removed traffic-matrix configuration leaked into $view preparation log" >&2
    exit 1
  fi
  grep -Fq "split_alpha=$split_alpha" "$preparation_log"
  grep -Fq "split_selection=$split_selection" "$preparation_log"
  grep -Fq "flow_start_mode=$flow_start_mode" "$preparation_log"
  grep -Fq "flow_start_mean_us=$flow_start_mean_us" "$preparation_log"
  cache_config=$(find "$view_root/matrix" -type f -name cache-config.txt -print -quit)
  if [[ -z "$cache_config" ]]; then
    echo "missing matrix cache config for $view" >&2
    exit 1
  fi
  grep -Fq "matrix_prepare_parallel=2" "$preparation_log"
  grep -Fq "summary_parallel=2" "$preparation_log"
  if grep -Fq "summary_stage_parallel=" "$preparation_log"; then
    echo "removed summary stage parallelism is still recorded" >&2
    exit 1
  fi
  grep -Fq "split_alpha=$split_alpha" "$cache_config"
  grep -Fq "split_selection=$split_selection" "$cache_config"
  grep -Fq "split_method=recursive-row-column-v1" "$cache_config"
  grep -Fq "reduction_method=drop-coldest" "$cache_config"
  grep -Fqx "matrix_month_feature=month-$EXPECTED_MONTH" "$cache_config"
  if [[ "$cache_config" != *"/month-$EXPECTED_MONTH/ports-18-split-a$split_alpha"* ]]; then
    echo "expanded matrix cache path is missing port count or split parameters" >&2
    exit 1
  fi
  if [[ "$cache_config" == *"reduce-"* ]]; then
    echo "expanded matrix cache path unexpectedly contains reduce" >&2
    exit 1
  fi
  if [[ "$cache_config" == *"oversubscribed_dst"* ]]; then
    echo "matrix cache path still contains the matrix mode" >&2
    exit 1
  fi
  grep -Fq "split_method=recursive-row-column-v1" "$preparation_log"
  grep -Fq "reduction_method=drop-coldest" "$preparation_log"
  recursive_map="$(dirname "$cache_config")/expanded-port-map.csv"
  matrix_file="$(dirname "$cache_config")/matrix.txt"
  grep -Fqx     "logical_port,host_index,host_id,parent_logical_port,split_step,split_depth,weight"     < <(head -1 "$recursive_map")
  [[ "$(wc -l < "$recursive_map")" -eq 19 ]]
  grep -Fqx "num_ports 18" "$matrix_file"
  if [[ "$split_selection" == "receive" && "$cache_config" != *"split-receive"* ]]; then
    echo "receive split selection is missing from matrix cache path" >&2
    exit 1
  fi
  if [[ "$split_selection" == "heat" && "$cache_config" == *"split-receive"* ]]; then
    echo "default heat split selection unexpectedly changed matrix cache path" >&2
    exit 1
  fi
  if [[ "$cache_config" != *"split-a$split_alpha"* ]]; then
    echo "split alpha is missing from matrix cache path" >&2
    exit 1
  fi
  grep -Fq "using 1 XML epoch path(s) supplied by --epoch-xml" "$preparation_log"
  if find "$view_root/results" -type f -name matrix-prebuild.log -print -quit | grep -q .; then
    echo "obsolete matrix-prebuild log exists for $view" >&2
    exit 1
  fi
  for load in 30 40; do
    matrix_dir=$(find "$view_root/matrix" -type d -name "100G-$load%" -print -quit)
    if [[ -z "$matrix_dir" || ! -s "$matrix_dir/sampled-matrix.txt" ||
          ! -s "$matrix_dir/sampled-parts-random.txt" ]]; then
      echo "missing prepared sampled matrix for $view load=$load" >&2
      exit 1
    fi
    load_log=$(find "$view_root/results" -type f \
      -path "*/logs/matrix-preparation/load-$load.log" -print -quit)
    if [[ -z "$load_log" || ! -s "$load_log" ]]; then
      echo "missing matrix preparation load log for $view load=$load" >&2
      exit 1
    fi
    grep -Eq "^\[stage:matrix-preparation-load\] kind=germany17 load=$load% status=start$" \
      "$load_log"
    grep -Eq "^\[stage:matrix-preparation-load\] kind=germany17 load=$load% status=done " \
      "$load_log"
  done

  grep -Fq "converting the shared XML selection for germany17" "$preparation_log"

  if [[ "$view" == "baseline" ]]; then
    grep -Fq "enable_baseline_plot=1" "$preparation_log"
    grep -Fq "enable_traffic_analysis_plot=1" "$preparation_log"
    if ! find "$scenario_root/plots/traffic-analysis" -type f -size +0c -print -quit 2>/dev/null | grep -q .; then
      echo "missing traffic-analysis plot output for baseline" >&2
      exit 1
    fi
  else
    grep -Fq "enable_ablation_plot=1" "$preparation_log"
  fi
}

run_build_log_location_test() {
  local test_dir="$TEST_ROOT/build-log-location"
  local fake_repo="$test_dir/fake-repo"
  local run_root="$test_dir/results"
  local stdout_log="$test_dir/stdout.log"
  local stderr_log="$test_dir/stderr.log"
  local build_log

  mkdir -p "$fake_repo"
  cp "$RUNNER" "$fake_repo/run-star-sim-backbone-traffic-matrix.sh"
  ln -s "$REPO_ROOT/examples" "$fake_repo/examples"
  ln -s /bin/false "$fake_repo/ns3"

  # Check the full default plan before the fake build stops any XML processing.
  if bash "$fake_repo/run-star-sim-backbone-traffic-matrix.sh" \
    --epoch-xml "$GROUP_XML_PATH" \
    --run-root "$run_root" \
    >"$stdout_log" \
    2>"$stderr_log"; then
    echo "expected the fake build to fail" >&2
    exit 1
  fi

  grep -Fq 'enable_baseline=1 enable_ablation=0 enable_themis_varients=0' "$stdout_log"
  grep -Fq 'kinds=brain ' "$stdout_log"
  grep -Fq 'run_bms=bbm,dt,occamy,pushout,themis,themis-sbm-o4-i0p125 ' "$stdout_log"
  grep -Fq 'loads=20,30,40,50,60,70,80,90 port_rate_gbps=50 port_count=128 ' "$stdout_log"
  grep -Fq 'matrix_mode=group_weighted group_hash_mode=direct ' "$stdout_log"
  grep -Fq 'epoch_duration_us=400 epochs_per_output=1 aggregate_epochs=1 aggregate_epoch_count=720 epoch_sample_count=1 ' "$stdout_log"
  grep -Fq 'flow_start_mode=random flow_start_value_us=20 tracing=1 ' "$stdout_log"
  grep -Fq 'no_summary_data=1 ' "$stdout_log"
  grep -Fq ' parallel=24 matrix_prepare_parallel=2 ' "$stdout_log"

  if [[ -e "$run_root/build.log" || -e "$run_root/brain/build.log" ]]; then
    echo "build.log was written above the concrete scenario directory" >&2
    exit 1
  fi

  build_log=$(find "$run_root/brain" -type f -path '*/logs/build.log' -print -quit)
  if [[ -z "$build_log" ]]; then
    echo "missing build.log in the concrete scenario directory" >&2
    exit 1
  fi
  if ! grep -Eq '^\[stage:build\] status=failed elapsed_s=[0-9]+([.][0-9]+)?$' \
    "$stderr_log"; then
    echo "build failure stderr was not a compact build stage" >&2
    cat "$stderr_log" >&2
    exit 1
  fi
}

run_simulation_batch_test() {
  local test_dir="$TEST_ROOT/batch"
  local fake_repo="$test_dir/fake-repo"
  local binary="$fake_repo/build/examples/hybrid-buffer/ns3.37-star-sim-backbone-matrix-optimized"
  local run_root="$test_dir/results with spaces"
  local pipeline_log scenario_root
  local cmd=(
    bash "$fake_repo/run-star-sim-backbone-traffic-matrix.sh"
    --kind germany17 --epoch-xml "$XML_PATH" --port-count 17 --loads 20
    --run-root "$run_root" --matrix-base "$test_dir/matrix" --max-parallel=01
  )

  mkdir -p "$(dirname "$binary")"
  cp "$RUNNER" "$fake_repo/"
  ln -s "$REPO_ROOT/examples" "$fake_repo/examples"
  ln -s /bin/true "$fake_repo/ns3"
  cat > "$binary" <<'EOF'
#!/usr/bin/env bash
set -euo pipefail
for arg in "$@"; do
  case "$arg" in
    --bm=dt) exit 9 ;;
    --OutputDir=*) output=${arg#*=} ;;
    --SimName=*) sim_name=${arg#*=} ;;
  esac
done
mkdir -p "$output/flow-monitor"
echo '<Flow flowId="1"/>' > "$output/flow-monitor/flow-monitor-$sim_name.xml"
printf 'time,bytes\n0,996\n' > "$output/tm-stats-$sim_name.csv"
EOF
  chmod +x "$binary"

  # With one slot, bbm can run only if the scheduler continues after dt fails.
  if "${cmd[@]}" --baseline-bm "dt bbm" --summary-data >"$test_dir/stdout.log" 2>"$test_dir/stderr.log"; then
    echo "expected failed dt case to fail the simulation batch" >&2
    exit 1
  fi
  grep -Fq '[stage:simulation] group=germany17 status=failed' "$test_dir/stderr.log"
  if grep -Fq '[stage:summary]' "$test_dir/stdout.log"; then
    echo "unexpected summary after failed simulation batch" >&2
    exit 1
  fi
  pipeline_log=$(find "$run_root" -name pipeline-unified.log -print -quit)
  scenario_root=${pipeline_log%/logs/pipeline-unified.log}
  grep -Fq '[fail] case=unified/germany17/random/dt/20pct' "$pipeline_log"
  grep -Fq '[done] case=unified/germany17/random/bbm/20pct' "$pipeline_log"
  grep -Fxq FAILED "$scenario_root/data/runs/dt/50G-20%/case.status"
  grep -Fxq OK "$scenario_root/data/runs/bbm/50G-20%/case.status"

  "${cmd[@]}" --baseline-bm bbm >"$test_dir/stdout.log" 2>"$test_dir/stderr.log"
  assert_compact_terminal_output "$test_dir/stdout.log" batch
  grep -Fq '[reused]' "$scenario_root/logs/simulation/bbm/50G-20%.log"
  grep -Fq '[reused]' "$pipeline_log"
}

run_reduction_test() {
  local test_dir="$TEST_ROOT/reduction"
  local stdout_log="$test_dir/stdout.log"
  local stderr_log="$test_dir/stderr.log"
  local cache_config
  local matrix_dir

  mkdir -p "$test_dir"
  bash "$RUNNER" \
    --kind germany17 \
    --summary-data \
    --enable-baseline \
    --baseline-bm dt \
    --loads 30 \
    --epoch-sample-count 1 \
    --epoch-xml "$XML_PATH" \
    --run-root "$test_dir/results" \
    --port-count 15 \
    --matrix-base "$test_dir/matrix" \
    --prepare-only 1 \
    >"$stdout_log" \
    2>"$stderr_log"

  if [[ -s "$stderr_log" ]]; then
    cat "$stderr_log" >&2
    exit 1
  fi
  grep -Fq 'no_summary_data=0 ' "$stdout_log"
  grep -Fq 'aggregate_epochs=0 aggregate_epoch_count=1 ' "$stdout_log"
  grep -Fq 'matrix_mode=oversubscribed_dst ' "$stdout_log"
  cache_config=$(find "$test_dir/matrix" -type f -name cache-config.txt -print -quit)
  matrix_dir=$(dirname "$cache_config")
  grep -Fq "reduction_method=drop-coldest" "$cache_config"
  grep -Fqx "matrix_month_feature=month-$EXPECTED_MONTH" "$cache_config"
  if [[ "$cache_config" != *"/month-$EXPECTED_MONTH/ports-15-reduce-drop-coldest/"* ||
        "$cache_config" == *"split-"* || "$cache_config" == *"oversubscribed_dst"* ]]; then
    echo "reduction cache path must contain ports/reduce but no split or matrix mode" >&2
    exit 1
  fi
  grep -Fqx "num_ports 15" "$matrix_dir/matrix.txt"
  grep -Fqx "logical_port,host_index,host_id,retained,node_heat_gbps" \
    < <(head -1 "$matrix_dir/reduced-port-map.csv")
  [[ "$(awk -F, 'NR > 1 && $4 == 1 {count++} END {print count + 0}' \
    "$matrix_dir/reduced-port-map.csv")" -eq 15 ]]
  [[ "$(awk -F, 'NR > 1 && $4 == 0 {count++} END {print count + 0}' \
    "$matrix_dir/reduced-port-map.csv")" -eq 2 ]]
  [[ -s "$matrix_dir/reduction-summary.csv" ]]
  [[ ! -e "$matrix_dir/aggregated-port-map.csv" ]]
}

run_group_weighted_prepare_test() {
  local test_dir="$TEST_ROOT/group-weighted"
  local stdout_log="$test_dir/stdout.log"
  local stderr_log="$test_dir/stderr.log"
  local cache_config
  local matrix_dir
  local matrix_file
  local preparation_log
  local incast_log
  local heatmap_log
  local pipeline_log
  local expected_total="1920"

  mkdir -p "$test_dir"
  bash "$RUNNER" \
    --no-aggregate-epochs \
    --baseline-bm dt \
    --loads 30 \
    --epoch-xml "$GROUP_XML_PATH" \
    --run-root "$test_dir/results" \
    --matrix-base "$test_dir/matrix" \
    --prepare-only 1 \
    --enable-traffic-analysis-plot \
    >"$stdout_log" \
    2>"$stderr_log"

  if [[ -s "$stderr_log" ]]; then
    cat "$stderr_log" >&2
    exit 1
  fi
  cache_config=$(find "$test_dir/matrix" -type f -name cache-config.txt -print -quit)
  if [[ -z "$cache_config" ]]; then
    echo "missing group_weighted cache config" >&2
    exit 1
  fi
  matrix_dir=$(dirname "$cache_config")
  matrix_file="$matrix_dir/matrix.txt"
  preparation_log=$(find "$test_dir/results" -type f -path '*/logs/matrix-preparation.log' -print -quit)
  incast_log="$matrix_dir/incast-eval.log"
  grep -Fq "matrix_mode=group_weighted" "$cache_config"
  grep -Fq "group_hash_mode=direct" "$cache_config"
  grep -Fq "group_hash_buckets=256" "$cache_config"
  grep -Fq "group_mapping_version=raw-od-source-prefix-destination-hash-group-soft-cap-v5" "$cache_config"
  grep -Fq "matrix_mode=group_weighted" "$preparation_log"
  grep -Fq "group_hash_mode=direct" "$preparation_log"
  grep -Fq "group_hash_buckets=256" "$preparation_log"
  grep -Fq "group_mapping_version=raw-od-source-prefix-destination-hash-group-soft-cap-v5" "$incast_log"
  if grep -R -Fq -- "group_hash_seed=" "$test_dir"; then
    echo "removed group hash seed is still recorded" >&2
    exit 1
  fi
  if [[ "$cache_config" != *"/month-$GROUP_EXPECTED_MONTH/ports-128-grouped/"* ||
        "$cache_config" == *"reduce-"* || "$cache_config" == *"split-"* ]]; then
    echo "group_weighted cache path must use ports-128-grouped without reduce/split" >&2
    exit 1
  fi
  grep -Fqx "num_ports 128" "$matrix_file"
  grep -Fqx "mode group_weighted" "$matrix_file"
  grep -Fqx "logical_port,prefix,group_port_index" \
    < <(head -1 "$matrix_dir/group-port-map.csv")
  [[ "$(wc -l < "$matrix_dir/group-port-map.csv")" -eq 129 ]]
  awk -v expected="$expected_total" '
    BEGIN { bad = 0 }
    $1 == "num_ports" { n = $2 }
    $1 == "port_rate_gbps" { rate = $2 }
    $1 == "mode" { mode = $2 }
    $1 == "epoch" && $2 == 0 { in_epoch = 1; next }
    in_epoch && row < n {
      if (NF != n) { bad = 20; exit }
      row_sum = 0
      for (column = 1; column <= n; column++) {
        value = $(column) + 0
        if (row == column - 1 && value != 0) { bad = 21; exit }
        if (value < 0) { bad = 22; exit }
        row_sum += value
      }
      if (row_sum > rate + 1e-6) { bad = 23; exit }
      total += row_sum
      row++
    }
    END {
      if (bad) exit bad
      if (mode != "group_weighted" || n != 128 || row != n) exit 24
      if ((total - expected) ^ 2 > 1e-4) exit 25
    }
  ' "$matrix_file"
  heatmap_log=$(find "$test_dir/results" -type f \
    -path '*/logs/summary/plot-traffic-analysis-heatmap.log' -print -quit)
  if [[ -z "$heatmap_log" || ! -s "$heatmap_log" ]]; then
    echo "missing group_weighted heatmap log" >&2
    exit 1
  fi
  grep -Fq -- "--aggregate-epoch-count" "$heatmap_log"
  if grep -Fq "skipped=" "$heatmap_log"; then
    echo "group_weighted heatmap was unexpectedly skipped" >&2
    exit 1
  fi
  if ! find "$test_dir/results" -type f -name '*-raw-vs-fitted.png' -size +0c -print -quit | grep -q .; then
    echo "missing group_weighted raw-versus-group heatmap" >&2
    exit 1
  fi
}

run_group_weighted_no_source_prefix_prepare_test() {
  local test_dir="$TEST_ROOT/group-weighted-no-source-prefix"
  local stdout_log="$test_dir/stdout.log"
  local stderr_log="$test_dir/stderr.log"
  local cache_config
  local matrix_dir
  local matrix_file
  local preparation_log
  local incast_log
  local expected_version="raw-od-destination-hash-group-soft-cap-v2"

  mkdir -p "$test_dir"
  bash "$RUNNER" \
    --kind brain \
    --no-aggregate-epochs \
    --enable-baseline \
    --baseline-bm dt \
    --loads 30 \
    --epoch-sample-count 1 \
    --epoch-xml "$GROUP_XML_PATH" \
    --run-root "$test_dir/results" \
    --matrix-base "$test_dir/matrix" \
    --port-count 128 \
    --matrix-mode group_weighted \
    --group-hash-mode direct-no-source-prefix \
    --prepare-only 1 \
    >"$stdout_log" \
    2>"$stderr_log"

  if [[ -s "$stderr_log" ]]; then
    cat "$stderr_log" >&2
    exit 1
  fi
  assert_compact_terminal_output "$stdout_log" group-weighted-no-source-prefix
  grep -Fq "group_hash_mode=direct-no-source-prefix" "$stdout_log"
  grep -Fq "group_mapping_version=$expected_version" "$stdout_log"

  cache_config=$(find "$test_dir/matrix" -type f -name cache-config.txt -print -quit)
  if [[ -z "$cache_config" ]]; then
    echo "missing no-source-prefix cache config" >&2
    exit 1
  fi
  matrix_dir=$(dirname "$cache_config")
  matrix_file="$matrix_dir/matrix.txt"
  preparation_log=$(find "$test_dir/results" -type f -path '*/logs/matrix-preparation.log' -print -quit)
  incast_log="$matrix_dir/incast-eval.log"
  grep -Fq "matrix_mode=group_weighted" "$cache_config"
  grep -Fq "group_hash_mode=direct-no-source-prefix" "$cache_config"
  grep -Fq "group_mapping_version=$expected_version" "$cache_config"
  grep -Fq "group_hash_mode=direct-no-source-prefix" "$preparation_log"
  grep -Fq "group_mapping_version=$expected_version" "$preparation_log"
  grep -Fq "group_hash_mode=direct-no-source-prefix" "$incast_log"
  grep -Fq "group_mapping_version=$expected_version" "$incast_log"
  if [[ "$cache_config" != *"/month-$GROUP_EXPECTED_MONTH/ports-128-grouped-direct-no-source-prefix/"* ||
        "$cache_config" == *"/ports-128-grouped/"* ]]; then
    echo "no-source-prefix cache path must be distinct from direct grouped path" >&2
    exit 1
  fi
  if [[ "$preparation_log" != *"-grouped-direct-no-source-prefix-"* ]]; then
    echo "no-source-prefix result feature path must be distinct from direct grouped path" >&2
    exit 1
  fi
  grep -Fqx "num_ports 128" "$matrix_file"
  grep -Fqx "mode group_weighted" "$matrix_file"
}

run_group_weighted_source_prefix_prepare_test() {
  local test_dir="$TEST_ROOT/group-weighted-source-prefix"
  local stdout_log="$test_dir/stdout.log"
  local stderr_log="$test_dir/stderr.log"
  local cache_config
  local matrix_dir
  local matrix_file
  local preparation_log
  local incast_log
  local expected_version="raw-od-source-prefix-source-destination-hash-group-soft-cap-v2"

  mkdir -p "$test_dir"
  bash "$RUNNER" \
    --kind brain \
    --no-aggregate-epochs \
    --enable-baseline \
    --baseline-bm dt \
    --loads 30 \
    --epoch-sample-count 1 \
    --epoch-xml "$GROUP_XML_PATH" \
    --run-root "$test_dir/results" \
    --matrix-base "$test_dir/matrix" \
    --port-count 128 \
    --matrix-mode group_weighted \
    --group-hash-mode direct-source-prefix \
    --prepare-only 1 \
    >"$stdout_log" \
    2>"$stderr_log"

  if [[ -s "$stderr_log" ]]; then
    cat "$stderr_log" >&2
    exit 1
  fi
  assert_compact_terminal_output "$stdout_log" group-weighted-source-prefix
  grep -Fq "group_hash_mode=direct-source-prefix" "$stdout_log"
  grep -Fq "group_mapping_version=$expected_version" "$stdout_log"

  cache_config=$(find "$test_dir/matrix" -type f -name cache-config.txt -print -quit)
  if [[ -z "$cache_config" ]]; then
    echo "missing source-prefix cache config" >&2
    exit 1
  fi
  matrix_dir=$(dirname "$cache_config")
  matrix_file="$matrix_dir/matrix.txt"
  preparation_log=$(find "$test_dir/results" -type f -path '*/logs/matrix-preparation.log' -print -quit)
  incast_log="$matrix_dir/incast-eval.log"
  grep -Fq "matrix_mode=group_weighted" "$cache_config"
  grep -Fq "group_hash_mode=direct-source-prefix" "$cache_config"
  grep -Fq "group_mapping_version=$expected_version" "$cache_config"
  grep -Fq "group_hash_mode=direct-source-prefix" "$preparation_log"
  grep -Fq "group_mapping_version=$expected_version" "$preparation_log"
  grep -Fq "group_hash_mode=direct-source-prefix" "$incast_log"
  grep -Fq "group_mapping_version=$expected_version" "$incast_log"
  if [[ "$cache_config" != *"/month-$GROUP_EXPECTED_MONTH/ports-128-grouped-direct-source-prefix/"* ||
        "$cache_config" == *"/ports-128-grouped/"* ]]; then
    echo "source-prefix cache path must be distinct from direct grouped path" >&2
    exit 1
  fi
  if [[ "$preparation_log" != *"-grouped-direct-source-prefix-"* ]]; then
    echo "source-prefix result feature path must be distinct from direct grouped path" >&2
    exit 1
  fi
  grep -Fqx "num_ports 128" "$matrix_file"
  grep -Fqx "mode group_weighted" "$matrix_file"
}

run_conflicting_aggregation_test() {
  if bash "$RUNNER" --no-aggregate-epochs --aggregate-epoch-count 2 \
      --prepare-only 1 --run-root "$TEST_ROOT/conflict" --matrix-base "$TEST_ROOT/matrix" \
      >"$TEST_ROOT/conflict.stdout" 2>"$TEST_ROOT/conflict.stderr"; then
    echo "expected conflicting aggregation options to fail" >&2
    exit 1
  fi
  grep -Fq -- "--aggregate-epoch-count" "$TEST_ROOT/conflict.stderr"
}

run_invalid_reduction_method_test() {
  local stdout_log="$TEST_ROOT/invalid-reduction.stdout.log"
  local stderr_log="$TEST_ROOT/invalid-reduction.stderr.log"

  if bash "$RUNNER" --reduction-method random >"$stdout_log" 2>"$stderr_log"; then
    echo "expected invalid reduction method to fail" >&2
    exit 1
  fi
  grep -Fq -- "--reduction-method must be drop-coldest or aggregate" "$stderr_log"
}

run_invalid_group_hash_mode_test() {
  local stdout_log="$TEST_ROOT/invalid-group-hash-mode.stdout.log"
  local stderr_log="$TEST_ROOT/invalid-group-hash-mode.stderr.log"

  if bash "$RUNNER" --group-hash-mode source-aware >"$stdout_log" 2>"$stderr_log"; then
    echo "expected invalid group hash mode to fail" >&2
    exit 1
  fi
  grep -Fq -- \
    "--group-hash-mode must be direct, direct-no-source-prefix, direct-source-prefix, or buckets" \
    "$stderr_log"
}

run_themis_variants_test() {
  local variants_root="$TEST_ROOT/themis-varients"
  local stdout_log="$variants_root/stdout.log"
  local stderr_log="$variants_root/stderr.log"
  local pipeline_log
  local preparation_log

  mkdir -p "$variants_root"
  bash "$RUNNER" \
    --kind germany17 \
    --enable-themis-varients \
    --themis-varients-bm "themis-sbm-o16-i1 themis-sbm-o16-i0p5 themis-sbm-o16-i0p25 themis-sbm-o16-i0p125" \
    --topology-yaml "$REPO_ROOT/examples/hybrid-buffer/star-sim-backbone-tests/scenarios/topologyBackBoneStar128x50G.yaml" \
    --loads 30 \
    --epoch-sample-count 1 \
    --epoch-xml "$XML_PATH" \
    --run-root "$variants_root/results" \
    --port-count 18 \
    --matrix-base "$variants_root/matrix" \
    --prepare-only 1 \
    >"$stdout_log" \
    2>"$stderr_log"

  if [[ -s "$stderr_log" ]]; then
    cat "$stderr_log" >&2
    exit 1
  fi
  assert_compact_terminal_output "$stdout_log" themis-varients
  grep -Fq 'run_group=unified' "$stdout_log"
  grep -Fq 'enable_themis_varients=1' "$stdout_log"
  grep -Fq 'themis_varients_bms=themis-sbm-o16-i1,themis-sbm-o16-i0p5,themis-sbm-o16-i0p25,themis-sbm-o16-i0p125' "$stdout_log"
  grep -Fq 'run_bms=themis-sbm-o16-i1,themis-sbm-o16-i0p5,themis-sbm-o16-i0p25,themis-sbm-o16-i0p125' "$stdout_log"
  if grep -Eq 'run_mode=|themis_sweep_cases=|pw-o|themis-portwise' "$stdout_log"; then
    echo "legacy Themis sweep naming leaked into the variant interface" >&2
    exit 1
  fi

  pipeline_log=$(find "$variants_root/results" -type f -path '*/logs/pipeline-unified.log' -print -quit)
  preparation_log=$(find "$variants_root/results" -type f -path '*/logs/matrix-preparation.log' -print -quit)
  for log_file in "$pipeline_log" "$preparation_log"; do
    if [[ -z "$log_file" || ! -s "$log_file" ]]; then
      echo "missing traffic-matrix Themis variants log" >&2
      exit 1
    fi
  done
  grep -Fq 'themis_varients_bm=themis-sbm-o16-i1 themis-sbm-o16-i0p5 themis-sbm-o16-i0p25 themis-sbm-o16-i0p125' \
    "$preparation_log"
  if grep -Eq 'run_mode=|themis_sweep_cases=|pw-o' "$pipeline_log" "$preparation_log"; then
    echo "legacy Themis sweep metadata leaked into output logs" >&2
    exit 1
  fi
  local scenario_root
  scenario_root=$(dirname "$(dirname "$pipeline_log")")
  [[ -d "$scenario_root/data/runs" ]]
  [[ -d "$scenario_root/logs" ]]
}

run_invalid_split_alpha_test() {
  local stdout_log="$TEST_ROOT/invalid-alpha.stdout.log"
  local stderr_log="$TEST_ROOT/invalid-alpha.stderr.log"

  if bash "$RUNNER" --split-alpha nan >"$stdout_log" 2>"$stderr_log"; then
    echo "expected invalid split alpha to fail" >&2
    exit 1
  fi
  grep -Fq -- "--split-alpha must be a numeric value in [0.5, 1]" "$stderr_log"
}

run_invalid_split_selection_test() {
  local stdout_log="$TEST_ROOT/invalid-split-selection.stdout.log"
  local stderr_log="$TEST_ROOT/invalid-split-selection.stderr.log"

  if bash "$RUNNER" --split-selection outgoing >"$stdout_log" 2>"$stderr_log"; then
    echo "expected invalid split selection to fail" >&2
    exit 1
  fi
  grep -Fq -- "--split-selection must be heat or receive" "$stderr_log"
}


run_invalid_flow_start_mode_test() {
  local stdout_log="$TEST_ROOT/invalid-flow-start.stdout.log"
  local stderr_log="$TEST_ROOT/invalid-flow-start.stderr.log"

  if bash "$RUNNER" --flow-start-mode delayed >"$stdout_log" 2>"$stderr_log"; then
    echo "expected invalid flow start mode to fail" >&2
    exit 1
  fi
  grep -Fq -- "--flow-start-mode must be random, load-aware, load-aware-incast, or zero" "$stderr_log"
}

run_invalid_load_aware_flow_start_test() {
  local stdout_log="$TEST_ROOT/invalid-load-aware-flow-start.stdout.log"
  local stderr_log="$TEST_ROOT/invalid-load-aware-flow-start.stderr.log"

  if bash "$RUNNER" --flow-start-mode load-aware --flow-start-mean-us 50 \
      >"$stdout_log" 2>"$stderr_log"; then
    echo "expected load-aware mode with an explicit mean to fail" >&2
    exit 1
  fi
  grep -Fq -- "--flow-start-mean-us must be auto in load-aware modes" "$stderr_log"

  if bash "$RUNNER" --flow-start-mode load-aware-incast --flow-start-mean-us 50 \
      >"$stdout_log" 2>"$stderr_log"; then
    echo "expected load-aware-incast mode with an explicit mean to fail" >&2
    exit 1
  fi
  grep -Fq -- "--flow-start-mean-us must be auto in load-aware modes" "$stderr_log"

  if bash "$RUNNER" --flow-start-mode load-aware --loads 100 \
      >"$stdout_log" 2>"$stderr_log"; then
    echo "expected load-aware mode with 100 percent load to fail" >&2
    exit 1
  fi
  grep -Fq -- "--flow-start-mode load-aware requires load percentages below 100: 100" \
    "$stderr_log"

  if bash "$RUNNER" --flow-start-mode load-aware-incast --loads 101 \
      >"$stdout_log" 2>"$stderr_log"; then
    echo "expected load-aware-incast mode with an invalid load to fail" >&2
    exit 1
  fi
  grep -Fq -- "--loads values must be percentages in (0, 100]: 101" "$stderr_log"
}

run_invalid_flow_start_mean_test() {
  local stdout_log="$TEST_ROOT/invalid-flow-start-mean.stdout.log"
  local stderr_log="$TEST_ROOT/invalid-flow-start-mean.stderr.log"
  local value

  for value in 0 nan; do
    if bash "$RUNNER" --flow-start-mean-us "$value" >"$stdout_log" 2>"$stderr_log"; then
      echo "expected invalid flow start mean to fail: $value" >&2
      exit 1
    fi
    grep -Fq -- "--flow-start-mean-us must be auto or a positive number" "$stderr_log"
  done
}

run_invalid_summary_parallel_test() {
  local stdout_log="$TEST_ROOT/invalid-summary-parallel.stdout.log"
  local stderr_log="$TEST_ROOT/invalid-summary-parallel.stderr.log"

  if bash "$RUNNER" --summary-parallel 0 >"$stdout_log" 2>"$stderr_log"; then
    echo "expected invalid summary parallelism to fail" >&2
    exit 1
  fi
  grep -Fq -- "--summary-parallel must be a positive integer" "$stderr_log"
}

run_removed_summary_stage_parallel_test() {
  local stdout_log="$TEST_ROOT/removed-summary-stage-parallel.stdout.log"
  local stderr_log="$TEST_ROOT/removed-summary-stage-parallel.stderr.log"

  if bash "$RUNNER" --summary-stage-parallel 2 >"$stdout_log" 2>"$stderr_log"; then
    echo "expected removed summary stage parallel option to fail" >&2
    exit 1
  fi
  grep -Fq -- "unknown parameter: --summary-stage-parallel" "$stderr_log"
}

run_removed_group_hash_seed_test() {
  local stdout_log="$TEST_ROOT/removed-group-hash-seed.stdout.log"
  local stderr_log="$TEST_ROOT/removed-group-hash-seed.stderr.log"

  if bash "$RUNNER" --group-hash-seed 7 >"$stdout_log" 2>"$stderr_log"; then
    echo "expected removed group hash seed option to fail" >&2
    exit 1
  fi
  grep -Fq -- "unknown parameter: --group-hash-seed" "$stderr_log"
}

run_removed_interface_option_tests() {
  local option="$1"
  shift
  local option_name=${option#--}
  local stdout_log="$TEST_ROOT/removed-${option_name}.stdout.log"
  local stderr_log="$TEST_ROOT/removed-${option_name}.stderr.log"

  if bash "$RUNNER" "$option" "$@" >"$stdout_log" 2>"$stderr_log"; then
    echo "expected removed traffic-matrix option to fail: $option" >&2
    exit 1
  fi
  grep -Fq -- "unknown parameter: $option" "$stderr_log"
}

run_plot_only_skips_simulation_test() {
  local test_dir="$TEST_ROOT/plot-only"
  local stdout_log="$test_dir/stdout.log"
  local stderr_log="$test_dir/stderr.log"

  mkdir -p "$test_dir"
  if bash "$RUNNER" \
    --kind germany17 \
    --plot-only \
    --enable-baseline-plot \
    --baseline-bm dt \
    --epoch-xml "$XML_PATH" \
    --run-root "$test_dir/results" \
    >"$stdout_log" 2>"$stderr_log"; then
    echo "expected plot-only with no summary data to fail" >&2
    exit 1
  fi
  grep -Fq -- "summary data directory does not exist:" "$stderr_log"
  if grep -Eq '^\[stage:(build|matrix-preparation|simulation)\]' "$stdout_log"; then
    echo "plot-only unexpectedly entered a build or simulation stage" >&2
    exit 1
  fi
}

run_traffic_analysis_plot_only_output_test() {
  local test_dir="$TEST_ROOT/traffic-analysis-plot-only"
  local run_root="$test_dir/results"
  local stdout_log="$test_dir/stdout.log"
  local stderr_log="$test_dir/stderr.log"
  local data_dir
  local scenario_root
  local common_args=(
    --kind germany17
    --plot-only
    --enable-traffic-analysis-plot
    --run-root "$run_root"
  )

  mkdir -p "$test_dir"
  if bash "$RUNNER" "${common_args[@]}" >"$stdout_log" 2>"$stderr_log"; then
    echo "expected standalone traffic-analysis plot-only without summary data to fail" >&2
    exit 1
  fi
  data_dir=$(sed -n 's/^summary data directory does not exist: //p' "$stderr_log")
  if [[ -z "$data_dir" ]]; then
    echo "standalone traffic-analysis plot-only was not accepted" >&2
    cat "$stderr_log" >&2
    exit 1
  fi
  mkdir -p "$data_dir"
  scenario_root=${data_dir%/data/summary/by-load}

  bash "$RUNNER" "${common_args[@]}" >"$stdout_log" 2>"$stderr_log"
  if [[ -s "$stderr_log" ]]; then
    cat "$stderr_log" >&2
    exit 1
  fi
  [[ -d "$scenario_root/plots/traffic-analysis/per-load" ]]
  [[ ! -d "$scenario_root/plots/unified" ]]
  [[ -s "$scenario_root/logs/summary/plot-traffic-analysis-flow-size-cdf.log" ]]
  [[ -s "$scenario_root/logs/summary/plot-traffic-analysis-heatmap.log" ]]
  [[ "$(grep -Ec '^\[stage:flow-size-cdf\] group=traffic-analysis status=start' "$stdout_log")" -eq 1 ]]
  [[ "$(grep -Ec '^\[stage:heatmap\] group=traffic-analysis status=start' "$stdout_log")" -eq 1 ]]

  bash "$RUNNER" "${common_args[@]}" \
    --enable-baseline-plot \
    --baseline-bm dt \
    >"$stdout_log" \
    2>"$stderr_log"
  if [[ -s "$stderr_log" ]]; then
    cat "$stderr_log" >&2
    exit 1
  fi
  [[ -d "$scenario_root/plots/baseline/per-load" ]]
  local stage log
  for stage in drop-rate-by-bm congested-voq across-load; do
    log="$scenario_root/logs/summary/plot-baseline-$stage.log"
    grep -Fq 'plot_backbone_summary_outputs.py' "$log"
    grep -Eq -- "--stage +$stage " "$log"
    grep -Eq -- '--bm +dt' "$log"
  done
  if grep -Fq -- '--bm ' "$scenario_root/logs/summary/plot-traffic-analysis-heatmap.log"; then
    echo "algorithm filter was passed to the shared traffic view" >&2
    exit 1
  fi
  [[ -d "$scenario_root/plots/traffic-analysis/per-load" ]]
  [[ ! -e "$scenario_root/logs/summary/plot-baseline-flow-size-cdf.log" ]]
  [[ ! -e "$scenario_root/logs/summary/plot-baseline-heatmap.log" ]]
  [[ "$(grep -Ec '^\[stage:flow-size-cdf\] group=traffic-analysis status=start' "$stdout_log")" -eq 1 ]]
  [[ "$(grep -Ec '^\[stage:heatmap\] group=traffic-analysis status=start' "$stdout_log")" -eq 1 ]]
  if grep -Eq '^\[stage:(flow-size-cdf|heatmap)\] group=(baseline|unified)' "$stdout_log"; then
    echo "traffic-analysis stages leaked into an algorithm plot view" >&2
    exit 1
  fi
}

help_output=$(bash "$RUNNER" --help)
grep -Fq -- '--enable-baseline' <<< "$help_output"
grep -Fq -- '--enable-ablation' <<< "$help_output"
grep -Fq -- '--enable-themis-varients' <<< "$help_output"
grep -Fq -- '--baseline-bm' <<< "$help_output"
grep -Fq -- '--ablation-bm' <<< "$help_output"
grep -Fq -- '--themis-varients-bm' <<< "$help_output"
grep -Fq -- 'bbm dt occamy pushout themis themis-sbm-o4-i0p125' <<< "$help_output"
grep -Fq -- 'themis themis-sbm-o16-i1' <<< "$help_output"
grep -Fq -- '--topology-yaml' <<< "$help_output"
grep -Fq -- '--enable-baseline-plot' <<< "$help_output"
grep -Fq -- '--enable-ablation-plot' <<< "$help_output"
grep -Fq -- '--enable-themis-varients-plot' <<< "$help_output"
grep -Fq -- '--enable-traffic-analysis-plot' <<< "$help_output"
grep -Fq -- '--plot-parallel' <<< "$help_output"
grep -Fq -- '--reduction-method' <<< "$help_output"
grep -Fq -- '--split-alpha' <<< "$help_output"
grep -Fq -- '--split-selection' <<< "$help_output"
grep -Fq -- '--flow-start-mode' <<< "$help_output"
grep -Fq -- '--flow-start-mean-us' <<< "$help_output"
grep -Fq -- '--matrix-prepare-parallel' <<< "$help_output"
grep -Fq -- '--max-parallel' <<< "$help_output"
grep -Fq -- '--summary-parallel' <<< "$help_output"
grep -Fq -- '--summary-data' <<< "$help_output"
grep -Fq -- '--no-aggregate-epochs' <<< "$help_output"

for removed_option in \
  --run-mode --comparison-bm --auto-summary --auto-heatmap --auto-flow-size-cdf \
  --ablation-groups --ablation-stacked-area --themis-fixed-out-o8-cases \
  --themis-fixed-out-o4-cases --themis-fixed-out-o2-cases --themis-include-legacy \
  --brain-topology-yaml; do
  if grep -Fq -- "$removed_option" <<< "$help_output"; then
    echo "removed traffic-matrix option is still documented: $removed_option" >&2
    exit 1
  fi
done

grep -Fq -- '--group-hash-mode' <<< "$help_output"
grep -Fq -- '--group-hash-buckets' <<< "$help_output"
grep -Fq -- 'direct-no-source-prefix' <<< "$help_output"
grep -Fq -- 'direct-source-prefix' <<< "$help_output"
grep -Fq -- 'per-epoch soft cap' <<< "$help_output"
grep -Fq -- 'same group' <<< "$help_output"
if grep -Fq -- '--group-hash-seed' <<< "$help_output"; then
  echo "removed --group-hash-seed option is still documented" >&2
  exit 1
fi
run_conflicting_aggregation_test
run_invalid_reduction_method_test
run_invalid_group_hash_mode_test
run_invalid_split_alpha_test
run_invalid_split_selection_test
run_invalid_flow_start_mode_test
run_invalid_load_aware_flow_start_test
run_invalid_flow_start_mean_test
run_invalid_summary_parallel_test
run_removed_summary_stage_parallel_test
run_removed_group_hash_seed_test
run_removed_interface_option_tests --run-mode comparison
run_removed_interface_option_tests --comparison-bm dt
run_removed_interface_option_tests --auto-summary
run_removed_interface_option_tests --auto-heatmap
run_removed_interface_option_tests --auto-flow-size-cdf
run_removed_interface_option_tests --ablation-groups
run_removed_interface_option_tests --ablation-stacked-area
run_removed_interface_option_tests --themis-fixed-out-o8-cases cases
run_removed_interface_option_tests --themis-fixed-out-o4-cases cases
run_removed_interface_option_tests --themis-fixed-out-o2-cases cases
run_removed_interface_option_tests --themis-include-legacy 1
run_removed_interface_option_tests --brain-topology-yaml topology.yaml
run_plot_only_skips_simulation_test
run_simulation_batch_test
run_traffic_analysis_plot_only_output_test
run_themis_variants_test
run_reduction_test
run_group_weighted_prepare_test
run_group_weighted_no_source_prefix_prepare_test
run_group_weighted_source_prefix_prepare_test
run_view_test baseline
run_view_test ablation
run_build_log_location_test
printf 'traffic-matrix logging smoke test passed\n'
