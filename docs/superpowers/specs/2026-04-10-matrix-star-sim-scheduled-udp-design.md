# Matrix Star Sim Scheduled UDP Design

## Goal

Replace the current "one UDP app per non-zero matrix epoch entry" behavior with "one UDP app per `(src,dst)` pair" so `germany50` matrix experiments complete in reasonable time without changing the external experiment interface.

## Current Problem

`examples/hybrid-buffer/applications/traffic-matrix-app-helper.cc` expands every non-zero `(epoch, src, dst)` entry into a separate `AddFlow()`. For `germany50 load-0.3` that creates about 124k UDP flows/apps, which makes ns-3 spend most of its time on application/event management before useful trace data appears.

## Selected Design

Introduce a matrix-specific UDP application that owns one socket and one schedule per `(src,dst)` pair.

- Each application stores a list of rate intervals derived from the matrix epochs.
- The application sends fixed-size UDP packets only while the current interval has a positive rate.
- Interval boundaries are scheduled explicitly; packet send events are cancelled and re-armed when the rate changes.
- `MatrixStarSimHelper` keeps its public interface and still loads the same matrix files.
- Existing experiment commands and output layout stay unchanged.

## Boundaries

- Do not change matrix file format.
- Do not change `star-sim-test-03-matrix.cc` CLI flags.
- Keep normal star-sim UDP behavior unchanged for non-matrix tests.
- Optimize matrix traffic installation only.

## Verification

- Add a focused self-test that proves matrix traffic is aggregated by `(src,dst)` instead of per non-zero epoch entry.
- Build and run the matrix backbone smoke test.
- Re-run a small matrix example and confirm trace files contain data after completion.
