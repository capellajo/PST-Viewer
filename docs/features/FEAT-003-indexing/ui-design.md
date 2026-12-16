# UI Design: FEAT-003 — Hintergrund-Indexierung mit Fortschritt, Abbruch und Dateiwechsel

> Feature from: docs/implementation-plan.md (§5, FEAT-003) · Pairs with: technical-design.md
> Screens: SCR-DESK-003 (primary), SCR-DESK-002 (gap closed) · Mode: per-feature · Status: Draft · Date: 2026-12-16

**Routing note (Phase 2):** all screens involved are already registered, strategy `code-native`. This pass closes two gaps that literally name FEAT-003: SCR-DESK-003's "determinate indexing progress bar (FR-FILE-002)" and SCR-DESK-002's "replacing an already-open PST (FR-FILE-007)". design.md §4 already prescribes the *shape* of the SCR-DESK-003 loading state ("indexing spinner is a determinate progress bar, not an indeterminate one") and §7 the rule ("show progress as a number and a bar; don't use an indeterminate spinner for a countable job") — this pass makes that prescriptive shape operational against the v3 contract. No screen introduces a new component kind.

**Anchor note (Phase 0):** no anchor pass has ever run. Conformance was re-run against design.md §4–§7 for the new states; corrections recorded in the manifest, no new escalations filed.

## SCR-DESK-003 — Browser-Ansicht

- **Strategy & source:** reuse — FEAT-001's spec stays the locator (`features/FEAT-001-pst-open/ui-design.md#scr-desk-003--browser-ansicht`); this pass fills the recorded loading gap and extends the partial state for *aborted* indexing.
- **Composition:** existing components only — inline state strip in the tree-region header (per technical-design §5), §4 folder tree, §4 status bar. The strip is the §4 banner pattern used as a non-dismissible state line: it never replaces the tree, never stacks, and carries no close affordance.
- **Contract bindings:** `pst_index_progress(handle, pst_progress*)` and `pst_index_cancel(handle)` — technical-design §3.3; `pst_folder_snapshot` → `FolderTreeModel::applySnapshot` (in-place patch, never a rebuild) — §3.3, §5; message rows `progressText` / `indexingDone` / `indexingAborted` / `indexingFailed` — §3.4; object names `index-progress` / `index-cancel`, hidden once `done || aborted || failed` — §5; 250 ms poll cadence — D-114; chunk boundary = cancel granularity — D-109/D-110.
- **Content & data mapping:**
  - Running (`done == 0`): determinate bar, fill = `mails_indexed / mail_estimate`, text = `progressText` verbatim (§3.4; strings are contract-owned, NFR-USE-002). Bar fill `--color-info` on a `--color-info-soft` track — §4 assigns info to "progress".
  - `mail_estimate == 0`: §3.4 pins the fallback string „Indexierung läuft"; the bar renders indeterminate (U-012).
  - Snapshot arrives: counts, `≈` provisional markers and „(unvollständig)" damage markers (U-006, U-009) are patched in place — markers already defined, no new mapping needed; a count never decreases (AC-02).
  - Terminal (`done || aborted || failed`): strip and „Abbrechen" disappear; the status bar (§4, 28 px) carries the terminal row verbatim: `indexingDone()` in `--color-success`, `indexingAborted()`/`indexingFailed()` in `--color-warning` (§4 assigns warning to "readable but incomplete" — an aborted or failed *index* is exactly that, while damage still uses the tree-region banner; two warning signals, never conflated: the banner names folders, the status row names the index).
  - „Abbrechen" is visible only while a live worker exists; one click → `pst_index_cancel` → hidden at the next poll (≤ 250 ms, D-114), status bar shows `indexingAborted()`; the tree stays browsable with the verified subset (D-113, "Partial ist normal").
