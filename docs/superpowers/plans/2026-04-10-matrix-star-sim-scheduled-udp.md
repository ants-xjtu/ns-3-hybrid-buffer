# Matrix Star Sim Scheduled UDP Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Replace per-epoch matrix UDP flow expansion with per-pair scheduled UDP applications so large matrix runs complete and still generate normal traces.

**Architecture:** Add a matrix-only UDP application that schedules packet sends from a list of rate intervals. Convert the matrix installer from "append one `FlowInfo` per non-zero epoch" to "group intervals per `(src,dst)` and install one application per pair". Keep existing helper and CLI surfaces stable.

**Tech Stack:** ns-3 C++, existing hybrid-buffer helpers, UDP sockets, current example-based smoke tests

---

### Task 1: Add failing aggregation test

**Files:**
- Modify: `examples/hybrid-buffer/backbone-tests/hybrid-buffer-test-backbone-matrix-udp.cc`

- [ ] Add a self-test mode that builds a tiny in-memory scenario, runs the matrix traffic planner, and asserts the result count is per `(src,dst)` pair rather than per non-zero epoch entry.
- [ ] Build and run the test first to watch it fail against the current per-epoch expansion.

### Task 2: Add scheduled matrix UDP application

**Files:**
- Create: `examples/hybrid-buffer/applications/matrix-udp-application.h`
- Create: `examples/hybrid-buffer/applications/matrix-udp-application.cc`

- [ ] Implement a UDP application that owns one socket, one packet size, and a vector of rate intervals.
- [ ] Schedule interval transitions and packet sends explicitly.
- [ ] Keep zero-rate intervals idle without creating extra applications.

### Task 3: Switch matrix installer to per-pair scheduling

**Files:**
- Modify: `examples/hybrid-buffer/applications/traffic-matrix-app-helper.h`
- Modify: `examples/hybrid-buffer/applications/traffic-matrix-app-helper.cc`
- Modify: `examples/hybrid-buffer/helper/matrix-star-sim-helper.cc`
- Modify: `examples/hybrid-buffer/backbone-tests/CMakeLists.txt`
- Modify: `examples/hybrid-buffer/star-sim-backbone-tests/CMakeLists.txt`

- [ ] Add a planner/helper that converts epochs into per-pair interval schedules.
- [ ] Keep the old `StarSimHelper` path for ordinary traffic untouched.
- [ ] Install one sink and one scheduled UDP application per active `(src,dst)` pair.

### Task 4: Verify end-to-end behavior

**Files:**
- Modify only if needed for test wiring discovered during verification.

- [ ] Run the new aggregation self-test.
- [ ] Build `star-sim-test-03-matrix`.
- [ ] Run a small matrix case and check that completion artifacts and trace CSVs are produced.
