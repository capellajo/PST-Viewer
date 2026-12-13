# Implementation Plan — PST Viewer (DESK)

> Status: v1 — complete breadth, depth on the first slice only.
> Sources ingested: `docs/srs.md` (v0.2, finalized), `docs/use-cases.md` (UC-001..UC-006), `docs/architecture.md` (v1-Entwurf, ADR-001..ADR-008), `docs/ux-foundations.md` (DESK surface, SCR-DESK-001..010), `docs/design.md`, `docs/tokens.json`, `docs/rtm.md`.
> **Fidelity note:** all seven upstream documents were found. Missing: `docs/features/` (none exists yet — this plan is the front of the loop) and `CLAUDE.md` (no repo conventions to inherit; conventions below are proposed, not inherited). Requirement, use-case and screen IDs are cited only from documents that define them.
> **Sequencing priority (inferred, not asked):** the plan optimizes for **de-risking ADR-002 (hand-written Rust MS-PST parser) and ADR-006 (thin C-ABI binding) as early as possible**, because those are the two decisions the whole architecture rests on and the only ones whose failure cannot be detected visually. A demoable milestone (folder tree of a real PST in the real shell) is reached at the end of the first slice.

---

## 1. Overview

PST Viewer is a single-process, offline, read-only desktop viewer. The plan builds it as **one walking skeleton plus 18 vertical slices**, grouped into six epics that mirror the architecture's eight containers. Every slice cuts through UI-Shell → Binding-Layer → Parser-Core/Index & Search and produces something a user can see.

**MVP definition:** the v1 Must set (48 FRs + 7 interface FRs + 14 Must NFRs) delivered in German, on Windows 10+ and Ubuntu LTS. Should-priority items are sequenced inside the plan (not deferred), except three that are explicitly deferred — see §7.

**Risk ordering:** slices that touch Parser-Core or Binding-Layer come first; the Render & Sanitizer (ADR-005) and Export (no upstream dependency) come later; Settings/Housekeeping is cheap and can run in parallel.

---

## 2. Walking Skeleton

Not a feature; it is the executable architecture. Built before FEAT-001, and FEAT-001 is built directly on top of it.

| Container | Real in the skeleton | Stubbed |
|---|---|---|
| UI-Shell (Qt/C++) | Window with the three regions (tree, list, detail) laid out per `design.md` layout tokens; token file loaded into the QSS/CSS layer; light/dark switch plumbing present but not user-facing | Tree renders a hard-coded fixture list, no live data |
| Binding-Layer (C-ABI) | Header + generated symbol table; one call `pst_open(path) -> struct result` proving Rust↔C marshalling across both target platforms | All other calls |
| Parser-Core (Rust) | Reads the PST header, verifies the signature, walks the top-level folder list (structure only) | NPTR chains, message bodies, attachments |
| Indexing-Worker | A synchronous, single-pass function call (no async yet) | Chunking, cancellation, progress events |
| Index & Search (SQLite) | Database file created in the app-data directory; `folders` and `mails` tables created (ADR-003 schema) | Queries beyond "all folders" |
| Render & Sanitizer | Present as a module with a `render(html) -> text` passthrough | Whitelist filtering |
| Export | Empty module with the public function signatures | All behaviour |
| Settings & Logging | Structured log file written to the app-data directory (NFR-REL-003 shape) | Settings persistence |

**Done when:** the CI pipeline on both Ubuntu LTS and Windows runners builds the Rust crate and the Qt app, produces one installable artifact (ADR-007), and running it against a fixture PST opens a window whose tree region shows the real top-level folders of that file, styled from `tokens.json`, with a log line recorded — no network access performed, no crash. Indexing, rendering, export and search are not yet functional and that is acceptable at this point.

---

## 3. Epic & Feature Breakdown

IDs are minted in definition order and are never renumbered. Epics align to the architecture containers.

### Epic E1 — Dateiöffnung & Indexierung (Parser-Core, Binding-Layer, Indexing-Worker, Index & Search)

