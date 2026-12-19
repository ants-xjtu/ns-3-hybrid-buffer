# Bash adapter for simulation_scheduler.py. Enumerators write only queue_simulation
# records to stdout. NUL delimiters preserve the original argv without shell parsing.
DEFAULT_SIMULATION_PARALLEL=24

normalize_simulation_parallelism() {
  if [[ ! "$1" =~ ^0*([1-9][0-9]*)$ ]]; then
    echo "--parallel / --max-parallel must be a positive integer" >&2
    return 1
  fi
  local value="${BASH_REMATCH[1]}"
  if (( ${#value} > 10 )) || (( value > 2147483647 )); then
    echo "--parallel / --max-parallel must not exceed 2147483647" >&2
    return 1
  fi
  printf '%s\n' "$value"
}

queue_simulation() {
  local label="$1" log="$2" pipeline_log="$3"
  shift 3
  printf '%s\0' "$#" "$label" "$log" "$pipeline_log" "$@"
}

# Defer writing the case configuration until a slot is available. A cancelled
# or invalid plan must leave outputs from earlier runs of pending cases intact.
queue_simulation_with_config() {
  local label="$1" log="$2" config_path="$3" config="$4"
  shift 4
  queue_simulation "$label" "$log" "" bash -c '
    printf "%s\n" "$2" > "$1" || exit 1
    shift 2
    exec "$@"
  ' simulation "$config_path" "$config" "$@"
}

# Bash defers traps during a foreground command. Waiting explicitly lets a signal
# sent to the wrapper reach Python and its simulation process groups immediately.
run_simulation_driver() {
  local driver_pid status=0
  "$@" <&0 &
  driver_pid=$!
  trap 'kill -TERM "$driver_pid" 2>/dev/null || true; wait "$driver_pid" || true; exit 130' INT
  trap 'kill -TERM "$driver_pid" 2>/dev/null || true; wait "$driver_pid" || true; exit 143' TERM
  wait "$driver_pid" || status=$?
  trap - INT TERM
  return "$status"
}

run_simulation_batch() {
  local parallel="$1"
  shift
  local scheduler_dir
  scheduler_dir=$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd) || return 1
  # An explicit end record distinguishes a complete plan from a failed enumerator.
  run_simulation_driver python3 "$scheduler_dir/simulation_scheduler.py" --parallel "$parallel" \
    < <( "$@" && printf '0\0' )
}
