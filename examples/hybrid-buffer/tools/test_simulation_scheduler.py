"""Exercise the shared scheduler through its Bash interface."""

import contextlib
import os
import signal
import subprocess
import tempfile
import time
import unittest
from pathlib import Path


SCHEDULER = Path(__file__).resolve().with_name("simulation_scheduler.sh")


class SimulationSchedulerTest(unittest.TestCase):
    def setUp(self):
        temporary = tempfile.TemporaryDirectory(prefix="scheduler test ")
        self.addCleanup(temporary.cleanup)
        self.root = Path(temporary.name)

    def command(self, body, parallel=2):
        script = self.root / "run batch.sh"
        script.write_text(
            'set -euo pipefail\nsource "$1"\nenumerate_cases() {\n'
            + body
            + '\n}\nrun_simulation_batch "$2" enumerate_cases\n'
        )
        return ["bash", str(script), str(SCHEDULER), str(parallel)]

    def batch(self, body, parallel=2):
        return subprocess.run(
            self.command(body, parallel), cwd=self.root, capture_output=True, text=True, timeout=20
        )

    def test_refill_while_first_case_is_running_and_merge_complete_logs(self):
        # With two slots, the third job must start after the second finishes
        # and before the first finishes. Waiting in batches would deadlock.
        (self.root / "worker.sh").write_text(
            r"""
            set -eu
            wait_for() {
                for ((i=0; i<500; ++i)); do
                    [[ -e "$1" ]] && return 0
                    sleep 0.01
                done
                exit 1
            }
            echo "begin $1"
            touch "$1.started"
            case "$1" in
                slow)   wait_for refill.started ;;
                fast)   wait_for slow.started ;;
                refill) test -e fast.done; wait_for slow.done ;;
                last)   test -e slow.done ;;
            esac
            touch "$1.done"
            echo "end $1"
            """
        )
        result = self.batch(
            """
            for name in slow fast refill last; do
                queue_simulation "$name" "$name.log" pipeline.log bash worker.sh "$name"
            done
            """
        )
        self.assertEqual(result.returncode, 0, result.stderr)
        pipeline = (self.root / "pipeline.log").read_text()
        for name in ("slow", "fast", "refill", "last"):
            block = f"begin {name}\nend {name}\n"
            self.assertIn(block, (self.root / f"{name}.log").read_text())
            self.assertEqual(pipeline.count(block), 1)

    def test_failure_is_reported_and_later_argv_is_preserved(self):
        result = self.batch(
            r"""
            queue_simulation missing "missing log" "" ./missing-executable
            queue_simulation broken "bad log" "" bash -c 'echo failure >&2; exit 17'
            queue_simulation next "good log" "" printf '<%s>\n' 'a b' '' '$(touch unexpected)'
            """,
            parallel=1,
        )
        self.assertNotEqual(result.returncode, 0)
        self.assertIn("missing", result.stderr)
        self.assertIn("missing-executable", (self.root / "missing log").read_text())
        self.assertIn("broken", result.stderr)
        self.assertIn("failure", (self.root / "bad log").read_text())
        self.assertIn("<a b>\n<>\n<$(touch unexpected)>", (self.root / "good log").read_text())
        self.assertFalse((self.root / "unexpected").exists())

    def test_enumerator_failure_reaches_caller(self):
        result = self.batch(
            """
            queue_simulation partial partial.log "" touch unexpected
            return 23
            """
        )
        self.assertNotEqual(result.returncode, 0)
        self.assertFalse((self.root / "unexpected").exists())

    def wait_for_file(self, path, timeout=5):
        deadline = time.monotonic() + timeout
        while not path.exists() and time.monotonic() < deadline:
            time.sleep(0.01)
        self.assertTrue(path.exists(), f"missing {path.name}")

    def test_terminate_wrapper_stops_descendants(self):
        self.check_wrapper_shutdown(signal.SIGTERM)

    def test_interrupt_wrapper_stops_descendants(self):
        self.check_wrapper_shutdown(signal.SIGINT)

    def check_wrapper_shutdown(self, signum):
        # A shell between the scheduler and the simulated binary exercises
        # process-group cleanup, including a worker blocked waiting on its child.
        (self.root / "child.sh").write_text(
            """
            trap 'touch stopped; exit 0' TERM
            echo "$BASHPID" > child.tmp && mv child.tmp child.pid
            for ((i=0; i<300; ++i)); do sleep 0.1; done
            """
        )
        command = self.command(
            """
            queue_simulation hold hold.log "" bash -c 'bash child.sh; :'
            queue_simulation pending pending.log "" touch unexpected
            """,
            parallel=1,
        )
        process = subprocess.Popen(
            command,
            cwd=self.root,
            start_new_session=True,
            stdout=subprocess.DEVNULL,
            stderr=subprocess.DEVNULL,
        )
        pid_file = self.root / "child.pid"
        try:
            self.wait_for_file(pid_file)
            process.send_signal(signum)
            self.assertEqual(process.wait(timeout=10), 128 + signum)
            self.wait_for_file(self.root / "stopped")
            self.assertFalse((self.root / "unexpected").exists())
        finally:
            if pid_file.exists() and not (self.root / "stopped").exists():
                with contextlib.suppress(ProcessLookupError):
                    os.kill(int(pid_file.read_text()), signal.SIGKILL)
            with contextlib.suppress(ProcessLookupError):
                os.killpg(process.pid, signal.SIGKILL)
            process.wait(timeout=5)


if __name__ == "__main__":
    unittest.main()