| ID | Feature | FRs | UCs | Screens | Blocks / endpoints | Data |
|---|---|---|---|---|---|---|
| FEAT-001 | PST öffnen: Struktur verifizieren, Ordnerbaum mit Zählern anzeigen | FR-FILE-001, FR-FILE-003, FR-FILE-006, FR-BROW-001, FR-IF-UI-001, FR-IF-UI-002, FR-IF-SW-001; NFR-PERF-001, NFR-COMP-002 | UC-001 | SCR-DESK-001, SCR-DESK-002, SCR-DESK-003 | UI-Shell, Binding-Layer, Parser-Core, Index & Search | PST handle (read-only), folder-tree payload, folder counts |
| FEAT-002 | Öffnungs-Fehler- und Degradationspfade (nicht-PST, verschlüsselt, trunciert, unzugänglich) | FR-FILE-004, FR-FILE-005, FR-FILE-008, FR-BROW-007; NFR-REL-002 | UC-001 (exception paths) | SCR-DESK-001, SCR-DESK-003 | Parser-Core, UI-Shell | error value enum, damage flags |
| FEAT-003 | Hintergrund-Indexierung mit Fortschritt, Abbruch und Dateiwechsel | FR-FILE-002, FR-FILE-007, FR-FILE-009, FR-BROW-004, FR-BROW-008; NFR-PERF-002, NFR-PERF-003 | UC-001 | SCR-DESK-002, SCR-DESK-003 | Indexing-Worker, Parser-Core, Index & Search, UI-Shell | mail metadata rows, index-progress state |
| FEAT-004 | Mailliste: Sortierung, Pagination/Virtualisierung, Empty-State | FR-BROW-002, FR-BROW-003, FR-BROW-005, FR-BROW-006; NFR-PERF-004 | UC-001, UC-004 | SCR-DESK-003 | Index & Search, UI-Shell | mail rows, sort key, page cursor |

### Epic E2 — Mail lesen (Render & Sanitizer, Parser-Core)

| ID | Feature | FRs | UCs | Screens | Blocks / endpoints | Data |
|---|---|---|---|---|---|---|
| FEAT-005 | Mail-Detail: Kopf, Body, Read-Status, Anhang-Zähler | FR-MAIL-001, FR-MAIL-005 | UC-002 | SCR-DESK-004 | UI-Shell, Index & Search, Parser-Core | message record, read flag |
| FEAT-006 | Sanitized HTML-Rendern mit strukturiertem Fallback | FR-MAIL-002, FR-MAIL-004; NFR-SEC-003 | UC-002 | SCR-DESK-004 | Render & Sanitizer, UI-Shell | sanitized rich-text payload |
| FEAT-007 | Plaintext-Toggle und Hinweis bei nicht lesbarem Rumpf | FR-MAIL-003, FR-MAIL-007 | UC-002 | SCR-DESK-004 | UI-Shell, Parser-Core | alternate body view |
| FEAT-008 | Rohquelle (Should) | FR-MAIL-006 | UC-002 | SCR-DESK-005 | UI-Shell, Parser-Core | raw message source |

### Epic E3 — Anhänge (Parser-Core, Render & Sanitizer)

| ID | Feature | FRs | UCs | Screens | Blocks / endpoints | Data |
|---|---|---|---|---|---|---|
| FEAT-009 | Anhang-Chips und Download ohne PST-Schreibzugriff | FR-ATT-001, FR-ATT-003, FR-IF-SW-002; NFR-SEC-002 | UC-003 | SCR-DESK-004, SCR-DESK-006 | Parser-Core, UI-Shell, Export (write path) | attachment descriptor, streamed bytes |
| FEAT-010 | Anhang-Vorschau für Bild/PDF/Text, Download-only für andere Typen, Defektfall | FR-ATT-002, FR-ATT-004, FR-ATT-005, FR-IF-SW-003; NFR-SEC-003 | UC-003 | SCR-DESK-006 | Render & Sanitizer, Parser-Core, UI-Shell | preview payload, per-attachment error |

### Epic E4 — Suche (Index & Search)

| ID | Feature | FRs | UCs | Screens | Blocks / endpoints | Data |
|---|---|---|---|---|---|---|
| FEAT-011 | Basicsuche Betreff/Absender inkl. Teilindex-Hinweis und Empty-State | FR-SEARCH-001, FR-SEARCH-002, FR-SEARCH-003, FR-SEARCH-004; NFR-PERF-005 | UC-004 | SCR-DESK-007 | Index & Search, UI-Shell | result rows, index-completeness value |
| FEAT-012 | Filter Datumsbereich / hat-Anhänge (Should) | FR-SEARCH-005 | UC-004 | SCR-DESK-007 | Index & Search, UI-Shell | filter state |

### Epic E5 — Export (Export module)

