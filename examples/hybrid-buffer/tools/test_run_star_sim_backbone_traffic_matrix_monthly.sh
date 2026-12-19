#!/usr/bin/env bash

set -euo pipefail

SCRIPT_DIR=$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)
REPO_ROOT=$(cd "$SCRIPT_DIR/../../.." && pwd)
RUNNER="$REPO_ROOT/run-star-sim-backbone-traffic-matrix-monthly.sh"
TEST_ROOT=$(mktemp -d "${TMPDIR:-/tmp}/traffic-matrix-monthly-shell-test.XXXXXX")
trap 'rm -rf "$TEST_ROOT"' EXIT

bash -n "$RUNNER"

help_output=$(bash "$RUNNER" --help)
grep -Fq -- '--start-month YYYY-MM' <<< "$help_output"
grep -Fq -- '--end-month YYYY-MM' <<< "$help_output"
grep -Fq -- '--aggregate-epoch-count N' <<< "$help_output"
grep -Fq -- '--enable-baseline' <<< "$help_output"
grep -Fq -- '--enable-ablation' <<< "$help_output"
grep -Fq -- '--enable-themis-varients' <<< "$help_output"
grep -Fq -- '--baseline-bm' <<< "$help_output"
grep -Fq -- '--ablation-bm' <<< "$help_output"
grep -Fq -- '--themis-varients-bm' <<< "$help_output"
grep -Fq -- '--topology-yaml FILE' <<< "$help_output"
grep -Fq -- '--enable-baseline-plot' <<< "$help_output"
grep -Fq -- '--enable-ablation-plot' <<< "$help_output"
grep -Fq -- '--enable-themis-varients-plot' <<< "$help_output"
grep -Fq -- '--enable-traffic-analysis-plot' <<< "$help_output"
grep -Fq -- '--plot-parallel N' <<< "$help_output"
grep -Fq -- '--dry-run' <<< "$help_output"
for removed_option in \
  --run-mode --comparison-bm --auto-summary --auto-heatmap --auto-flow-size-cdf \
  --ablation-groups --ablation-stacked-area --themis-fixed-out-o8-cases \
  --themis-fixed-out-o4-cases --themis-fixed-out-o2-cases --themis-include-legacy \
  --brain-topology-yaml; do
  if grep -Fq -- "$removed_option" <<< "$help_output"; then
    echo "removed monthly option is still documented: $removed_option" >&2
    exit 1
  fi
done

default_output="$TEST_ROOT/default-dry-run.log"
bash "$RUNNER" --dry-run > "$default_output"
[[ "$(grep -c 'status=dry-run index=' "$default_output")" -eq 10 ]]
expected_months=(
  2012-04 2012-05 2012-06 2012-07 2012-08
  2012-09 2012-10 2012-11 2012-12 2013-01
)
for index in "${!expected_months[@]}"; do
  grep -Fq "month=${expected_months[$index]} status=dry-run index=$((index + 1))/10" \
    "$default_output"
done
grep -Fq -- '--baseline-bm bbm\ dt\ occamy\ pushout\ themis\ themis-sbm-o4-i0p125' "$default_output"
expected_ablation='--ablation-bm dt\ dt-spill\ dt-bandwidth-aware\ dt-proactive'
expected_ablation+='\ bbm\ bbm-reactive\ bbm-pushout\ bbm-bandwidth-agnostic'
grep -Fq -- "$expected_ablation" "$default_output"
grep -Fq -- '--themis-varients-bm themis\ themis-sbm-o16-i1' "$default_output"
grep -Fq -- '--loads 20\ 30\ 40\ 50\ 60\ 70\ 80\ 90' "$default_output"
grep -Fq -- '--enable-baseline --enable-ablation' "$default_output"
if grep -Fq -- '--enable-themis-varients' "$default_output"; then
  echo "Themis variant simulation should be opt-in in the monthly default" >&2
  exit 1
