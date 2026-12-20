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
## DEF-002 — AC-03's "fd count" sub-claim not measured for FEAT-003
- **Criterion:** AC-03 (FR-FILE-009) — "`pst_index_cancel` → `progress.aborted == 1` within
  one poll cadence; `progress.mails_indexed` frozen afterwards; the worker thread has exited
  (file handle released — **demonstrated by worker exit + fd count**); partial rows queryable."
- **Status:** Partially unmet. Worker exit (join in `open::close`, `src/open/mod.rs:253-277`),
  frozen counters and queryable partial rows are demonstrated — `abort_between_chunks_freezes_progress_and_keeps_committed_rows`,
  `cancelling_through_the_handle_freezes_progress_at_the_store_state`, and the E2E abort journey
  (`abortButtonFreezesStripAndWarns`, and eighteen abort traces taken at HEAD on 2026-12-20, where `aborted=1` first appears on a later observer tick after the press (press-to-observe delta 199-300 ms; 6 of the 18 land within one 250 ms poll interval) with 93 200-118 100 of the 200 000 estimate committed at the abort tick). The **fd count**
  half is not: no test anywhere counts descriptors, and `open_read_only`'s exclusive lock is a probe
  released immediately (`src/open/read.rs:48`), so `HandleState._file`'s drop at close is proven only
  indirectly, by the reopen path succeeding after close.
- **Disposition:** the wording in §6 stays as designed; acceptance verification should either add an
  fd-count assertion (unix-gated, like the existing `#[cfg(unix)]` lock probes in `src/open/read.rs`)
  or restate the criterion as "handle released".
- **Owner:** acceptance verification (the test artifact, not the implementation).

## DEF-003 — intermittent `index_worker` failure under load, root cause unisolated (FEAT-003)
- **Criterion:** NFR-MNT-001 (test reliability) and the T8 done-when "all suites re-run green".
- **Status:** One failure in 30 stress runs of `cargo test --test index_worker` with a competing
  CPU load: `abort_between_chunks_freezes_progress_and_keeps_committed_rows` panicked at
  `tests/index_worker.rs:230` with `ProgressSnapshot { mails_indexed: 0, mail_estimate: 250,
  done: false, aborted: false, failed: true }` — the worker reported a store failure before the
  first chunk committed. Not reproduced in 25 targeted runs, 20 runs with `--test-threads=1`,
  8 full-suite runs, 10 stressed runs taken on 2026-12-19 while FEAT-003 was being closed, and 10 more on
  2026-12-20 at HEAD (0 failures in all of them), or any of the snapshots recorded in FEAT-003 tasks.md
  (all 70 passed / 0 failed). Total non-reproducing attempts: 73.
  The worker swallows the store error into the `failed` flag (`src/index/worker.rs`), so the current
  suite cannot name the error.
- **Disposition:** recorded, not hidden. No assertion was weakened or skipped. Characterising it
  requires CI runners (DEF-001); a bounded three-attempt investigation on the local machine did not
  reproduce it.
- **Owner:** acceptance verification / project infrastructure.

## DEF-004 — design.md §5 rule 2's focus ring is not realised for „Abbrechen" (FEAT-003)
- **Criterion:** design.md §5 rule 2 — "every focusable element has a visible 2 px
  `--color-focus` ring with offset". The `#index-cancel` button introduced by FEAT-003 T6 is
  focusable but shows no focus indication.
- **Measured (2026-12-20, HEAD, offscreen, light theme):** the generated sheet from
  `theme.cpp::buildQss` contains **no `:focus` rule anywhere**; `focusPolicy` is Qt's
  `StrongFocus` (11). Driving `setFocus()` on the button inside the real `ShellWindow`
  (probe linked against `target/release/libpstcore.a`) changed **0 of the window's pixels** (the button measures 61 x 44 px),
  while focusing and selecting the first tree node changed 9 299 pixels — the tree ring is
  painted by `shell/src/folder_tree_delegate.cpp:66`, the button has no equivalent.
  `test_token_rendering.cpp:154-158` records that `--color-focus` deliberately does not appear
  in the QSS (QSS cannot express a ring), so the ring must be painted; nothing paints it here.
- **Status:** Unmet, recorded not fixed. Restoring the ring needs a painted focus state for the
  control (the delegate pattern already in the tree), which is a component the design has not
  specified for this button — design.md §9 gap 3 explicitly defers the QSS mapping to a
  per-component design pass. Implementation should not invent that component.
- **Owner:** design system / detailed-design (component spec), then implementation; acceptance
  verification can re-check it once a focus state is specified.
