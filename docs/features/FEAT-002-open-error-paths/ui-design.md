# UI Design: FEAT-002 — Öffnungs-Fehler- und Degradationspfade

> Feature from: docs/implementation-plan.md (§5, FEAT-002) · Pairs with: technical-design.md
> Screens: SCR-DESK-001, SCR-DESK-003 · Mode: per-feature · Status: Draft · Date: 2026-12-16

**Routing note (Phase 2):** both screens are already registered — designed by FEAT-001, strategy `code-native` (no design-tool MCP connected; fallback policy recorded 2026-12-14). Strategy for this pass is **reuse**: FEAT-001's specs remain the source locators; this pass fills the states FEAT-001 explicitly deferred — the full error-row taxonomy on SCR-DESK-001 and the damage state on SCR-DESK-003 (the gap that literally names FEAT-002: „per-folder damage wording (FR-FILE-005)"). No screen introduces a new *kind* of component; the existing design.md §4 banner pattern carries all new states.

**Anchor note (Phase 0):** no anchor pass has ever run; these screens remain the system's first compositional test. Conformance was re-run against design.md §4–§7 for the new states; corrections recorded, no new escalations filed.

## SCR-DESK-001 — Startansicht

- **Strategy & source:** unchanged — code-native, primary spec `features/FEAT-001-pst-open/ui-design.md#scr-desk-001--startansicht`; this section supplements its error state.
- **Composition:** existing components only — body drop target, §4 error banner, Open button. No new component kinds.
- **Contract bindings:** `open()` stage order and code taxonomy — technical-design.md §3.1; `pst_open` result `code`/`detail` — §3.2; German message rows (`messages.h`) — §3.3; decisions D-101 (Encrypted heuristic), D-104 (no verbatim row for code 8, fallback pinned), D-106 (unresolvable root → BadStructure).
- **Content & data mapping:** `bannerFor(code)` (technical-design §3.3) now renders every reachable row. Verbatim strings are the API's (messages.h is the single source, NFR-USE-002); the UI adds a meta line only where a row names a cause without a next step (§4 requires both):
  - code 1 (NotAPst), 5 (BadStructure), 9 (internal): row 1 verbatim, plus meta „Bitte eine andere .pst-Datei auswählen."
  - code 2 (IoMissing): row 2 verbatim — the string already names the next step („Bitte prüfen Sie den Pfad.")
  - code 3 (IoPermission): row 3 verbatim
  - code 4 (IoLocked): row 4 verbatim — names both cause and next step
  - code 6 (Encrypted): verbatim „Die Datei ist verschlüsselt oder passwortgeschützt." + meta „Bitte eine andere .pst-Datei auswählen." (decision U-008)
  - code 8 (InvalidArgument): unreachable from the UI; row-1 fallback pinned by a contract test (D-104)
- **States — error (refined — full taxonomy):** the banner replaces the tree region (design.md §4); the body drop target stays live so a retry is immediate; the banner persists until the next open (FEAT-001 cross-screen decision 4); the window survives (AC-01, AC-07).
- **Responsive notes:** the banner wraps inside the tree region at compact widths (<1024px, treeMin 200px); all strings stay within §5's 30% length tolerance.
- **Decisions:**
  - **U-008 — Encrypted banner composition.** Driver: §4 requires cause + next step; the §3.3 contract string names the cause only. Banner line 1 = verbatim contract string (D-101: „verschlüsselt oder passwortgeschützt" honestly covers both readings); line 2 = meta in --color-text-muted/--text-meta naming the next step. The §6 voice variant („Dieses Postfach ist verschlüsselt. PST Viewer kann es nicht öffnen.") is recorded as a future messages.h wording candidate via detailed-design's amendment path — not a local fork.

## SCR-DESK-003 — Browser-Ansicht

- **Strategy & source:** reuse — FEAT-001 spec stays the locator (`features/FEAT-001-pst-open/ui-design.md#scr-desk-003--browser-ansicht`); this pass fills the recorded gap „per-folder damage wording (FR-FILE-005) — FEAT-002".
- **Composition:** §4 folder tree, §4 warning banner, §4 status bar. No new component kinds.
- **Contract bindings:** `flags` bits (TRUNCATED/DAMAGED) — technical-design.md §3.1, §3.2; `pst_folder.damaged` byte — §3.2; `damagedWarning()` row — §3.3; bridge/OpenController banner decode and `FolderTreeModel::damaged` role — §5; `folders.damaged` column (migration 0002) — §4; decision D-105 (damage = parent with provably unresolved child reference).
- **Content & data mapping:**
  - `flags` bit 1 (DAMAGED) → warning banner inside the tree region: line 1 verbatim `damagedWarning()` (§3.3); line 2 meta names the affected folders — the first five damaged folder names joined by commas, then „… und N weitere". This closes FEAT-001's E-4: §4's demand that a warning banner state what *is* visible is met by the enumeration; no second banner is needed.
  - `pst_folder.damaged` → node marker: suffix „(unvollständig)" in --color-text-muted/--text-meta after the folder name. Text, not colour-only (design.md §5 rule 6); no icon (§9 gap 2, icon library undecided). Mirrors FEAT-001's `≈` provisional marker (U-006): the two markers stay orthogonal and are never conflated.
  - Status bar (§4) shows „X von Y Ordnern lesbar" (technical-design §5) when the DAMAGED bit is set.
  - Empty state (FR-BROW-007, D-106, AC-06): `total_folders == 0` with `PST_OK` → §4's empty pattern: „Keine Ordner gefunden." + „Erneut öffnen". An unresolvable root is `BadStructure` → §4 error banner replaces the tree; the desk never looks like an empty postfach (FEAT-001's deferred taxonomy, resolved here).
- **States — partial (filled — damage state):** warning banner + per-node „(unvollständig)" suffix + status-bar ratio; the tree renders as far as it has nodes (design.md §4/§7). Warning never replaces the tree — only error does.
- **States — error (boundary note):** the browser view shows damage only: open()'s error codes surface on SCR-DESK-001; if an error occurs, the view stays in the start state.
- **States — empty (refined):** as mapped above — FEAT-001's placeholder wording is now pinned against the two distinct outcomes (valid empty tree vs. BadStructure).
- **Responsive notes:** „(unvollständig)" fits the compact folder selector (<1024px) within the 44px row height; the status-bar ratio string stays at --text-micro in the 28px bar.
- **Decisions:**
  - **U-009 — damage marker is a text suffix „(unvollständig)".** Driver: §5 rule 6 (damage must not be colour-only) + §7 (state damage locally). Rejected: colour-only node tint (violates rule 6); icon glyph (blocked by §9 gap 2, no icon library). Consistent with U-006's `≈` precedent.
  - **U-010 — status-bar ratio string.** „X von Y Ordnern lesbar" composed shell-side per technical-design §5; §4 already allows the status bar to carry partial-index warnings.
  - **U-011 — one banner per open.** Driver: §4 defines the banner as a single pattern (cause + next step), not a stack. A file with both bit 0 and bit 1 set (read cap hit *and* a corrupt record) gets one warning banner: line 1 the verbatim `damagedWarning()` string; line 2 the meta names both facts — the visible subset is capped by the read limit and the named folders are unreadable. With bit 0 alone, FEAT-001's truncation banner applies unchanged (technical-design §5: the damaged banner replaces the truncation warning only for non-cap damage).

## Escalations

None filed by this pass. FEAT-001's E-4 (warning banner must state what *is* visible) is exercised here: U-011's second-line meta is exactly the variant proposed in E-4. E-1, E-2, E-3 remain open with ux-foundations, unchanged.