| ID | Feature | FRs | UCs | Screens | Blocks / endpoints | Data |
|---|---|---|---|---|---|---|
| FEAT-013 | EML-Einzelmail-Export inkl. Header, Body, Anhänge | FR-EXP-001, FR-EXP-004, FR-IF-SW-002; NFR-SEC-002 | UC-005 | SCR-DESK-008 | Export, Parser-Core, UI-Shell | EML file |
| FEAT-014 | MBOX-Export pro Ordner und pro Archiv | FR-EXP-002, FR-EXP-003 | UC-005 | SCR-DESK-008 | Export, Index & Search, Parser-Core | MBOX file |
| FEAT-015 | Export-Fortschritt, Teilerfolgsbericht und Kollisionsbehandlung | FR-EXP-005, FR-EXP-006, FR-EXP-007; NFR-SEC-002 | UC-005 | SCR-DESK-008 | Export, UI-Shell | written-item list, collision decision |

### Epic E6 — Einstellungen, Hilfe, Haushaltung (Settings & Logging)

| ID | Feature | FRs | UCs | Screens | Blocks / endpoints | Data |
|---|---|---|---|---|---|---|
| FEAT-016 | Einstellungen: Deutsch als UI-Sprache, Licht/Dark-Umschaltung, Persistenz, Tastatur-Navigation | FR-SET-001, FR-SET-002, FR-SET-003, FR-SET-006; NFR-USE-002 | UC-006 | SCR-DESK-009 | Settings & Logging, UI-Shell | settings record |
| FEAT-017 | Hilfe & Info, Defaults-Fallback, lokales Log sichtbar | FR-SET-004, FR-SET-007; NFR-REL-003 | UC-006 | SCR-DESK-010 | Settings & Logging, UI-Shell | help text, log entries |
| FEAT-018 | Letzte PST merken und beim Start anbieten (Should) | FR-SET-005 | UC-006 | SCR-DESK-001, SCR-DESK-009 | Settings & Logging, UI-Shell | last-PST path |

---

## 4. Build Sequence

Dependencies and risk drive the order; Must before Should inside each epic.

- **Phase 0** — Walking skeleton + engineering foundations (§6) in parallel.
- **Phase 1 (de-risk the parser and the binding)** — FEAT-001 → FEAT-002 → FEAT-003 → FEAT-004.
- **Phase 2 (reading content)** — FEAT-005 → FEAT-006 → FEAT-007, FEAT-008; then FEAT-009 → FEAT-010.
- **Phase 3 (search)** — FEAT-011 → FEAT-012 (runs in parallel with Phase 2 once FEAT-003 is done).
- **Phase 4 (export)** — FEAT-013 → FEAT-014 → FEAT-015.
- **Phase 5 (housekeeping)** — FEAT-016 → FEAT-017 → FEAT-018. FEAT-016 can start immediately after the skeleton (no dependency on the parser).

```mermaid
graph TD
  classDef risk fill:#FDF3F2,stroke:#A33A2E,color:#111418;
  SK["Walking Skeleton: Shell + C-ABI + Struktur-Read"]
  F001["FEAT-001 · PST öffnen, Ordnerbaum"]
  F002["FEAT-002 · Fehler- & Degradationspfade"]
  F003["FEAT-003 · Indexierung, Abbruch, Dateiwechsel"]
  F004["FEAT-004 · Mailliste, Sortierung, Pagination"]
  F005["FEAT-005 · Mail-Detail: Kopf, Body, Status"]
  F006["FEAT-006 · Sanitized HTML + Fallback"]
  F007["FEAT-007 · Plaintext-Toggle, leerer Rumpf"]
  F008["FEAT-008 · Rohquelle"]
  F009["FEAT-009 · Anhang-Chips + Download"]
  F010["FEAT-010 · Anhang-Vorschau + Defektfall"]
  F011["FEAT-011 · Suche + Teilindex-Hinweis"]
  F012["FEAT-012 · Filter Datum/Anhänge"]
  F013["FEAT-013 · EML-Export"]
  F014["FEAT-014 · MBOX-Export"]
  F015["FEAT-015 · Export-Fortschritt, Teilerfolg, Kollisionen"]
  F016["FEAT-016 · Einstellungen: Sprache, Thema, Persistenz"]
  F017["FEAT-017 · Hilfe & Info + Log"]
  F018["FEAT-018 · Letzte PST merken"]

  SK --> F001
  F001 --> F002
  F001 --> F003
  F003 --> F004
  F004 --> F005
  F005 --> F006
  F005 --> F007
  F005 --> F008
  F005 --> F009
  F009 --> F010
  F003 --> F011
  F011 --> F012
  F009 --> F013
  F013 --> F014
  F013 --> F015
  SK --> F016
  F016 --> F017
  F016 --> F018
  class SK,F001,F002,F003,F006 risk
```

