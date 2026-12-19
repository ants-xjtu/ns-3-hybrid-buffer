#!/usr/bin/env bash

set -euo pipefail

SCRIPT_DIR=$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)
REPO_ROOT=$(cd "$SCRIPT_DIR/../../.." && pwd)
RUNNER="$REPO_ROOT/run-star-sim-backbone-pcap-trace.sh"
TOPOLOGY_YAML="$REPO_ROOT/examples/hybrid-buffer/star-sim-backbone-tests/scenarios/topologyBackBoneStar128x50G.yaml"
TEST_ROOT=$(mktemp -d "${TMPDIR:-/tmp}/pcap-trace-shell-test.XXXXXX")
trap 'rm -rf -- "$TEST_ROOT"' EXIT

mkdir -p "$TEST_ROOT/bin"
ln -s /bin/true "$TEST_ROOT/bin/ns3.37-star-sim-backbone-trace-optimized"

bash "$RUNNER" \
  --run-root "$TEST_ROOT/results" \
  --binary-dir "$TEST_ROOT/bin" \
  --enable-baseline \
  --enable-ablation \
  --topology-yaml "$TOPOLOGY_YAML" \
  --profiles default \
  --baseline-bm "dt themis-sbm-o4-i0p125" \
  --ablation-bm "dt bbm dt-spill" \
  --enable-baseline-plot \
  --enable-ablation-plot \
  --link-gbps 100 \
  --start-load-percent 20 \
  --end-load-percent 20 \
  --step-load-percent 10 \
  --segment-us 100 \
  --input-bin-us 100 \
  --destination-key prefix-ecmp \
  --ecmp-width 8 \
  --hash-time-slice-us 100 \
  --flow-start-mode load-aware \
  --flow-start-mean-us auto \
  --max-parallel=04 \
  --summary-parallel 3 \
  --plot-parallel 5 \
  --enable-traffic-analysis-plot \
  --dry-run \
  > "$TEST_ROOT/stdout.log" \
  2> "$TEST_ROOT/stderr.log"

if [[ -s "$TEST_ROOT/stderr.log" ]]; then
  cat "$TEST_ROOT/stderr.log" >&2
  exit 1