fi
grep -Fq -- '--topology-yaml ' "$default_output"
grep -Fq -- '--port-rate-gbps 50 --port-count 128' "$default_output"
grep -Fq -- '--matrix-mode group_weighted --group-hash-mode direct-no-source-prefix' \
  "$default_output"
grep -Fq -- '--flow-start-mode random --flow-start-mean-us 20' "$default_output"
grep -Fq -- '--epoch-duration-us 400' "$default_output"
grep -Fq -- '--aggregate-epochs --aggregate-epoch-count 720' "$default_output"
grep -Fq -- '--epoch-sample-count 1 --rng-seed 1 --rng-run 1' "$default_output"
grep -Fq -- '--parallel 24 --matrix-prepare-parallel 64 --summary-parallel 64 --plot-parallel 64' \
  "$default_output"
grep -Fq -- '--enable-baseline-plot --enable-ablation-plot' "$default_output"
grep -Fq -- '--enable-traffic-analysis-plot' "$default_output"
for removed_option in \
  --run-mode --comparison-bm --auto-summary --auto-heatmap --auto-flow-size-cdf \
  --ablation-groups --ablation-stacked-area --themis-fixed-out-o8-cases \
  --themis-fixed-out-o4-cases --themis-fixed-out-o2-cases --themis-include-legacy \
  --brain-topology-yaml; do
  if grep -Fq -- "$removed_option" "$default_output"; then
    echo "removed option leaked into monthly child command: $removed_option" >&2
    exit 1
  fi
done
grep -Fq -- '--epoch-xml' "$default_output"
grep -Fq 'demandMatrix_1min_20120401-0000_brain.xml' "$default_output"
grep -Fq 'demandMatrix_1min_20130101-0000_brain.xml' "$default_output"

invalid_stderr="$TEST_ROOT/invalid.stderr.log"
if bash "$RUNNER" --start-month 2012-13 --dry-run >/dev/null 2>"$invalid_stderr"; then
  echo "expected an invalid month to fail" >&2
  exit 1
fi
grep -Fq -- '--start-month must use YYYY-MM' "$invalid_stderr"

if bash "$RUNNER" --start-month 2013-01 --end-month 2012-12 --dry-run \
    >/dev/null 2>"$invalid_stderr"; then
  echo "expected a reversed month range to fail" >&2
  exit 1
fi
grep -Fq -- '--start-month must not be later than --end-month' "$invalid_stderr"

fake_repo="$TEST_ROOT/fake-repo"
fake_input="$fake_repo/examples/hybrid-buffer/sndlib/directed-brain-1hour-over-375day"
fake_log="$TEST_ROOT/fake-runner.log"
fake_lock="$TEST_ROOT/fake-runner.lock"
mkdir -p "$fake_input" "$fake_repo/examples/hybrid-buffer/tools"
cp "$SCRIPT_DIR/simulation_scheduler.sh" "$fake_repo/examples/hybrid-buffer/tools/"
cp "$RUNNER" "$fake_repo/run-star-sim-backbone-traffic-matrix-monthly.sh"

touch "$fake_input/demandMatrix_1min_20120401-0000_brain.xml"
touch "$fake_input/demandMatrix_1min_20120501-0000_brain.xml"
touch "$fake_input/demandMatrix_1min_20120601-0000_brain.xml"

cat > "$fake_repo/run-star-sim-backbone-traffic-matrix.sh" <<'EOF'
#!/usr/bin/env bash
set -euo pipefail
if ! mkdir "$FAKE_LOCK"; then
  echo "monthly invocations overlapped" >&2
  exit 1
fi
trap 'rmdir "$FAKE_LOCK"' EXIT
printf 'BEGIN\n' >> "$FAKE_LOG"
printf '%s\n' "$@" >> "$FAKE_LOG"
printf 'END\n' >> "$FAKE_LOG"
if [[ -n "${FAIL_MONTH:-}" ]] && printf '%s\n' "$@" | grep -q "$FAIL_MONTH"; then
  exit 9