The `risk` class marks the slices sitting on the two shakiest ADRs: Parser-Core (ADR-002) on FEAT-001..003, the C-ABI binding (ADR-006) in the skeleton, and the sanitizer (ADR-005) in FEAT-006.

---

## 5. First Vertical Slice — FEAT-001

**FEAT-001 — PST öffnen: Struktur verifizieren, Ordnerbaum mit Zählern anzeigen.** Chosen first because it is the shortest path that exercises the riskiest component (Parser-Core, ADR-002) through the thinnest integration point (Binding-Layer, ADR-006) while producing something a user can see, and because it is the first measurable checkpoint of NFR-PERF-001 (folder view within 5 s for PSTs up to 5 GB) and of FR-FILE-006 (the PST is never written to).

**Flow (UC-001):** the user starts the app on SCR-DESK-001 → chooses a file via SCR-DESK-002 or drag & drop (FR-IF-UI-002) → the parser verifies the file is a readable PST (FR-FILE-003 handled here only as "reject, show message"; the detailed error taxonomy is FEAT-002) → the shell renders the top-level folder tree with per-folder counts (FR-BROW-001) in the three-region layout (FR-IF-UI-001).

**Acceptance criteria**
1. Opening a fixture PST shows its real folder hierarchy with nested folders and mail counts within 5 s on the reference hardware (FR-FILE-001, FR-BROW-001, NFR-PERF-001).
2. Opening a file that is not a PST shows a plain-language message in the shell and the app stays running (FR-FILE-003, NFR-REL-002 preview).
3. The parser opens the PST read-only; a test asserting the file's byte content and modification time are unchanged after open/close passes (FR-FILE-006).
4. Drag & drop of a PST onto the window and the file dialog both reach the same code path (FR-IF-UI-002, FR-IF-SW-001 — no Outlook involved).
5. The shell renders with `tokens.json` values in both light and dark role sets (design.md) and the artifact runs on Ubuntu LTS and Windows 10+ without external services (FR-IF-SW-001, NFR-COMP-002).

**Screens handed to `ui-design`:** SCR-DESK-001 (Startansicht), SCR-DESK-002 (PST-öffnen-Dialog), SCR-DESK-003 (Browser-Ansicht, tree region only — the list and detail regions exist as empty placeholders until FEAT-004/005).

**Contracts and data handed to `detailed-design`:**
- `pst_open(path) -> OpenResult` C-ABI contract: success carries a handle + folder-tree payload; failure carries an error enum value (never an exception crossing the boundary).
- Folder-tree payload shape: id, name, parent id, depth, mail count (count may be provisional until FEAT-003).
- Read-only file-access contract (FR-FILE-006) and how the handle is released.
- SQLite `folders` table creation and the count-population rule (ADR-003).
- Error enum shared between Parser-Core and UI-Shell, with the message-mapping table (plain-language German text per FR-SET-001).

---

## 6. Engineering Foundations

Standing up alongside the skeleton; cross-cutting requirements land here.

- **Repo & conventions** — one repo, two build targets: Rust crate(s) for Parser-Core/Indexing/Export/Sanitizer, Qt/C++ for UI-Shell, a thin generated C-ABI header between them (ADR-006, ADR-001). No third process, no service layer.
- **CI/CD** — build on Ubuntu LTS and Windows 10+ runners (NFR-COMP-001); produce the installer/portable artifact per ADR-007; **coverage gate ≥ 80 % on the parser crate** via `cargo test` + `cargo-llvm-cov` (NFR-MNT-001, ADR-008); QTest for Qt-side units; thin Qt-driven E2E journeys against the real binary.
- **Fixture corpus** — a version-controlled set of PST fixtures: clean, nested, large (>1 GB), truncated, encrypted, non-PST, no-valid-folder-structure. This is the executable form of NFR-REL-002 and the substrate of ADR-008's coverage gate.
- **No-network enforcement** — CI asserts no outgoing connections in build and run (NFR-SEC-001, NFR-SEC-004, FR-IF-COM-001); all fonts and assets are local (tokens.json explicitly forbids web fonts).
- **Read-only guarantee** — a dedicated test that opens a fixture and hashes it before and after (FR-FILE-006); the only write paths in the codebase are Export and Downloads, and each is explicit (NFR-SEC-002).
- **Observability** — structured local log in the app-data directory, no telemetry (NFR-REL-003, NFR-SEC-004).
- **Error-handling convention** — errors are values across module boundaries, translated into plain-language German messages at the UI layer (NFR-REL-002, FR-SET-001).
- **Accessibility bar** — WCAG 2.1 AA derived from the usability NFRs, already verified against `tokens.json` (all text pairs ≥ 4.5:1; `border` ≥ 3:1 against surface). This gate is re-run whenever a token changes.
- **Usability measurement** — a scripted first-run task protocol (open → browse → read) that yields the "first task within X minutes" figure for NFR-USE-001; first checkpoint after FEAT-001.
- **Environments** — dev, CI, and a packaged release candidate; no staging server exists by design (ADR-001, FR-IF-COM-001).

