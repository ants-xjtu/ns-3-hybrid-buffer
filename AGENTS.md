# Repository Guidelines

## Project Structure & Module Organization
Core simulator code lives under `src/`, organized by ns-3 module; module tests usually sit beside code in `src/<module>/test/`. Top-level examples are in `examples/`, while this fork's hybrid-buffer scenarios are under `examples/hybrid-buffer/`. Use `scratch/` for local one-off simulations that should not become maintained examples. Helper scripts for plotting, stats splitting, style checks, and CI utilities live in `scripts/` and `utils/`. Configuration inputs such as `switch_HBM_config*.yaml` are stored at the repository root.

## Build, Test, and Development Commands
Use the `./ns3` wrapper from the repository root.

- `./ns3 configure --enable-examples --enable-tests`: configure a debug build with runnable examples and tests.
- `./ns3 build` or `./ns3`: compile targets into `build/`.
- `./ns3 run "star-sim-test-01 --bm=DT-EVICT"`: run a hybrid-buffer scenario directly.
- `python3 test.py`: run the Python test driver for the enabled ns-3 test suites.
- `./run-and-plot.sh -t star-sim-test-01 -b star-sim-test --bm DT-EVICT`: execute one custom experiment and generate CSV/PNG outputs.
- `./run-basic.sh`: batch-run the predefined hybrid-buffer experiment matrix.

## Coding Style & Naming Conventions
Follow `.editorconfig` and `.clang-format`. Use 4 spaces for Python and C++ (`*.py`, `*.cc`, `*.h`), 2 spaces for CMake and YAML, LF line endings, UTF-8, and no trailing whitespace. The C++ formatter targets C++17 with a 100-column limit and left-aligned pointers. Prefer ns-3 naming patterns already present in the tree: classes in `PascalCase`, methods in `camelCase`, files in lowercase with hyphens, and tests named `*-test-suite.cc`. Run `python3 utils/check-style-clang-format.py <path>` before submitting C++ changes.

## Testing Guidelines
Keep tests close to the module they validate. Add or extend `src/<module>/test/*` for C++ behavior changes, and use `utils/tests/` for infrastructure or CI-facing Python checks. Before opening a PR, run `./ns3 configure --enable-tests --enable-examples`, `./ns3 build`, and `python3 test.py`. For hybrid-buffer work, also run the affected scenario with `./ns3 run` or `./run-and-plot.sh` and note the exact command used.

## Commit & Pull Request Guidelines
`CONTRIBUTING.md` asks for imperative, present-tense commit subjects, 72 characters or fewer, ideally with an issue prefix such as `[#123] Fix queue spill accounting`. Recent local history also uses short emoji-prefixed subjects; keep that only if it matches your branch conventions. PRs should state the affected module or scenario, summarize behavior changes, list validation commands, and link related issues. Include plots or screenshots when output figures change.
