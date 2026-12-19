"""Bounded scheduling of independent ns-3 simulations for hybrid-buffer runners.

Python callers pass Simulation objects to run_batch. Bash callers use the
adapter in simulation_scheduler.sh to queue argv arrays. Each slot runs one
case in a separate process group, including any case-specific setup or checks.
"""

import argparse
import os
import shutil
import signal
import subprocess
import sys
import time
from collections.abc import Callable, Iterable, Sequence
from concurrent.futures import FIRST_COMPLETED, Future, ThreadPoolExecutor, wait
from dataclasses import dataclass
from pathlib import Path


@dataclass
class Simulation:
    label: str
    argv: Sequence[str]
    log: Path
    pipeline_log: Path | None = None
    cwd: Path | None = None
    log_header: str = ""
    on_success: Callable[[], None] | None = None


def _start(task: Simulation) -> subprocess.Popen:
    task.log.parent.mkdir(parents=True, exist_ok=True)
    if task.pipeline_log is None:
        print(f"[run] {task.label}", flush=True)
    else:
        with task.pipeline_log.open("a", encoding="utf-8") as pipeline:
            pipeline.write(f"[run] case={task.label} log={task.log}\n")
    with task.log.open("w", encoding="utf-8") as log:
        log.write(task.log_header)
        log.flush()
        return subprocess.Popen(
            task.argv,
            cwd=task.cwd,
            stdin=subprocess.DEVNULL,
            stdout=log,
            stderr=subprocess.STDOUT,
            start_new_session=True,
        )


def _completion_error(task: Simulation, status: int) -> str | None:
    if status:
        return f"returncode={status}"
    if task.on_success is not None:
        try:
            task.on_success()
        except Exception as exc:
            return f"completion failed: {exc}"
    return None


def _report(task: Simulation, error: str | None) -> bool:
    if error:
        print(f"[failed] {task.label} {error} log={task.log}", file=sys.stderr, flush=True)
        try:
            with task.log.open("a", encoding="utf-8") as log:
                log.write(f"\n[failed]\n{error}\n")
        except OSError as exc:
            print(f"Cannot write {task.log}: {exc}", file=sys.stderr, flush=True)
    elif task.pipeline_log is None:
        print(f"[done] {task.label}", flush=True)
    if task.pipeline_log is not None:
        # Only the scheduler writes the merged log, once per completed case.
        try:
            with task.pipeline_log.open("ab") as pipeline:
                if task.log.is_file():
                    with task.log.open("rb") as log:
                        shutil.copyfileobj(log, pipeline)
                status = "fail" if error else "done"
                pipeline.write(f"[{status}] case={task.label} log={task.log}\n".encode())
        except OSError as exc:
            print(f"[failed] {task.label} cannot merge {task.log}: {exc}", file=sys.stderr)
            return False
    return error is None


def _stop_running(processes: Iterable[subprocess.Popen]) -> None:
    # A shell worker may exit while its ns-3 child is still shutting down.
    groups = {process.pid for process in processes}

    def send(sig):
        for group in groups.copy():
            try:
                os.killpg(group, sig)
            except ProcessLookupError:
                groups.remove(group)

    send(signal.SIGTERM)
    deadline = time.monotonic() + 2
    while groups and time.monotonic() < deadline:
        time.sleep(0.05)
        send(0)
    send(signal.SIGKILL)


def run_batch(tasks: Iterable[Simulation], parallel: int) -> list[Simulation]:
    """Run on the main thread, filling free slots in order and returning all failures."""
    if parallel < 1:
        raise ValueError("parallel must be a positive integer")

    interrupted = 0

    def request_stop(signum, _frame):
        nonlocal interrupted
        interrupted = signum

    failures: list[Simulation] = []
    pending: dict[Future, tuple[Simulation, subprocess.Popen]] = {}
    iterator = iter(tasks)
    previous = {sig: signal.signal(sig, request_stop) for sig in (signal.SIGINT, signal.SIGTERM)}
    try:
        with ThreadPoolExecutor(max_workers=parallel) as pool:
            try:
                while not interrupted:
                    while len(pending) < parallel and not interrupted:
                        task = next(iterator, None)
                        if task is None or interrupted:
                            break
                        try:
                            process = _start(task)
                        except OSError as exc:
                            failures.append(task)
                            _report(task, str(exc))
                            continue
                        # Only waiting runs in threads. The main thread owns every
                        # process group, completion callback and merged log write.
                        try:
                            future = pool.submit(process.wait)
                        except RuntimeError:
                            _stop_running([process])
                            process.wait()
                            raise
                        pending[future] = (task, process)

                    if not pending:
                        break
                    done, _ = wait(pending, timeout=0.2, return_when=FIRST_COMPLETED)
                    for future in done:
                        task, _ = pending.pop(future)
                        error = _completion_error(task, future.result())
                        if not _report(task, error):
                            failures.append(task)
            finally:
                if pending:
                    _stop_running(process for _, process in pending.values())
    finally:
        for sig, handler in previous.items():
            signal.signal(sig, handler)
    if interrupted:
        raise SystemExit(128 + interrupted)
    return failures


def _read_plan(data: bytes) -> list[Simulation]:
    """Read the argument-count-prefixed records written by queue_simulation."""
    fields = iter(os.fsdecode(data).split("\0"))
    tasks = []
    try:
        while True:
            count = int(next(fields))
            if count == 0 and list(fields) == [""]:
                return tasks
            if count < 1:
                break
            label, log, pipeline = next(fields), next(fields), next(fields)
            argv = [next(fields) for _ in range(count)]
            tasks.append(Simulation(label, argv, Path(log), Path(pipeline) if pipeline else None))
    except (StopIteration, ValueError):
        pass
    raise ValueError("invalid or incomplete simulation plan (check case enumeration)")


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--parallel", "--max-parallel", type=int, required=True)
    args = parser.parse_args()
    try:
        tasks = _read_plan(sys.stdin.buffer.read())
        failures = run_batch(tasks, args.parallel)
    except ValueError as exc:
        parser.error(str(exc))
    if failures:
        print(f"{len(failures)} of {len(tasks)} simulations failed", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
