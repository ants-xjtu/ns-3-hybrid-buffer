#!/usr/bin/env bash

set -euo pipefail

SCRIPT_DIR=$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)
REPO_ROOT=$(cd "$SCRIPT_DIR/../../.." && pwd)
RUNNER="$REPO_ROOT/run-star-sim-backbone-pcap-trace.sh"
TEST_ROOT=$(mktemp -d "${TMPDIR:-/tmp}/pcap-trace-shell-test.XXXXXX")
trap 'rm -rf -- "$TEST_ROOT"' EXIT

mkdir -p "$TEST_ROOT/bin"
ln -s /bin/true "$TEST_ROOT/bin/ns3.37-star-sim-backbone-trace-optimized"

bash "$RUNNER" \
  --run-root "$TEST_ROOT/results" \
  --binary-dir "$TEST_ROOT/bin" \
  --run-mode all \
  --capacities sram32MB-dram8GB \
  --profiles default \
  --comparison-bm "dt themis-portwise" \
  --ablation-bm dt-spill \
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
  --summary-parallel 3 \
  --auto-summary \
  --ablation-groups \
  --ablation-stacked-area \
  --auto-flow-size-cdf \
  --auto-heatmap \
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

grep -Eq '^\[info\] experiment=pcap-trace run_mode=all .*comparison_bms=dt,themis-portwise ablation_bms=dt-spill ' \
  "$TEST_ROOT/stdout.log"
grep -Fq 'flow_start_mode=load-aware flow_start_mean_us=auto' "$TEST_ROOT/stdout.log"
grep -Fq 'summary_parallel=3' "$TEST_ROOT/stdout.log"
grep -Eq '^\[stage:all-pipelines\] group=all status=done elapsed_s=[0-9]+[.][0-9][0-9][0-9]$' \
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

scenario_config_root="$TEST_ROOT/results/star-sim-backbone-trace-sram32MB-dram8GB-default/100G-100us-100us-timeslice-100us"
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

comparison_log=$(find "$destination_root" -type f -path '*/comparison/pipeline.log' -print -quit)
ablation_log=$(find "$destination_root" -type f -path '*/ablation/pipeline.log' -print -quit)
for log_file in "$comparison_log" "$ablation_log"; do
  if [[ -z "$log_file" || ! -s "$log_file" ]]; then
    echo "missing PCAP pipeline log" >&2
    exit 1
  fi
  grep -Fq '[mode]' "$log_file"
  grep -Fq 'run_pcap_trace_pipeline.py' "$log_file"
  grep -Fq -- '--auto-summary' "$log_file"
  grep -Fq -- '--auto-flow-size-cdf' "$log_file"
  grep -Fq -- '--auto-heatmap' "$log_file"
  grep -Eq -- '--destination-key +prefix-ecmp' "$log_file"
  grep -Eq -- '--ecmp-width +8' "$log_file"
  grep -Eq -- '--hash-time-slice-us +100' "$log_file"
  grep -Eq -- '--flow-start-mode +load-aware' "$log_file"
  grep -Eq -- '--flow-start-mean-us +auto' "$log_file"
  grep -Eq -- '--summary-parallel +3' "$log_file"
  grep -Fq '[planned]' "$log_file"
done

if grep -Fq -- "--ablation-groups" "$comparison_log"; then
  echo "ablation grouping leaked into the comparison pipeline" >&2
  exit 1
fi
grep -Fq -- "--ablation-groups" "$ablation_log"
if grep -Fq -- "--ablation-stacked-area" "$comparison_log"; then
  echo "comparison pipeline unexpectedly received --ablation-stacked-area" >&2
  exit 1
fi
grep -Fq -- "--ablation-stacked-area" "$ablation_log"

build_log="$destination_root/build.log"
if [[ ! -s "$build_log" ]]; then
  echo "missing build log in final PCAP scenario directory" >&2
  exit 1
fi
grep -Fq '[planned] ./ns3 build star-sim-backbone-trace' "$build_log"
if [[ -e "$scenario_config_root/build.log" ]]; then
  echo "build log leaked to the PCAP run root" >&2
  exit 1
fi

sweep_root="$TEST_ROOT/themis-sweep-results"
bash "$RUNNER" \
  --run-root "$sweep_root" \
  --binary-dir "$TEST_ROOT/bin" \
  --run-mode themis-sweep \
  --capacities sram32MB-dram8GB \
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
grep -Fq 'run_mode=themis-sweep' "$TEST_ROOT/themis-sweep.stdout.log"
grep -Fq 'themis_sweep_bms=pw-o8-i1,pw-o8-i0p5,pw-o8-i0p25,pw-o8-i0p125,pw-o4-i1,pw-o4-i0p5,pw-o4-i0p25,pw-o4-i0p125,pw-o2-i1,pw-o2-i0p5,pw-o2-i0p25,pw-o2-i0p125,themis' \
  "$TEST_ROOT/themis-sweep.stdout.log"
grep -Fq 'themis_sweep_groups=fixed-out-o8,fixed-out-o4,fixed-out-o2' \
  "$TEST_ROOT/themis-sweep.stdout.log"
sweep_log=$(find "$sweep_root" -type f -path '*/themis-sweep/pipeline.log' -print -quit)
if [[ -z "$sweep_log" || ! -s "$sweep_log" ]]; then
  echo "missing Themis sweep PCAP pipeline log" >&2
  exit 1
fi
grep -Fq 'bms=pw-o8-i1,pw-o8-i0p5,pw-o8-i0p25,pw-o8-i0p125,pw-o4-i1,pw-o4-i0p5,pw-o4-i0p25,pw-o4-i0p125,pw-o2-i1,pw-o2-i0p5,pw-o2-i0p25,pw-o2-i0p125,themis' \
  "$sweep_log"
grep -Eq -- '--run-group +themis-sweep' "$sweep_log"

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
