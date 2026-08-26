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

run_group_test() {
  local group="$1"
  local group_root="$TEST_ROOT/$group"
  local stdout_log="$group_root/stdout.log"
  local stderr_log="$group_root/stderr.log"
  local pipeline_log
  local preparation_log
  local other_group
  local heatmap_log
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
  if [[ "$group" == "comparison" ]]; then
    other_group=ablation
    plot_args=(--auto-summary --auto-flow-size-cdf --auto-heatmap)
    split_args=(--split-alpha 0.6 --split-selection receive)
    split_selection="receive"
    split_alpha="0.6"
    flow_start_args=(--flow-start-mode load-aware)
    flow_start_mode="load-aware"
  else
    other_group=comparison
    flow_start_mean_args=(--flow-start-mean-us 50)
    flow_start_mean_us="50"
  fi

  mkdir -p "$group_root"
  bash "$RUNNER" \
    --kind germany17 \
    --run-mode "$group" \
    --loads "30 40" \
    --epoch-sample-count 1 \
    --epoch-xml "$XML_PATH" \
    --run-root "$group_root/results" \
    --port-count 18 \
    --matrix-base "$group_root/matrix" \
    "${flow_start_mean_args[@]}" \
    --prepare-only 1 \
    --matrix-prepare-parallel 2 \
    "${plot_args[@]}" \
    "${split_args[@]}" \
    "${flow_start_args[@]}" \
    >"$stdout_log" \
    2>"$stderr_log"

  if [[ -s "$stderr_log" ]]; then
    cat "$stderr_log" >&2
    exit 1
  fi
  assert_compact_terminal_output "$stdout_log" "$group"
  grep -Fq "split_alpha=$split_alpha" "$stdout_log"
  grep -Fq "split_selection=$split_selection" "$stdout_log"
  grep -Fq "flow_start_mode=$flow_start_mode" "$stdout_log"
  grep -Fq "flow_start_value_us=$flow_start_mean_us" "$stdout_log"
  grep -Fq "reduction_method=drop-coldest" "$stdout_log"
  grep -Eq "^\[stage:all-pipelines\] group=$group status=done elapsed_s=[0-9]+([.][0-9]+)?$" \
    "$stdout_log"
  if grep -q "group=$other_group" "$stdout_log"; then
    echo "unexpected cross-group stage in $group output" >&2
    exit 1
  fi
  grep -Fq "matrix_prepare_parallel=2" "$stdout_log"
  grep -Eq '^\[info\].* kinds=germany17([[:space:]]|$)' "$stdout_log"

  pipeline_log=$(find "$group_root/results" -type f -path "*/$group/pipeline.log" -print -quit)
  if [[ -z "$pipeline_log" || ! -s "$pipeline_log" ]]; then
    echo "missing pipeline log for $group" >&2
    exit 1
  fi
  grep -Eq "^\[run\] group=$group scenario=germany17$" "$pipeline_log"
  grep -Eq "^\[stage:simulation\] group=$group scenario=germany17 status=start " "$pipeline_log"
  grep -Eq "^\[stage:simulation\] group=$group scenario=germany17 status=done " "$pipeline_log"
  grep -Eq "^\[stage:simulation-load\] group=$group scenario=germany17 status=start " "$pipeline_log"
  grep -Eq "^\[stage:simulation-load\] group=$group scenario=germany17 status=done " "$pipeline_log"
  if [[ "$flow_start_mode" == "load-aware" ]]; then
    grep -Fq '[flow-start] requested_mode=load-aware resolved_mode=load-aware load=30% matrix_duration_us=1000 total_idle_us=700' \
      "$pipeline_log"
    grep -Fq '[flow-start] requested_mode=load-aware resolved_mode=load-aware load=40% matrix_duration_us=1000 total_idle_us=600' \
      "$pipeline_log"
  fi

  preparation_log=$(find "$group_root/results" -type f -name matrix-preparation.log -print -quit)
  if [[ -z "$preparation_log" || ! -s "$preparation_log" ]]; then
    echo "missing matrix preparation log for $group" >&2
    exit 1
  fi
  grep -Fq "[configuration]" "$preparation_log"
  grep -Fq "run_mode=$group" "$preparation_log"
  grep -Fq "themis-portwise" "$preparation_log"
  grep -Fq "split_alpha=$split_alpha" "$preparation_log"
  grep -Fq "split_selection=$split_selection" "$preparation_log"
  grep -Fq "flow_start_mode=$flow_start_mode" "$preparation_log"
  grep -Fq "flow_start_mean_us=$flow_start_mean_us" "$preparation_log"
  cache_config=$(find "$group_root/matrix" -type f -name cache-config.txt -print -quit)
  if [[ -z "$cache_config" ]]; then
    echo "missing matrix cache config for $group" >&2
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
  if find "$group_root/results" -type f -name matrix-prebuild.log -print -quit | grep -q .; then
    echo "obsolete matrix-prebuild log exists for $group" >&2
    exit 1
  fi
  for load in 30 40; do
    matrix_dir=$(find "$group_root/matrix" -type d -name "100G-$load%" -print -quit)
    if [[ -z "$matrix_dir" || ! -s "$matrix_dir/sampled-matrix.txt" ||
          ! -s "$matrix_dir/sampled-parts-random.txt" ]]; then
      echo "missing prepared sampled matrix for $group load=$load" >&2
      exit 1
    fi
    load_log=$(find "$group_root/results" -type f \
      -name "matrix-preparation-load-$load.log" -print -quit)
    if [[ -z "$load_log" || ! -s "$load_log" ]]; then
      echo "missing matrix preparation load log for $group load=$load" >&2
      exit 1
    fi
    grep -Eq "^\[stage:matrix-preparation-load\] kind=germany17 load=$load% status=start$" \
      "$load_log"
    grep -Eq "^\[stage:matrix-preparation-load\] kind=germany17 load=$load% status=done " \
      "$load_log"
  done

  grep -Fq "converting the shared XML selection for germany17" "$preparation_log"

  if [[ "$group" == "comparison" ]]; then
    grep -Fq "auto_summary=1" "$preparation_log"
    grep -Fq "auto_flow_size_cdf=1" "$preparation_log"
    grep -Fq "auto_heatmap=1" "$preparation_log"
    heatmap_log=$(find "$group_root/results" -type f -name traffic-matrix-heat-map.log -print -quit)
    if [[ -z "$heatmap_log" || ! -s "$heatmap_log" ]]; then
      echo "missing traffic matrix heatmap log" >&2
      exit 1
    fi
    grep -Fq -- '--aggregate-epoch-count' "$heatmap_log"
    grep -Eq "^\[stage:traffic-matrix-heat-map\] group=$group scenario=germany17 status=start " "$pipeline_log"
    grep -Eq "^\[stage:traffic-matrix-heat-map\] group=$group scenario=germany17 status=done " "$pipeline_log"
  else
    grep -Fq "auto_summary=0" "$preparation_log"
    grep -Fq "auto_flow_size_cdf=0" "$preparation_log"
    grep -Fq "auto_heatmap=0" "$preparation_log"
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
  ln -s /bin/false "$fake_repo/ns3"

  if bash "$fake_repo/run-star-sim-backbone-traffic-matrix.sh" \
    --kind brain \
    --run-mode comparison \
    --loads 30 \
    --epoch-sample-count 1 \
    --epoch-xml "$XML_PATH" \
    --run-root "$run_root" \
    >"$stdout_log" \
    2>"$stderr_log"; then
    echo "expected the fake build to fail" >&2
    exit 1
  fi

  if [[ -e "$run_root/build.log" || -e "$run_root/brain/build.log" ]]; then
    echo "build.log was written above the concrete scenario directory" >&2
    exit 1
  fi

  build_log=$(find "$run_root/brain" -mindepth 2 -maxdepth 2 -type f -name build.log -print -quit)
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

run_reduction_test() {
  local test_dir="$TEST_ROOT/reduction"
  local stdout_log="$test_dir/stdout.log"
  local stderr_log="$test_dir/stderr.log"
  local cache_config
  local matrix_dir

  mkdir -p "$test_dir"
  bash "$RUNNER" \
    --kind germany17 \
    --run-mode comparison \
    --comparison-bm dt \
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
  local expected_total="3840"

  mkdir -p "$test_dir"
  bash "$RUNNER" \
    --kind brain \
    --run-mode comparison \
    --comparison-bm dt \
    --loads 30 \
    --epoch-sample-count 1 \
    --epoch-xml "$GROUP_XML_PATH" \
    --run-root "$test_dir/results" \
    --matrix-base "$test_dir/matrix" \
    --port-count 128 \
    --matrix-mode group_weighted \
    --prepare-only 1 \
    --auto-heatmap \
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
  preparation_log=$(find "$test_dir/results" -type f -name matrix-preparation.log -print -quit)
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
  heatmap_log=$(find "$test_dir/results" -type f -name traffic-matrix-heat-map.log -print -quit)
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

run_invalid_reduction_method_test() {
  local stdout_log="$TEST_ROOT/invalid-reduction.stdout.log"
  local stderr_log="$TEST_ROOT/invalid-reduction.stderr.log"

  if bash "$RUNNER" --reduction-method random >"$stdout_log" 2>"$stderr_log"; then
    echo "expected invalid reduction method to fail" >&2
    exit 1
  fi
  grep -Fq -- "--reduction-method must be drop-coldest or aggregate" "$stderr_log"
}

run_themis_sweep_test() {
  local sweep_root="$TEST_ROOT/themis-sweep"
  local stdout_log="$sweep_root/stdout.log"
  local stderr_log="$sweep_root/stderr.log"
  local pipeline_log
  local preparation_log

  mkdir -p "$sweep_root"
  bash "$RUNNER" \
    --kind germany17 \
    --run-mode themis-sweep \
    --loads 30 \
    --epoch-sample-count 1 \
    --epoch-xml "$XML_PATH" \
    --run-root "$sweep_root/results" \
    --port-count 18 \
    --matrix-base "$sweep_root/matrix" \
    --prepare-only 1 \
    >"$stdout_log" \
    2>"$stderr_log"

  if [[ -s "$stderr_log" ]]; then
    cat "$stderr_log" >&2
    exit 1
  fi
  assert_compact_terminal_output "$stdout_log" themis-sweep
  grep -Fq 'run_mode=themis-sweep' "$stdout_log"
  grep -Fq 'themis_sweep_cases=pw-o8-i1,pw-o8-i0p5,pw-o8-i0p25,pw-o8-i0p125,pw-o4-i1,pw-o4-i0p5,pw-o4-i0p25,pw-o4-i0p125,pw-o2-i1,pw-o2-i0p5,pw-o2-i0p25,pw-o2-i0p125,themis' \
    "$stdout_log"

  pipeline_log=$(find "$sweep_root/results" -type f -path '*/themis-sweep/pipeline.log' -print -quit)
  preparation_log=$(find "$sweep_root/results" -type f -name matrix-preparation.log -print -quit)
  for log_file in "$pipeline_log" "$preparation_log"; do
    if [[ -z "$log_file" || ! -s "$log_file" ]]; then
      echo "missing traffic-matrix Themis sweep log" >&2
      exit 1
    fi
  done
  grep -Fq '[themis-sweep] fixed-out-o8=pw-o8-i1 pw-o8-i0p5 pw-o8-i0p25 pw-o8-i0p125' \
    "$pipeline_log"
  grep -Fq '[themis-sweep] fixed-out-o4=pw-o4-i1 pw-o4-i0p5 pw-o4-i0p25 pw-o4-i0p125' \
    "$pipeline_log"
  grep -Fq '[themis-sweep] fixed-out-o2=pw-o2-i1 pw-o2-i0p5 pw-o2-i0p25 pw-o2-i0p125' \
    "$pipeline_log"
  grep -Fq 'themis_sweep_cases=pw-o8-i1 pw-o8-i0p5 pw-o8-i0p25 pw-o8-i0p125 pw-o4-i1 pw-o4-i0p5 pw-o4-i0p25 pw-o4-i0p125 pw-o2-i1 pw-o2-i0p5 pw-o2-i0p25 pw-o2-i0p125 themis' \
    "$preparation_log"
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

help_output=$(bash "$RUNNER" --help)
grep -Fq -- '--auto-summary' <<< "$help_output"
grep -Fq -- '--ablation-groups' <<< "$help_output"
grep -Fq -- '--ablation-stacked-area' <<< "$help_output"
grep -Fq -- '--auto-flow-size-cdf' <<< "$help_output"
grep -Fq -- '--auto-heatmap' <<< "$help_output"
grep -Fq -- '--reduction-method' <<< "$help_output"
grep -Fq -- '--split-alpha' <<< "$help_output"
grep -Fq -- '--split-selection' <<< "$help_output"
grep -Fq -- '--flow-start-mode' <<< "$help_output"
grep -Fq -- '--flow-start-mean-us' <<< "$help_output"
grep -Fq -- '--matrix-prepare-parallel' <<< "$help_output"
grep -Fq -- '--summary-parallel' <<< "$help_output"
if grep -Fq -- '--summary-stage-parallel' <<< "$help_output"; then
  echo "removed --summary-stage-parallel option is still documented" >&2
  exit 1
fi

grep -Fq -- '--group-hash-mode' <<< "$help_output"
grep -Fq -- '--group-hash-buckets' <<< "$help_output"
grep -Fq -- 'per-epoch soft cap' <<< "$help_output"
grep -Fq -- 'same group' <<< "$help_output"
if grep -Fq -- '--group-hash-seed' <<< "$help_output"; then
  echo "removed --group-hash-seed option is still documented" >&2
  exit 1
fi
run_invalid_reduction_method_test
run_invalid_split_alpha_test
run_invalid_split_selection_test
run_invalid_flow_start_mode_test
run_invalid_load_aware_flow_start_test
run_invalid_flow_start_mean_test
run_invalid_summary_parallel_test
run_removed_summary_stage_parallel_test
run_removed_group_hash_seed_test
run_themis_sweep_test
run_reduction_test
run_group_weighted_prepare_test
run_group_test comparison
run_group_test ablation
run_build_log_location_test
printf 'traffic-matrix logging smoke test passed\n'