fi
sleep 0.02
EOF
chmod +x "$fake_repo/run-star-sim-backbone-traffic-matrix.sh"

success_stdout="$TEST_ROOT/child-success.stdout.log"
FAKE_LOG="$fake_log" FAKE_LOCK="$fake_lock" \
  bash "$fake_repo/run-star-sim-backbone-traffic-matrix-monthly.sh" \
    --start-month 2012-04 \
    --end-month 2012-06 \
    --loads "25 75" \
    --enable-themis-varients \
    --enable-themis-varients-plot \
    --enable-traffic-analysis-plot \
    --topology-yaml "$fake_repo/topology.yaml" \
    --parallel 3 \
    --matrix-prepare-parallel 4 \
    --summary-parallel 5 \
    --plot-parallel 6 \
    >"$success_stdout"

[[ "$(grep -c '^BEGIN$' "$fake_log")" -eq 3 ]]
[[ "$(grep -c '^END$' "$fake_log")" -eq 3 ]]
[[ "$(grep -c '^25 75$' "$fake_log")" -eq 3 ]]
[[ "$(grep -c '^3$' "$fake_log")" -eq 3 ]]
[[ "$(grep -c '^4$' "$fake_log")" -eq 3 ]]
[[ "$(grep -c '^5$' "$fake_log")" -eq 3 ]]
[[ "$(grep -c '^6$' "$fake_log")" -eq 3 ]]
[[ "$(grep -c '^--enable-baseline$' "$fake_log")" -eq 3 ]]
[[ "$(grep -c '^--enable-ablation$' "$fake_log")" -eq 3 ]]
[[ "$(grep -c '^--enable-themis-varients$' "$fake_log")" -eq 3 ]]
[[ "$(grep -c '^--enable-baseline-plot$' "$fake_log")" -eq 3 ]]
[[ "$(grep -c '^--enable-ablation-plot$' "$fake_log")" -eq 3 ]]
[[ "$(grep -c '^--enable-themis-varients-plot$' "$fake_log")" -eq 3 ]]
[[ "$(grep -c '^--enable-traffic-analysis-plot$' "$fake_log")" -eq 3 ]]
mapfile -t invoked_xmls < <(grep 'demandMatrix_1min_.*_brain.xml$' "$fake_log")
[[ "${#invoked_xmls[@]}" -eq 3 ]]
[[ "${invoked_xmls[0]}" == *20120401-0000_brain.xml ]]
[[ "${invoked_xmls[1]}" == *20120501-0000_brain.xml ]]
[[ "${invoked_xmls[2]}" == *20120601-0000_brain.xml ]]
grep -Fq 'month=2012-04 status=done index=1/3' "$success_stdout"
grep -Fq 'month=2012-05 status=done index=2/3' "$success_stdout"
grep -Fq 'month=2012-06 status=done index=3/3' "$success_stdout"
grep -Fq 'status=complete months=3 succeeded=3 failed=0' "$success_stdout"

: > "$fake_log"
failure_stdout="$TEST_ROOT/child-failure.stdout.log"
failure_stderr="$TEST_ROOT/child-failure.stderr.log"
if FAKE_LOG="$fake_log" FAKE_LOCK="$fake_lock" FAIL_MONTH="201205" \
    bash "$fake_repo/run-star-sim-backbone-traffic-matrix-monthly.sh" \
      --start-month 2012-04 \
      --end-month 2012-06 \
      >"$failure_stdout" 2>"$failure_stderr"; then
  echo "expected a completed batch containing a failed month to return non-zero" >&2
  exit 1
fi
[[ "$(grep -c '^BEGIN$' "$fake_log")" -eq 3 ]]
grep -Fq 'month=2012-05 status=fail index=2/3' "$failure_stderr"
grep -Fq 'month=2012-06 status=done index=3/3' "$failure_stdout"
grep -Fq 'status=complete months=3 succeeded=2 failed=1' "$failure_stdout"

printf 'traffic-matrix monthly wrapper smoke test passed\n'