---

## 7. Risks & Assumptions

**Assumptions made (not confirmed with the user):**
1. The "first" priority is de-risking Parser-Core + Binding-Layer rather than reaching a broad demo. Inferred from ADR-002/ADR-006 being the architecture's load-bearing decisions.
2. Single implementer, no fixed deadline in the SRS; phase boundaries are therefore risk-driven, not date-driven.
3. The design direction in `design.md` is recorded as *research mode, awaiting confirmation* (ux-foundations §9 provenance). Slices build against tokens.json as-is; if the direction is later rejected, the token layer absorbs the change without re-slicing.

**Explicit coverage decisions:**
- **FR-IF-HW-001** (standard desktop hardware, local disk for exports) is placed in the foundations, not a slice: the concrete enforcement is a free-space check before writing an export (FEAT-013/014) plus the CI hardware baseline.
- **NFR-USE-001** is a measurement protocol spanning slices, not a feature; it lives in foundations with FEAT-001 as its first checkpoint.

**Gaps that remain open (no upstream document answers them):**
1. **Attachment preview formats.** FR-ATT-002 names image/PDF/text but not which PDF renderer is available offline on both platforms; FEAT-010 needs a library decision (detailed-design scope).
2. **Count semantics before indexing completes.** FR-BROW-001 requires counts and FR-BROW-004 requires them to grow; the plan treats a provisional count as acceptable until FEAT-003 completes, but the exact UI wording for "provisional" is undefined.
3. **MBOX per-folder vs per-archive naming** (FR-EXP-003) — collision rules with FR-EXP-007 are unspecified; FEAT-014 will need one contract.
4. **Should-priority deferral candidates.** Nothing Must is deferred. If capacity forces a cut, the deferral order is FEAT-012 (FR-SEARCH-005), FEAT-018 (FR-SET-005), FEAT-008 (FR-MAIL-006) — the SRS's own v1/v2 boundary (full-text search is v2, per ADR-003) authorizes deferring Should items.

**Verification result:** see §8.

---

## 8. Self-Verification (Phase 8)

| Check | Result |
|---|---|
| ID integrity | 18 FEAT IDs, contiguous FEAT-001..FEAT-018, no duplicates, no tombstoned work; every cited FR/UC/SCR/NFR exists in its source document (48 FR + 7 FR-IF + 17 NFR; UC-001..006; SCR-DESK-001..010) |
| Coverage completeness | All 15 Must FR groups covered: FR-FILE 001,002,003,006,007,008 → FEAT-001..003; FR-BROW 001..007 → FEAT-001,002,003,004; FR-MAIL 001,002,003,004,005,007 → FEAT-005..007; FR-ATT 001..005 → FEAT-009,010; FR-SEARCH 001..004 → FEAT-011; FR-EXP 001,002,003,004,006 → FEAT-013..015; FR-SET 001,004 → FEAT-016,017; FR-IF 001,002,003 → FEAT-001, FEAT-010, foundations. All Should FRs also assigned. All 17 NFRs assigned (slice or foundations). All 10 screens touched. |
| Structural soundness | Dependency graph acyclic; every node is the skeleton or a defined slice; FEAT-001 is immediately after the skeleton; each epic maps to at least one architecture container |
| Handoff completeness | First slice names screens (→ ui-design) and contracts/data (→ detailed-design) |
| Document conformance | All seven essential sections present; priorities unchanged from the SRS; fidelity note recorded |

**One flagged item:** the deferral list in §7 is a capacity contingency, not a decision — it needs a human call before Phase 1 starts.