fi
if awk '
  !NF { next }
  $1 == "[info]" { next }
  $1 == "[stage:build]" {
    if ($2 == "status=start") { if (NF != 2) exit 1; next }
    if (NF != 3 || $2 !~ /^status=(done|failed)$/ || $3 !~ /^elapsed_s=[0-9]+[.][0-9][0-9][0-9]$/) exit 1
    next
  }
  $1 ~ /^\[stage:/ {
    if ($3 == "status=start") { if (NF != 3) exit 1; next }
    if (NF != 4 || $3 !~ /^status=(done|failed)$/ || $4 !~ /^elapsed_s=[0-9]+[.][0-9][0-9][0-9]$/) exit 1
    next
  }
  { exit 1 }
' "$TEST_ROOT/stdout.log"; then
  :
else
  echo "PCAP terminal output is not a compact info/stage line" >&2
  cat "$TEST_ROOT/stdout.log" >&2
  exit 1
fi

grep -Fq "[info] experiment=pcap-trace run_group=unified enable_baseline=1 enable_ablation=1 enable_themis_varients=0 enable_baseline_plot=1 enable_ablation_plot=1 enable_themis_varients_plot=0 topology_yaml=$TOPOLOGY_YAML profiles=default baseline_bms=dt,themis-sbm-o4-i0p125 ablation_bms=dt,bbm,dt-spill " \
  "$TEST_ROOT/stdout.log"
grep -Fq 'flow_start_mode=load-aware flow_start_mean_us=auto' "$TEST_ROOT/stdout.log"
grep -Fq 'summary_parallel=3' "$TEST_ROOT/stdout.log"
grep -Fq 'plot_parallel=5' "$TEST_ROOT/stdout.log"
grep -Fq 'enable_traffic_analysis_plot=1' "$TEST_ROOT/stdout.log"
grep -Eq '^\[stage:all-pipelines\] group=unified status=done elapsed_s=[0-9]+[.][0-9][0-9][0-9]$' \
  "$TEST_ROOT/stdout.log"
grep -Fq "destination_key=prefix-ecmp ecmp_width=8 result_base=$TEST_ROOT/results destination_dir=prefix-ecmp-8way" \
  "$TEST_ROOT/stdout.log"
if grep -Eq '^\[stage:.* scenario=' "$TEST_ROOT/stdout.log"; then
  echo "scenario field leaked to a PCAP terminal stage" >&2
  exit 1
fi
if grep -Eq '^\[(mode|run|done|fail)\]' "$TEST_ROOT/stdout.log"; then
  echo "detailed PCAP output leaked to the terminal" >&2
  exit 1
fi
if grep -Eq '^\[stage:(pipeline|scenario-pipeline)\]' "$TEST_ROOT/stdout.log"; then
  echo "pipeline stage leaked to the PCAP terminal" >&2
  exit 1
fi

scenario_config_root="$TEST_ROOT/results/100G-100us-100us-timeslice-100us"
destination_root="$scenario_config_root/prefix-ecmp-8way"
if [[ ! -d "$destination_root" ]]; then
  echo "missing destination-specific PCAP result root" >&2
  exit 1
fi
unexpected_root=$(find "$scenario_config_root" -mindepth 1 -maxdepth 1 ! -path "$destination_root" -print -quit)
if [[ -n "$unexpected_root" ]]; then
  echo "PCAP output escaped destination-specific result root: $unexpected_root" >&2
  exit 1
fi
if find "$TEST_ROOT/results" -mindepth 1 -maxdepth 1 -type d \
    -name 'star-sim-backbone-trace-*' -print -quit | grep -q .; then
  echo "legacy PCAP scenario directory was created below run root" >&2
  exit 1
fi

all_log=$(find "$destination_root" -type f -path '*/logs/pipeline-unified.log' -print -quit)
if [[ -z "$all_log" || ! -s "$all_log" ]]; then
  echo "missing unified PCAP pipeline log" >&2
  exit 1
fi
if find "$destination_root" -type f -path '*/logs/pipeline-comparison.log' -print -quit | grep -q .; then
  echo "comparison pipeline was duplicated beside the unified run" >&2
  exit 1
fi
if find "$destination_root" -type f -path '*/logs/pipeline-ablation.log' -print -quit | grep -q .; then
  echo "ablation pipeline was duplicated beside the unified run" >&2
  exit 1
fi
grep -Fq '[mode] group=unified' "$all_log"
grep -Fq 'run_pcap_trace_pipeline.py' "$all_log"
if grep -Fq -- '--auto-summary' "$all_log"; then
  echo "removed --auto-summary option leaked into pipeline command" >&2
  exit 1
fi
grep -Fq -- '--enable-traffic-analysis-plot' "$all_log"
if grep -Fq -- '--no-summary-data' "$all_log"; then
  echo "plotting new simulations requires summary CSVs by default" >&2
  exit 1
fi
grep -Eq -- '--destination-key +prefix-ecmp' "$all_log"
grep -Eq -- '--ecmp-width +8' "$all_log"
grep -Eq -- '--hash-time-slice-us +100' "$all_log"
grep -Eq -- '--flow-start-mode +load-aware' "$all_log"
grep -Eq -- '--flow-start-mean-us +auto' "$all_log"
grep -Eq -- '--parallel +4' "$all_log"
grep -Eq -- '--summary-parallel +3' "$all_log"
grep -Eq -- '--plot-parallel +5' "$all_log"
grep -Eq -- "--topology-yaml +$TOPOLOGY_YAML" "$all_log"
grep -Fq -- '--plot-view  baseline=dt\,themis-sbm-o4-i0p125' "$all_log"
grep -Fq -- '--plot-view  ablation=dt\,bbm\,dt-spill' "$all_log"
grep -Fq -- '--enable-baseline-plot' "$all_log"
grep -Fq -- '--enable-ablation-plot' "$all_log"
if grep -Eq -- '--ablation-(groups|stacked-area)' "$all_log"; then
  echo "removed manual ablation plot option leaked into pipeline command" >&2
  exit 1
fi
grep -Fq '[planned]' "$all_log"
mode_bms=$(sed -n 's/.* bms=\([^ ]*\) parallel=.*/\1/p' "$all_log")
if [[ "$mode_bms" != "dt,themis-sbm-o4-i0p125,bbm,dt-spill" ]]; then
  echo "unexpected unified BM list: $mode_bms" >&2
  exit 1
fi
if [[ "$(tr ',' '\n' <<< "$mode_bms" | grep -cx 'dt')" -ne 1 ]]; then
  echo "dt was scheduled more than once" >&2
  exit 1
fi
if [[ "$(tr ',' '\n' <<< "$mode_bms" | grep -cx 'bbm')" -ne 1 ]]; then
  echo "bbm was scheduled more than once" >&2
  exit 1
fi

build_log="$destination_root/logs/build.log"
if [[ ! -s "$build_log" ]]; then
  echo "missing build log in final PCAP scenario directory" >&2
  exit 1
fi
grep -Fq '[planned] ./ns3 build star-sim-backbone-trace' "$build_log"
if [[ -e "$scenario_config_root/build.log" ]]; then
  echo "build log leaked to the PCAP run root" >&2
  exit 1
fi

traffic_only_root="$TEST_ROOT/traffic-analysis-only-results"
bash "$RUNNER" \
  --run-root "$traffic_only_root" \
  --binary-dir "$TEST_ROOT/bin" \
  --topology-yaml "$TOPOLOGY_YAML" \
  --profiles default \
  --plot-only \
  --enable-traffic-analysis-plot \
  --dry-run \
  >"$TEST_ROOT/traffic-analysis-only.stdout.log" \
  2>"$TEST_ROOT/traffic-analysis-only.stderr.log"
if [[ -s "$TEST_ROOT/traffic-analysis-only.stderr.log" ]]; then
  cat "$TEST_ROOT/traffic-analysis-only.stderr.log" >&2
  exit 1
fi
traffic_only_log=$(find "$traffic_only_root" -type f -path '*/logs/pipeline-unified.log' -print -quit)
if [[ -z "$traffic_only_log" || ! -s "$traffic_only_log" ]]; then
  echo "missing traffic-analysis-only PCAP pipeline log" >&2
  exit 1
fi
grep -Fq -- '--enable-traffic-analysis-plot' "$traffic_only_log"
grep -Fq -- '--plot-only' "$traffic_only_log"
grep -Fq -- 'bms=bbm,dt,occamy,pushout,themis,themis-sbm-o4-i0p125' "$traffic_only_log"

sweep_root="$TEST_ROOT/themis-varients-results"
bash "$RUNNER" \
  --run-root "$sweep_root" \
  --binary-dir "$TEST_ROOT/bin" \
  --enable-themis-varients \
  --enable-themis-varients-plot \
  --topology-yaml "$TOPOLOGY_YAML" \
  --profiles default \
  --start-load-percent 20 \
  --end-load-percent 20 \
  --step-load-percent 10 \
  --segment-us 100 \
  --input-bin-us 100 \
  --dry-run \
  >"$TEST_ROOT/themis-sweep.stdout.log" \
  2>"$TEST_ROOT/themis-sweep.stderr.log"
if [[ -s "$TEST_ROOT/themis-sweep.stderr.log" ]]; then
  cat "$TEST_ROOT/themis-sweep.stderr.log" >&2
  exit 1
fi
grep -Fq 'enable_themis_varients=1' "$TEST_ROOT/themis-sweep.stdout.log"
grep -Fq 'themis_varients_bms=themis,themis-sbm-o16-i1,themis-sbm-o16-i0p5,themis-sbm-o16-i0p25,themis-sbm-o16-i0p125,themis-sbm-o8-i1,themis-sbm-o8-i0p5,themis-sbm-o8-i0p25,themis-sbm-o8-i0p125,themis-sbm-o4-i1,themis-sbm-o4-i0p5,themis-sbm-o4-i0p25,themis-sbm-o4-i0p125,themis-sbm-o2-i1,themis-sbm-o2-i0p5,themis-sbm-o2-i0p25,themis-sbm-o2-i0p125' \
  "$TEST_ROOT/themis-sweep.stdout.log"
grep -Fq 'run_bms=themis,themis-sbm-o16-i1,themis-sbm-o16-i0p5,themis-sbm-o16-i0p25,themis-sbm-o16-i0p125,themis-sbm-o8-i1,themis-sbm-o8-i0p5,themis-sbm-o8-i0p25,themis-sbm-o8-i0p125,themis-sbm-o4-i1,themis-sbm-o4-i0p5,themis-sbm-o4-i0p25,themis-sbm-o4-i0p125,themis-sbm-o2-i1,themis-sbm-o2-i0p5,themis-sbm-o2-i0p25,themis-sbm-o2-i0p125' \
  "$TEST_ROOT/themis-sweep.stdout.log"
sweep_log=$(find "$sweep_root" -type f -path '*/logs/pipeline-unified.log' -print -quit)
if [[ -z "$sweep_log" || ! -s "$sweep_log" ]]; then
  echo "missing Themis sweep PCAP pipeline log" >&2
  exit 1
fi
grep -Fq 'bms=themis,themis-sbm-o16-i1,themis-sbm-o16-i0p5,themis-sbm-o16-i0p25,themis-sbm-o16-i0p125,themis-sbm-o8-i1,themis-sbm-o8-i0p5,themis-sbm-o8-i0p25,themis-sbm-o8-i0p125,themis-sbm-o4-i1,themis-sbm-o4-i0p5,themis-sbm-o4-i0p25,themis-sbm-o4-i0p125,themis-sbm-o2-i1,themis-sbm-o2-i0p5,themis-sbm-o2-i0p25,themis-sbm-o2-i0p125' \
  "$sweep_log"
if grep -Fq -- '--run-group' "$sweep_log"; then
  echo "removed --run-group option leaked into pipeline command" >&2
  exit 1
fi
grep -Fq -- '--plot-view  themis-varients=themis\,themis-sbm-o16-i1\,themis-sbm-o16-i0p5' "$sweep_log"
grep -Fq -- '--enable-themis-varients-plot' "$sweep_log"

help_output=$(bash "$RUNNER" --help)
grep -Fq -- '--destination-key' <<< "$help_output"
grep -Fq -- '--ecmp-width' <<< "$help_output"
if grep -Fq -- '--endpoint-key' <<< "$help_output"; then
  echo "removed endpoint-key option is still advertised" >&2
  exit 1
fi
grep -Fq -- '--flow-start-mode' <<< "$help_output"
grep -Fq -- '--flow-start-mean-us' <<< "$help_output"
grep -Fq -- '95% completion target' <<< "$help_output"
grep -Fq -- '--summary-parallel' <<< "$help_output"
grep -Fq -- '--plot-parallel' <<< "$help_output"
grep -Fq -- '--summary-data' <<< "$help_output"
grep -Fq -- '--no-summary-data' <<< "$help_output"
grep -Fq -- '--plot-only' <<< "$help_output"
grep -Fq -- '--force-rerun' <<< "$help_output"
grep -Fq -- '--enable-baseline' <<< "$help_output"
grep -Fq -- '--enable-ablation' <<< "$help_output"
grep -Fq -- '--enable-themis-varients' <<< "$help_output"
grep -Fq -- '--baseline-bm' <<< "$help_output"
grep -Fq -- '--ablation-bm' <<< "$help_output"
grep -Fq -- '--themis-varients-bm' <<< "$help_output"
grep -Fq -- '--enable-baseline-plot' <<< "$help_output"
grep -Fq -- '--enable-ablation-plot' <<< "$help_output"
grep -Fq -- '--enable-themis-varients-plot' <<< "$help_output"
grep -Fq -- '--enable-traffic-analysis-plot' <<< "$help_output"
for removed_option in \
    --postprocess \
    --auto-flow-size-cdf \
    --auto-heatmap \
    --enable-flow-size-cdf-plot \
    --enable-heatmap-plot \
    --ablation-groups \
    --ablation-stacked-area; do
  if grep -Fq -- "$removed_option" <<< "$help_output"; then
    echo "removed plot option is still advertised: $removed_option" >&2
    exit 1
  fi
  if bash "$RUNNER" "$removed_option" \
      >"$TEST_ROOT/removed-option.stdout" \
      2>"$TEST_ROOT/removed-option.stderr"; then
    echo "PCAP runner accepted removed option: $removed_option" >&2
    exit 1
  fi
  grep -Fq -- "unknown parameter: $removed_option" "$TEST_ROOT/removed-option.stderr"
done
grep -Fq -- '--topology-yaml' <<< "$help_output"
grep -Fq -- 'bbm dt occamy pushout themis themis-sbm-o4-i0p125' <<< "$help_output"
if grep -Eq -- '--(run-mode|comparison-bm|auto-summary|capacities|topology-sram)' <<< "$help_output"; then
  echo "removed PCAP option is still advertised" >&2
  exit 1
fi

for old_bm in bbm-no-bandwidth dt-evict themis-portwise pw-o8-i1; do
  if bash "$RUNNER" \
      --run-root "$TEST_ROOT/rejected-$old_bm" \
      --binary-dir "$TEST_ROOT/bin" \
      --baseline-bm "$old_bm" \
      --enable-baseline \
      --dry-run \
      >"$TEST_ROOT/rejected-$old_bm.stdout" \
      2>"$TEST_ROOT/rejected-$old_bm.stderr"; then
    echo "old BM name was accepted: $old_bm" >&2
    exit 1
  fi
  grep -Fq -- "unsupported bm: $old_bm" "$TEST_ROOT/rejected-$old_bm.stderr"
done

for old_option in --run-mode --comparison-bm --auto-summary --capacities \
    --topology-sram256mb --topology-sram32mb-dram8gb; do
  if bash "$RUNNER" "$old_option" all --dry-run \
      >"$TEST_ROOT/rejected-option.stdout" \
      2>"$TEST_ROOT/rejected-option.stderr"; then
    echo "removed option was accepted: $old_option" >&2
    exit 1
  fi
  grep -Fq -- "unknown parameter: $old_option" "$TEST_ROOT/rejected-option.stderr"
done

if bash "$RUNNER" \
    --topology-yaml "$TEST_ROOT/missing-topology.yaml" \
    --enable-baseline \
    --dry-run \
    >"$TEST_ROOT/missing-topology.stdout" \
    2>"$TEST_ROOT/missing-topology.stderr"; then
  echo "missing topology YAML was accepted" >&2
  exit 1
fi
grep -Fq -- "topology YAML does not exist: $TEST_ROOT/missing-topology.yaml" \
  "$TEST_ROOT/missing-topology.stderr"

if bash "$RUNNER" --destination-key ip-port >"$TEST_ROOT/invalid-key.stdout" 2>"$TEST_ROOT/invalid-key.stderr"; then
  echo "invalid destination key was accepted" >&2
  exit 1
fi
grep -Fq -- '--destination-key must be ip, prefix, pure-ecmp, or prefix-ecmp' "$TEST_ROOT/invalid-key.stderr"

if bash "$RUNNER" --flow-start-mode delayed >"$TEST_ROOT/invalid-mode.stdout" 2>"$TEST_ROOT/invalid-mode.stderr"; then
  echo "invalid flow start mode was accepted" >&2
  exit 1
fi
grep -Fq -- '--flow-start-mode must be random, load-aware, load-aware-incast, or zero' "$TEST_ROOT/invalid-mode.stderr"

if bash "$RUNNER" --flow-start-mode load-aware --flow-start-mean-us 50 \
    >"$TEST_ROOT/load-aware-mean.stdout" 2>"$TEST_ROOT/load-aware-mean.stderr"; then
  echo "load-aware mode accepted an explicit flow start mean" >&2
  exit 1
fi
grep -Fq -- '--flow-start-mean-us must be auto in load-aware modes' \
  "$TEST_ROOT/load-aware-mean.stderr"

if bash "$RUNNER" --flow-start-mode load-aware-incast --flow-start-mean-us 50 \
    >"$TEST_ROOT/load-aware-incast-mean.stdout" \
    2>"$TEST_ROOT/load-aware-incast-mean.stderr"; then
  echo "load-aware-incast mode accepted an explicit flow start mean" >&2
  exit 1
fi
grep -Fq -- '--flow-start-mean-us must be auto in load-aware modes' \
  "$TEST_ROOT/load-aware-incast-mean.stderr"

if bash "$RUNNER" --flow-start-mode load-aware --end-load-percent 100 \
    >"$TEST_ROOT/load-aware-full-load.stdout" 2>"$TEST_ROOT/load-aware-full-load.stderr"; then
  echo "load-aware mode accepted a 100 percent load" >&2
  exit 1
fi
grep -Fq -- '--flow-start-mode load-aware requires load percentages below 100' \
  "$TEST_ROOT/load-aware-full-load.stderr"

if ! bash "$RUNNER" \
    --run-root "$TEST_ROOT/incast-full-load-results" \
    --binary-dir "$TEST_ROOT/bin" \
    --enable-baseline \
    --flow-start-mode load-aware-incast \
    --start-load-percent 100 \
    --end-load-percent 100 \
    --dry-run \
    >"$TEST_ROOT/load-aware-incast-full-load.stdout" \
    2>"$TEST_ROOT/load-aware-incast-full-load.stderr"; then
  echo "load-aware-incast mode rejected a 100 percent load" >&2
  exit 1
fi
if [[ -s "$TEST_ROOT/load-aware-incast-full-load.stderr" ]]; then
  cat "$TEST_ROOT/load-aware-incast-full-load.stderr" >&2
  exit 1
fi

if bash "$RUNNER" --flow-start-mode load-aware-incast --end-load-percent 101 \
    >"$TEST_ROOT/load-aware-incast-overfull.stdout" \
    2>"$TEST_ROOT/load-aware-incast-overfull.stderr"; then
  echo "load-aware-incast mode accepted a load above 100 percent" >&2
  exit 1
fi
grep -Fq -- '--flow-start-mode load-aware-incast requires load percentages at most 100' \
  "$TEST_ROOT/load-aware-incast-overfull.stderr"

if bash "$RUNNER" \
    --run-root "$TEST_ROOT/plot-only-results" \
    --binary-dir "$TEST_ROOT/bin" \
    --plot-only \
    --enable-baseline-plot \
    --topology-yaml "$TOPOLOGY_YAML" \
    --profiles default \
    --start-load-percent 20 \
    --end-load-percent 20 \
    --step-load-percent 10 \
    --segment-us 100 \
    --input-bin-us 100 \
    --dry-run \
    >"$TEST_ROOT/plot-only.stdout" \
    2>"$TEST_ROOT/plot-only.stderr"; then
  :
else
  echo "plot-only did not accept plot selection without simulation enable" >&2
  cat "$TEST_ROOT/plot-only.stderr" >&2
  exit 1
fi
if [[ -s "$TEST_ROOT/plot-only.stderr" ]]; then
  cat "$TEST_ROOT/plot-only.stderr" >&2
  exit 1
fi
grep -Fq 'enable_baseline=0 enable_ablation=0 enable_themis_varients=0 enable_baseline_plot=1' \
  "$TEST_ROOT/plot-only.stdout"
grep -Fq 'run_bms=bbm,dt,occamy,pushout,themis,themis-sbm-o4-i0p125' \
  "$TEST_ROOT/plot-only.stdout"

default_args=(--run-root "$TEST_ROOT/default-results" --binary-dir "$TEST_ROOT/bin" --dry-run)
default_log="$TEST_ROOT/default-results/50G-400us-400us-timeslice-400us/prefix-ecmp-8way/logs/pipeline-unified.log"
bash "$RUNNER" "${default_args[@]}" >"$TEST_ROOT/default.stdout"
grep -Fq 'enable_baseline=1 enable_ablation=0 enable_themis_varients=0' "$TEST_ROOT/default.stdout"
grep -Fq 'bms=bbm,dt,occamy,pushout,themis,themis-sbm-o4-i0p125 parallel=24' "$default_log"
grep -Fq -- "--results-root  $REPO_ROOT/examples/hybrid-buffer/star-sim-backbone-tests/traces" "$default_log"
cp "$default_log" "$TEST_ROOT/default-plan.log"

# Supplying all the defaults explicitly must produce the same pipeline command.
bash "$RUNNER" "${default_args[@]}" \
  --skip-generate 1 --destination-key prefix-ecmp --ecmp-width 8 --hash-time-slice-us 400 \
  --segment-us 400 --input-bin-us 400 --link-gbps 50 --num-segments 128 \
  --start-load-percent 20 --end-load-percent 90 --step-load-percent 10 \
  --enable-baseline --no-summary-data --parallel 24 --port-count 128 \
  --flow-start-mode random --flow-start-mean-us 20 --enable-tracing 1 --pkt-size 996 \
  >"$TEST_ROOT/explicit.stdout"
diff -u "$TEST_ROOT/default-plan.log" "$default_log"

# New samples must not overwrite the bundled MAWI inputs.
touch "$TEST_ROOT/input.csv"
bash "$RUNNER" "${default_args[@]}" --skip-generate 0 --input "$TEST_ROOT/input.csv" \
  >"$TEST_ROOT/generate.stdout"
grep -Fq -- "--results-root  $TEST_ROOT/default-results/generated-traces" "$default_log"

bash "$RUNNER" "${default_args[@]}" --enable-ablation --ablation-bm dt-spill --summary-data \
  >"$TEST_ROOT/ablation.stdout"
grep -Fq 'bms=dt-spill parallel=24' "$default_log"
if grep -Fq -- '--no-summary-data' "$default_log"; then
  echo "--summary-data did not restore CSV generation" >&2
  exit 1
fi

for value in 0 -1 nan inf bad; do
  if bash "$RUNNER" --flow-start-mean-us "$value" \
      >"$TEST_ROOT/invalid-mean-${value}.stdout" \
      2>"$TEST_ROOT/invalid-mean-${value}.stderr"; then
    echo "invalid flow start mean was accepted: $value" >&2
    exit 1
  fi
  grep -Fq -- '--flow-start-mean-us must be auto or a positive number' \
    "$TEST_ROOT/invalid-mean-${value}.stderr"
done

printf 'pcap-trace terminal logging smoke test passed\n'