- **States — loading (filled — determinate indexing):** determinate strip as mapped above; the tree is already rendered from the synchronous open-time index (D-108), so loading never blocks viewing (AC-01).
- **States — partial (extended — aborted index):** the abort produces a partial *index*, distinct from FEAT-002's partial *file*: no banner change, no node marker change — only the status bar terminal row and the vanished strip. The two partial signals coexist on one file without stacking (one status line, one banner).
- **States — default:** after a terminal state the status line persists until the file is closed or replaced (FEAT-001 cross-screen decision 4 pattern). A file whose worker never ran shows no progress line at all (§3.4: no regression to „noch nicht gestartet").
- **Responsive notes:** at compact widths (<1024 px) the strip spans the tree region's width; the count string truncates within §5's 30 % tolerance without hiding the bar. „Abbrechen" is 40 px visual with a 44 px hit area per the §4/§5 precedent already pinned for the compact folder selector. Reduced motion collapses `--motion-base` to 0 ms: the numeric text and bar value still update (§5 rule 5), only the decorative transition disappears.
- **Decisions:**
  - **U-012 — indeterminate bar only when `mail_estimate == 0`.** Driver: §7 forbids indeterminate spinners for *countable* jobs; an estimate of 0 means nothing is yet countable. §3.4 pins the fallback string, so the UI adds no new wording. Rejected: hiding the bar entirely (would leave the §4 loading state unnamed).
  - **U-013 — strip placement and tokens.** Driver: technical-design §5 places the bar in the tree-region header; design.md §4 reserves the bottom status bar for the *summary*. Tokens only, no new token: fill `--color-info` on `--color-info-soft` track; terminal status rows `--color-success` / `--color-warning` per §4's role table.
  - **U-014 — „Abbrechen" is a plain text button.** Driver: §9 gap 2 (no icon library); §5 rule 6 (no state signalled by appearance alone) is satisfied by the label itself. Label verbatim „Abbrechen" — FR-FILE-009 demands immediate effect, so no confirmation step and no second click semantics: one press cancels, the control disappears. Keyboard-reachable in toolbar/tab order.
  - **U-015 — „Indexierung" vs §4's „Indizierung".** Driver: §3.4 pins the shell strings as the contract's (messages-style, NFR-USE-002); design.md §4's list-region line „Indizierung läuft …" is a voice-variant candidate routed to detailed-design's amendment path — mirroring U-008, not a local fork. FR-BROW-004's "rows appear incrementally" line above the *mail list* remains FEAT-004's surface; FEAT-003 only supplies the data (snapshot, `pst_mail_list` capped at 100 = chunk size, D-109).
  - **U-016 — swap clears before it loads.** Driver: D-115 sequence (cancel → join → close → open) plus FR-BROW-008: the strip and the model empty *before* the new tree appears, so no stale progress number can flash against a new file name.

## SCR-DESK-002 — PST-öffnen-Dialog

- **Strategy & source:** reuse; this pass closes the recorded gap "replacing an already-open PST (FR-FILE-007) — FEAT-003".
- **Composition:** unchanged — OS-native picker (ux-foundations B4); the platform fallback panel uses §4 Dialog exactly.
- **Contract bindings:** `OpenController::openPst/openViaDialog/openViaDrop` funnel through `closeCurrent()` before `pst_open` — technical-design §5; swap sequence D-115.
- **Content & data mapping:** replacing an open file is silent: no confirmation dialog. FR-FILE-007 states the behavior directly ("close the current file and open the new one"); §4 Dialog's overwrite-confirmation pattern is recorded **not applicable** because the spec defines no overwrite to consent to — the old tree is already gone (FR-BROW-008) the moment the new one loads. If an indexing worker was running, it is cancelled and joined inside `closeCurrent()` before `pst_open` returns; the user sees only the new file's status line.
- **States — default (extended):** choosing a second file while one is open is a no-op dialog state — picker closes, swap happens in the shell.
- **Responsive notes:** none beyond FEAT-001's existing picker notes.
- **Decisions:** none beyond U-016's sequencing, which lives on SCR-DESK-003.

## Escalations

None filed by this pass. FEAT-001's E-1..E-4 remain open with ux-foundations, unchanged. This pass *exercises* E-4 (warning banner states what *is* visible): an aborted index never touches the banner — its message is the status-bar terminal row, so the banner continues to name only the folders actually readable.
