# Defects & unmet criteria register

Records acceptance criteria and gates that could **not** be demonstrated, per the
feature-implementation discipline: an unmet AC is written here or escalated —
never declared passed.

## DEF-001 — AC-11 (CI on both targets, no-network gate) unmet for FEAT-001
- **Criterion:** AC-11 — "The build and tests succeed on Ubuntu LTS and Windows
  runners with no network access and no Microsoft/Outlook dependency"
  (FR-IF-SW-001, NFR-COMP-002). AC-12's `cargo-llvm-cov` gate is defined as a
  *CI* gate.
- **Status:** Unmet — not failed by the code, but undemonstrable: **no CI
  runners exist in the repository** (no CI configuration of any kind). This is
  design §8 open item 1, already flagged before implementation began.
- **Local substitutes actually demonstrated (2026-12-16, Linux):** `cargo test`
  all suites green; `cargo clippy --all-targets` clean; `cargo llvm-cov`
  coverage on the open/structure modules 89.8 % regions / 93.0 % lines (≥ 80 %);
  `ctest` 3/3 green (token rendering + E2E journey); C ABI contract 30/30.
- **Disposition:** deferred to infrastructure ownership (pipeline/CI setup and
  acceptance verification). When runners exist, AC-11/AC-12-CI must be run
  before FEAT-001 can be declared acceptance-done.
- **Owner:** project infrastructure, not feature-implementation.
