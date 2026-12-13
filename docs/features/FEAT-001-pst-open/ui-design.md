# UI Design: FEAT-001 — PST öffnen: Struktur verifizieren, Ordnerbaum mit Zählern anzeigen

> Feature from: docs/implementation-plan.md (§5, FEAT-001) · Pairs with: technical-design.md
> Screens: SCR-DESK-001, SCR-DESK-002, SCR-DESK-003 · Mode: per-feature · Status: Verified · Date: 2026-12-14

**Routing note (Phase 2).** No design-tool MCP is connected in this environment, so every screen in this set resolves to **Strategy C — code-native** under the policy recorded in `docs/design-manifest.json`. That is stated rather than silent: to register or generate instead, a design-tool MCP (e.g. Figma's official server) would have to be connected, and its connection steps read from that tool's live docs at connection time — this skill does not recite remembered commands. Screens registered later are picked up by ui-design's re-verification mode; nothing downstream ever needs to know which tool produced a screen.

**Anchor note (Phase 0).** No anchor pass has ever run and the manifest was empty before this run, so `docs/design.md` §9's provenance (`mode: research`, `fidelity: designed-from-requirements`) puts these screens at the *strongly suggested* end of the anchor gradient. They were designed with anchor-level scrutiny: the question at each screen was not only "is this screen correct?" but "does the system compose?" One-line verdict: **it composes** — every component these three screens need is already defined in design.md §4, and the four places where §4 is silent are filed as amendments at the end of this document rather than invented locally.

## SCR-DESK-001 — Startansicht

- **Strategy & source:** code-native — this section is the design (`ui-design.md#scr-desk-001--startansicht`).
- **Composition:** design.md §3's shell in its pre-open state: Toolbar (full width, 48 px) · Folder-tree region (240 px, `treeMin` 200 / `treeMax` 280) · Mail-list region (flexible, `listMin` 340) · Mail-detail region (flexible, `detailMin` 380) · Status bar (full width, 28 px). Panes are flat — §2 gives elevation only to the detail card and overlays, so the start screen has no shadow at all. Pane edges are 1 px `--color-border` component outlines; separators inside a pane are 1 px `--color-border-soft` hairlines.
  Toolbar controls whose FRs FEAT-001 does not realize (search field, filter chips, Export, theme toggle) render in §4's **disabled** state (`--color-surface-alt`, `--color-text-muted`, 1 px `--color-border`, no hover response); only "Öffnen" is live. The detail region renders nothing in FEAT-001 — no card, no scrim.
- **Content & data mapping:** no contract field is consumed yet — this screen exists before any `pst_open_result` (technical-design §3.2). Its only wiring is to technical-design §5.3: both the toolbar "Öffnen" button and the tree pane's Open button call `OpenController::openPst(path)`, and the window's drop handler passes the dropped path to the same call (FR-IF-UI-002 → AC-04).
- **Conformance:** corrected — the loading representation borrows §4's detail-card skeleton because §4 defines no skeleton for the tree region; the status bar's pre-open content is undefined in §4 (escalation E-1).

### default
The tree pane carries §4 Folder tree's `empty` state verbatim: "Kein Postfach geöffnet" plus an Open button. The status bar is present at 28 px with `--color-surface-alt`, `--text-micro`, `--color-text-muted` — see the escalation for its content. Both role sets (light and dark) resolve from `docs/tokens.json`; nothing here hard-codes a hex value.

### empty
This screen *is* the empty state, and it follows §4's single pattern: one short sentence plus the one action available. Below the §4 sentence sits a second line in `--color-text-muted` / `--text-meta`: "Datei hierher ziehen." There is still exactly one action, so the pattern holds. The whole body area between toolbar and status bar is the drop target (§4 defines no drop-panel component, so no extra chrome is introduced — the affordance is text, not a new widget).

### loading
After a path reaches `pst_open` (technical-design §5.1: bounded 64 KiB header read, then a walk capped at 2 MiB / 2 s / 10 000 nodes): the toolbar "Öffnen" goes `disabled` so a second open cannot start; the tree pane shows three skeleton bars on `--color-surface-sunken` advancing at `--motion-base` (250 ms); the status bar reads "Postfach wird geöffnet" **without a percentage**. Under `prefers-reduced-motion: reduce` the bars are static (§5: progress still updates numerically — here there is no number to update yet).

### error
A non-PST or unreadable file replaces the tree pane with §4's error banner (`--color-danger` text on `--color-danger-soft`, 1 px `--color-border`) — §4 Folder tree's `error` rule: the pane is replaced, the tree is never shown half-built. Text comes from technical-design §3.2's table, rows 1 and 9, verbatim: "Die Datei ist keine Outlook-PST-Datei. Bitte eine .pst-Datei auswählen." and "Die Datei konnte nicht gelesen werden. Versuch erneut oder andere Datei wählen." The banner persists until the next open attempt (§4: banners never auto-dismiss). `PST_ERR_ARG` (null/empty path, §3.2 boundary rule 2) has no row in that table: until FEAT-002 fills rows 2–7 it renders row 1's string, so the banner is never blank. The window stays open (AC-06).

- **Responsive notes:** below 1024 px (`breakpointCompact`) the tree region collapses to the folder selector, which renders disabled with the label "Kein Postfach geöffnet" — there is nothing to select — and the Open action lives in the toolbar. Below 800 px nothing changes on this screen: the detail overlay has no content to overlay in FEAT-001, so no scrim is drawn.
- **Decisions:**
  - **U-001 — drop target is the whole body, not the tree pane.** Driver: FR-IF-UI-002 names two equal routes; §3 makes the tree only 240 px wide and its empty state already carries the Open button; §5 requires a ≥44 px target. Rejected: a dedicated drop panel (no such component exists in §4 — introducing one would be a silent fork) and the tree pane alone (too narrow, and it would compete with its own Open button).
  - **U-002 — loading is a skeleton, not a progress bar.** Driver: FEAT-001 has no countable denominator (§5.1 caps; `mail_estimate` arrives only when the walk returns), §4's Progress indicator requires percentage *and* item count, and §7 bans indeterminate spinners for countable jobs. Rejected: a determinate bar with a fabricated percentage.
  - **U-003 — unrealized toolbar controls render disabled, not absent.** Driver: §4 defines the toolbar's contents; §7 forbids implying controls that don't work; §4's disabled state is exactly the representation for "present but not live". Rejected: omitting controls until their feature lands, which would change the toolbar's shape per slice and break FR-IF-UI-001's stable three-region shell.

## SCR-DESK-002 — PST-öffnen-Dialog

- **Strategy & source:** code-native (`ui-design.md#scr-desk-002--pst-öffnen-dialog`).
- **Composition:** the picker itself is the **OS-native** file dialog (ux-foundations B4: "Dateiauswahl (system nativ)"), so §4 Dialog's overlay, `--color-overlay` scrim, `--radius-lg` and `--shadow-overlay` do not govern it — the app chrome (toolbar, status bar) remains visible and unchanged while the OS dialog is open. §4 Dialog applies only to the conditional fallback described below.
- **Content & data mapping:** the selected path → `pst_open(path)` (technical-design §3.2); the returned `code` and `detail` drive the banner on SCR-DESK-001/003 (§5.3). The extension filter is `*.pst` so the FR-FILE-003 rejection path is rare rather than normal.
- **Conformance:** corrected — §4 Dialog's conventions are recorded as *not applicable* to the OS picker instead of being force-applied; the fallback path is conditional on platform capability (NFR-COMP-002).

### default
The toolbar control labelled "Öffnen" (§6: buttons use verbs) opens the native picker restricted to `.pst`. On a platform where Qt cannot present a native picker, the fallback is a §4 Dialog panel: `--color-surface`, `--radius-lg`, `--shadow-overlay`, `--color-overlay` scrim, primary action bottom-right, Esc closes, Enter triggers the primary action.

### error
The user picks a folder or an unsupported file: the picker closes and §4's error banner renders in the shell (the OS dialog cannot carry our banner — it is not our chrome), with §3.2 row 1's wording. The tree stays in the "Kein Postfach geöffnet" state (§5.3).

### cancelled
Cancel or Esc closes the picker. No banner, no status-bar change, no log-worthy state beyond the attempt record: §6 requires a message to name what happened and the next step, and a cancel has neither.

### gap: replacing an open PST
FR-FILE-007 ("Ersetzen einer offenen PST") is FEAT-003's. Its confirmation would use §4 Dialog with the overwrite-confirmation pattern §4 already defines. Not designed here; recorded as a gap in this screen's manifest entry.

- **Responsive notes:** none — the picker is OS chrome and the 1024/800 breakpoints do not touch it. The toolbar's "Öffnen" control keeps a 44 px hit area at every width (§5).
- **Decisions:**
  - **U-004 — native picker, not an in-app §4 Dialog browser.** Driver: ux-foundations B4 specifies the system-native chooser; §4 contains no file-browser component. Rejected: a custom Dialog-based browser, which would fork the design system and re-implement platform file navigation on two OS targets.

## SCR-DESK-003 — Browser-Ansicht

- **Strategy & source:** code-native (`ui-design.md#scr-desk-003--browser-ansicht`). Scope note: per implementation-plan §5 line 165, FEAT-001 designs the tree region only; the list and detail regions exist as empty placeholders until FEAT-004/005, so their entries below are explicitly partial.
- **Composition:** Toolbar · Folder tree (§4 Folder tree, all its states) · Mail-list placeholder (1 px `--color-border-soft` hairline separating it from the tree, `listMin` 340 respected) · Mail-detail placeholder (`detailMin` 380, flat, no card) · Status bar · Error/warning banner. The banner sits **inside the tree region**, not as a global strip.
- **Content & data mapping** (technical-design §3.2 `pst_open_result`):
  - `folders[].name` → node label, `--color-text` on `--color-surface-alt`, indented by `folders[].depth` (§4 tree default).
  - `folders[].mail_count` with `provisional == 1` → count in `--color-text-muted` / `--text-meta` prefixed with `≈`; accessible name and tooltip: "123 Nachrichten (vorläufig)". `provisional == 0` renders the plain number. §4 defines muted counts but says nothing about provisional values — see escalation E-2.
  - `folder_count` and `mail_estimate` → status bar line in §6's voice: "Postfach geöffnet: 4.312 Nachrichten in 18 Ordnern." (with `≈` on provisional figures).
  - `flags` bit 0 (`OpenFlags::TRUNCATED`, §5.1) → §4 **warning** banner (`--color-warning` on `--color-warning-soft`, 1 px `--color-border`): "Die Ordnerstruktur konnte nicht vollständig gelesen werden. Ein Teil der Ordner wird angezeigt." plus `detail` as the second line.
  - non-OK `code` → §4 error banner replaces the tree pane (§4 Folder tree `error`).
- **Conformance:** corrected — provisional-count rendering and the warning-banner "next step" requirement are §4 gaps, corrected locally with in-system tokens and filed as amendments (E-2, E-4).

### default
44 px tall nodes (§5: "Tree nodes and list rows are 44 px tall by design"), hover `--color-primary-soft`, selected 2 px left bar `--color-primary` plus `--color-primary-soft` background, focus 2 px `--color-focus` ring at 2 px offset, visible in both themes. Expand/collapse is a click-to-toggle on the node with an adjacent caret in the current text colour; §9 gap 2 leaves the icon library undecided, so the caret is not load-bearing — the label and indentation are. Keyboard: ↑/↓ selects folders, Enter expands or collapses (§5).

### loading
Identical to SCR-DESK-001's `### loading` (shared decision U-002), except the status bar's line already names the file being opened. Nodes paint parent-before-children (§5.1's ordering), so the tree fills top-down rather than all at once.

### error
§4 error banner replaces the tree pane with the §3.2 mapped string; the toolbar "Öffnen" returns to enabled so "andere Datei wählen" is immediately actionable — a banner whose stated next step cannot be performed violates §4.

### partial
Warning banner inside the tree region; the tree renders what it has; the status bar repeats the partial warning (§4 status bar lists "partial-index warning"). The list and detail placeholders stay empty — nothing in FEAT-001 fills them, so the partial state is stated where the partial data is.

### empty
A valid header with no walkable folders (fixture `no-folders.pst`, tasks.md 1): §4 Empty state — "Keine Ordner gefunden." plus the single action "Erneut öffnen". The precise taxonomy of *why* a folder list is unreadable is FEAT-002's (FR-BROW-007); recorded as a gap.

- **Responsive notes:** below 1024 px the tree becomes the folder selector, populated from `folders[]` flattened with depth shown as leading indentation in the label. The selector is a control, so §4/`tokens.json` give it a 40 px visual height (`controlHeight: 40`) while §5 demands a 44 px target (`targetMin: 44`): **visual 40, hit area 44** (decision U-007, escalation E-3). Below 800 px the detail overlay form does not trigger in FEAT-001 (no detail content); the list region keeps its 340 px minimum. `treeMin`/`treeMax` apply only while the tree is rendered as a tree.
- **Decisions:**
  - **U-005 — the banner belongs to the tree region, not a global strip.** Driver: §7 ("damage stated explicitly and locally, never globally when a partial view is possible") and §4 Folder tree's `error`, which replaces the pane. Rejected: a banner under the toolbar, which would imply the whole application is damaged when the list and detail regions are merely empty.
  - **U-006 — provisional counts use `≈`, not a badge or a new colour.** Driver: task 4 sets `count_provisional = 1` on every count, so the marker appears on every node; §4 reserves `--color-warning` for "readable but incomplete" and §7 forbids mixing warning and danger, so a colour-coded count would read as damage. `≈` is one glyph, no new token, and §5's "meaning beyond colour" is satisfied by the accessible name. Rejected: a warning-tinted count, and an "!" badge.
  - **U-007 — compact selector: 40 px visual, 44 px hit area.** Driver: §5's target rule is a non-negotiable, and the compact selector is the *only* route to folder selection at that width. Rejected: a 44 px control (breaks §4's control-height convention for every control in the toolbar) and a 40 px hit area (fails §5).

## Cross-screen decisions

1. **SCR-DESK-001 and SCR-DESK-003 are one shell, not two layouts.** Same toolbar, same status bar, same region minima; the start screen is the browser shell with an empty tree and no selection. Implementation builds one shell with two states — this is the compositional finding the first-feature scrutiny produced, and tasks.md 6/7 should be read against it.
2. **Focus order is fixed by §5** (toolbar → tree → list → detail) at every breakpoint, including when the compact selector replaces the tree: the selector keeps the tree's position in the order.
3. **Skeletons are FEAT-001's only loading representation.** No decorative motion; `--motion-reduced` collapses `--motion-fast`/`--motion-base` to 0 ms and the text lines still change (§5).
4. **Banners name cause and next step and never auto-dismiss** (§4, §6, §7). A new open attempt replaces the previous banner; nothing is dismissed by a timer.
5. **Read-state rendering is confirmed here** (design.md §9 gap 5 asked ui-design to confirm it): a 4 px filled circle in `--color-info` **plus** the word "Ungelesen" in the tooltip/aria label — no icon, no emoji, no colour-only signal. Registered under SCR-DESK-003 even though list rows arrive with FEAT-004, so the decision is not left open for a later screen to improvise.
6. **Nothing in these screens writes to the PST** (§7, FR-FILE-006, technical-design §6 AC read-only check). Export renders disabled; there is no repair, save or "fix structure" affordance anywhere.

## Escalations & open items

Filed toward ux-foundations. **`docs/design.md` and `docs/tokens.json` are unchanged by this skill** — these are proposals, not local forks.

- **E-1 — §4 Status bar has no defined content before a PST is open.** §4 says "always visible: PST name, indexing state, partial-index warning"; all three are absent before the first open. Proposed amendment: state that the pre-open status bar renders at 28 px with `--color-surface-alt` and no text (or a fixed app-version line). Needed by SCR-DESK-001, SCR-DESK-003.
- **E-2 — §4 Folder tree defines no provisional-count rendering.** Task 4 marks every FEAT-001 count provisional (`count_provisional = 1`). Proposed amendment: `≈` prefix in `--color-text-muted`/`--text-meta`, accessible name "… (vorläufig)". Needed by SCR-DESK-003.
- **E-3 — control height 40 px vs 44 px target minimum.** §4 gives controls 40 px; §5 requires ≥44 px interactive targets. Proposed amendment: an explicit rule that interactive controls carry a 44 px hit area with their visual height per §4. Needed by SCR-DESK-003 (compact folder selector), and later by SCR-DESK-007's filter chips.
- **E-4 — §4 warning banner requires a "next step"; resource-cap truncation has none.** The 2 MiB / 2 s / 10 000-node caps (§5.1) produce a genuinely partial tree with no user action available. Proposed amendment: a warning variant whose second line states what *is* visible rather than an action. Needed by SCR-DESK-003.
- **Anchor pass not run.** design.md §9's provenance is `research`, which the gradient marks *strongly suggested*. It is the user's call; if run later, E-1–E4 are the amendments it would confirm or reject.
- **§9 gap 2 (icon library).** The expand/collapse caret, the Open/Export icons and the theme toggle glyph are unspecified. Text labels are mandatory (§5), so every screen here is buildable with zero icons.
- **§9 gap 4 (compact breakpoints unvalidated).** The 1024/800 behaviour above is structural only; it must be measured on the two CI targets (NFR-COMP-002) during tasks.md 8/10.
- **§9 gap 6 (30 % string tolerance).** No width in these specs is tied to a German label; the tolerance stays untested until v2 strings exist.
- **§9 gap 3 (QSS mapping).** Every value cited here is a token role, not a CSS literal; the per-component QSS pass is detailed-design/implementation's job (technical-design §8).
- **States owed by later features** (gaps, not silent omissions): "Letzte PST öffnen" on SCR-DESK-001 (FR-SET-005, FEAT-018); replacing an open PST on SCR-DESK-002 (FR-FILE-007, FEAT-003); the determinate indexing progress bar on SCR-DESK-003 (FR-FILE-002, FEAT-003); list content, sorting, pagination and the empty list (FR-BROW-002/003/006, FEAT-004); damage wording with per-folder counts (FR-FILE-005, FEAT-002).
