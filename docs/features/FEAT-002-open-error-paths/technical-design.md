# Technical Design: FEAT-002 — Öffnungs-Fehler- und Degradationspfade

> Feature from: docs/implementation-plan.md · Epic: Phase 1 (de-risk parser and binding)
> Implements: FR-FILE-004, FR-FILE-005, FR-FILE-008, FR-BROW-007 · Realizes: UC-001 exception flows 3a–3d, 4b · Screens: SCR-DESK-001, SCR-DESK-003 (designed by ui-design)
> Binding NFRs: NFR-REL-002, NFR-USE-002 (German messages), NFR-MNT-001/ADR-008 (coverage gate)
> Status: Draft · Date: 2026-12-16

## 1. Intent
FEAT-001 proved the happy path: a clean PST opens, the tree renders, the shell survives. FEAT-002 designs everything that is *not* a clean PST — encrypted, unreachable, truncated/corrupt, or structurally empty — so every UC-001 exception (3a–3d, 4b) ends in a clear, honest view instead of a crash or a blank banner. This is the second slice in the plan's Phase-1 sequence because the parser's error taxonomy must be stable before FEAT-003 indexes real content.

## 2. Codebase context
Conventions inherited from FEAT-001 technical-design §2 (all binding for this feature):
- Errors are values, never exceptions; all deciding logic lives in Rust (`src/open`), the C++ shell only mirrors (§3.2 rule 5).
- IO goes exclusively through `read::open_read_only` / `read::read_at`, bounded (64 KiB/call, 2 MiB/2 s/10 000-node walk caps).
- German message strings centralized in `shell/src/messages.h` (NFR-USE-002).
- Migration runner in `src/index/mod.rs`: `MIGRATIONS` const, `-- down` marker for rollback; current state is **0001_folders** only.

Prior-feature contracts consumed (not restated): FEAT-001 §3.1 (`OpenOutcome`, `PstError`, `OpenFlags`), §3.2 (ABI), §4 (schema), §5.1 (stages).

Code reality that shapes the design:
- `PstError::Encrypted` and `PstError::IoLocked` exist in the enum and the ABI but are **never produced** (`read.rs` comment defers lock detection to FEAT-002; header.rs has no identity check).
- `OpenFlags` bit 0 (TRUNCATED) is currently set by *both* cap-hits and short reads during the walk (`structure.rs` lines 170–179) — FEAT-002 must separate them (FR-FILE-005 demands *marking* damage, and UC-001 3a vs 3c are different user messages).
- `messages.h` rows for codes 2–4 are missing; `bannerFor` falls back to row 1 with an explicit "deferred to FEAT-002" comment.
- Fixture headers (`gen.rs`) are `PST` + version 0x13, **zero-filled** at bytes 8..24 — real MS-PST files carry a 16-byte format GUID there. The encrypted heuristic (§3.1 stage 3) will classify zero-GUID fixtures as encrypted, so the generator must emit the real Unicode-PST GUID (T2).
- Architecture §6.1 names UC-001 a critical flow → the E2E-extension task is minted (§/tasks T9).
- Divergence recorded: FEAT-001 §3.1 names only "bit 0: tree walk truncated"; FEAT-002 adds bit 1 (DAMAGED) and narrows bit 0 to cap-truncation — a contract amendment recorded as decision D-103.

## 3. Contracts (library ABI + message table — no HTTP surface)
### 3.1 `open()` stage order (extends FEAT-001 §3.1)
1. Argument validation → `InvalidArgument` (unchanged).
2. IO open (now three-way): `NotFound` → `IoMissing`; `PermissionDenied` → `IoPermission`; open succeeds but an exclusive advisory lock cannot be acquired → `IoLocked` (new; see §5 and D-102).
3. Header check (extends FEAT-001 §5.1): `<512 B` or bad magic → `NotAPst`; version ≠ 0x13 → `UnsupportedFormat`; **new**: bytes 8..24 do not match a recognized PST format GUID → `Encrypted` (UC-001 3b; D-101). Recognized: Unicode-PST GUID prefix `B8 06 …`, ANSI prefix `47 F0 …` (ANSI heads report version 0x09 and are caught earlier as `UnsupportedFormat`; the ANSI prefix is kept only as a belt-and-braces alias).
4. Root resolution and walk (unchanged except damage semantics below).

**Damage semantics** (FR-FILE-005, UC-001 3c):
- `OpenFlags::TRUNCATED` (bit 0): the walk ended because a cap was hit. Semantics narrowed to cap-only (D-103).
- `OpenFlags::DAMAGED` (bit 1, new): the walk hit at least one short read or unusable record. The partial tree is still a valid `PST_OK` outcome.
- `FolderNode` gains `pub damaged: bool` — true when at least one of that folder's child references failed to resolve, i.e. its subtree is provably incomplete (D-105). The root container can carry the flag too.

**Empty/invalid structure** (FR-BROW-007, UC-001 4b) — contract formalized:
- Root pointer absent, out of bounds, or not a class-3 folder record → `BadStructure` error (already implemented; now pinned as a criterion).
- Root resolvable but zero folders → `PST_OK` with `total_folders == 0`: a valid result, not an error; the shell renders the empty state (row `noFolders()` already exists, `no-folders.pst` already demonstrates it).

### 3.2 ABI amendments (breaking; compat story in D-103)
`binding/include/pst_abi.h`:
- `pst_folder`: add `uint8_t damaged;` after `provisional` (0/1).
- `pst_open_result.flags`: bit 0 = truncated (as before), bit 1 = damaged.
- `PST_ABI_VERSION` 1 → 2 (struct layout changed). Error enum unchanged (9 variants, `PST_ERR_IO_LOCKED`/`PST_ERR_ENCRYPTED` become reachable). All consumers are in-repo (bridge, shell, tests) and rebuild together; FEAT-001's `tests/abi_layout.rs` and controller tests are updated in task T6.

### 3.3 German message rows (`messages.h`)
Add verbatim rows and wire `bannerFor`:
- code 2 (IoMissing): „Die Datei existiert nicht. Bitte prüfen Sie den Pfad.“
- code 3 (IoPermission): „Auf die Datei kann nicht zugegriffen werden. Bitte Berechtigungen prüfen.“
- code 4 (IoLocked): „Die Datei ist durch ein anderes Programm gesperrt. Bitte Outlook schließen und erneut versuchen.“
- `damagedWarning()`: „Die Datei ist teilweise beschädigt. Ein Teil der Ordnerstruktur konnte nicht gelesen werden.“ (shown alongside the partial tree)
Code 8 (`InvalidArgument`) keeps the row-1 fallback — it is unreachable from the UI (D-104).

## 4. Schema changes
Against the *current* schema (0001 only), inside the existing `folders` entity (no new entity, no boundary change — no escalation):

`src/index/migrations/0002_folder_damage.sql`
```sql
-- 0002_folder_damage — per-folder damage flag (design §3.1, §5)
-- up
ALTER TABLE folders ADD COLUMN damaged INTEGER NOT NULL DEFAULT 0;
-- down
ALTER TABLE folders DROP COLUMN damaged;   -- SQLite >= 3.35 (rusqlite bundled)
```
`FolderRow` gains `pub damaged: bool`; `replace_tree` inserts it. Index story: no new index (damage is filtered/displayed per-row, never queried as a set at this feature's scope).

## 5. Component design
- `src/open/header.rs` — after the version check, match bytes 8..24 against the recognized GUID prefixes; helper `header_guid_recognized(&[u8;64]) -> bool`. On mismatch: `Err(PstError::Encrypted)`.
- `src/open/read.rs` — `open_read_only` returns the file, then a lock probe: `libc::flock(fd, LOCK_EX | LOCK_NB)`; on `EWOULDBLOCK`/`EBUSY` the caller maps to `IoLocked`. New crate dependency `libc = "0.2"` (D-102). `map_io_error` otherwise unchanged.
- `src/open/structure.rs` — walk loop separates the two failure causes: cap hit → `TRUNCATED`; `nptr` short read or unusable record → mark the parent id damaged (per D-105) and continue. `extract_name`'s empty-name tolerance stays (record failure → parent marked damaged). `OpenFlags` gains `DAMAGED = OpenFlags(2)`.
- `src/abi.rs` — mirror `damaged` into the C struct array; pack flags bits 0/1 into `pst_open_result.flags`.
- `src/index/mod.rs` — `MIGRATIONS` gains the 0002 entry; `FolderRow`/`replace_tree` carry `damaged`.
- `binding/pst_bridge.cpp`, `shell/src/open_controller.cpp` — decode bit 1 → damaged banner (replaces the truncated-warning for non-cap damage); `FolderTreeModel` exposes a `damaged` role consumed by the tree view (visual marker per ui-design's SCR-DESK-003 spec); status bar shows „X von Y Ordnern lesbar“ when damaged.
- `tests/fixtures/gen/gen.rs` — write the Unicode-PST GUID at bytes 8..24; emit `encrypted.pst` (valid magic+version, foreign GUID) and `damaged.pst` (root + a child whose NPTR record is cut by EOF, so the walk short-reads); regenerate all fixtures.

## 6. Acceptance criteria
- **AC-01** (FR-FILE-004, UC-001 3b): `encrypted.pst` → `open()` returns `Encrypted`; the shell banner renders the encrypted row; the app window survives.
- **AC-02** (FR-FILE-004, regression): a fixture with the recognized Unicode GUID is *not* classified `Encrypted` — the heuristic does not reject clean files.
- **AC-03** (FR-FILE-005, UC-001 3c): `damaged.pst` → `PST_OK`, partial tree returned, `DAMAGED` bit set, the folder(s) with unresolved child references carry `damaged == true`; banner shows `damagedWarning()` alongside the tree.
- **AC-04** (FR-FILE-005): cap-hit walk (`huge.pst`) sets `TRUNCATED` only, `DAMAGED` clear — the two causes stay distinguishable.
- **AC-05** (FR-FILE-008, UC-001 3d): missing file → `IoMissing`; permission-denied fixture → `IoPermission`; fixture held under an exclusive advisory lock → `IoLocked`; each maps to its own verbatim German banner row naming the cause.
- **AC-06** (FR-BROW-007, UC-001 4b): unresolvable root → `BadStructure` + banner; valid root with zero folders → `PST_OK`, `total_folders == 0`, empty state „Keine Ordner gefunden“ — never a blank desk.
- **AC-07** (NFR-REL-002, UC-001 3a): none of `garbage.bin`, `encrypted.pst`, `damaged.pst`, `truncated.pst`, `no-folders.pst` causes a panic in Rust or a crash across the ABI; the panic probe still maps to `PST_ERR_INTERNAL`.
- **AC-08** (NFR-MNT-001, ADR-008): unit/contract coverage of the new open/header/structure code ≥ 80%, measured locally (CI gate unmeasurable until DEF-001 is resolved).
- **AC-09** (FR-FILE-005): the damage flag survives the full chain ABI → index → shell model (observable in a controller test against `damaged.pst`).

## 7. Decisions
- **D-101 — Encrypted detection via header GUID heuristic.** Driver: TBD-003 (MS-PST exposes no encryption flag; UC-001 3b still demands a verdict). Alternative rejected: never produce `Encrypted` — the contract and message row already reserve it, leaving FR-FILE-004 unverifiable. Consequence: a corrupt-but-not-encrypted header may false-positive; the row wording („verschlüsselt oder passwortgeschützt“) covers both readings honestly.
- **D-102 — Lock probe via `libc::flock` (advisory, non-blocking).** Driver: FR-FILE-008 requires the *cause*; std cannot distinguish a locked file. Alternative rejected: attempt a write-open (fails spuriously on none of our platforms, gives a false signal, and would violate the read-only guarantee FEAT-001 §5.1/FR-FILE-006 established — probe happens only after the read-only open succeeds and never writes). Consequence: Windows share-mode locks (the real Outlook case) are invisible on Linux; recorded as an open item.
- **D-103 — Split TRUNCATED vs DAMAGED; ABI version 2.** Driver: FR-FILE-005 requires marking recoverable partial reads, and UC-001 3c/3a have distinct wording; FEAT-001 conflated both on bit 0. Compat story: bit 0 keeps its name but narrows to cap-truncation; `truncated.pst` (short read) reclassifies to DAMAGED; FEAT-001's affected assertions are updated in T5/T6, its fixtures unchanged. Struct layout change bumps `PST_ABI_VERSION`; all consumers rebuild in-repo.
- **D-104 — No verbatim row for code 8.** Driver: `InvalidArgument` is unreachable through the UI path (the shell never calls `open("")`); the existing fallback is already tested in FEAT-001. Consequence: fallback behavior pinned by a contract test.
- **D-105 — `damaged` = parent with a provably unresolved child reference.** Alternative rejected: flag every node merely skipped — a node whose record never arrived cannot be attributed to a folder. Consequence: the flag means "subtree incomplete", matching „teilweise beschädigt“ exactly.
- **D-106 — Zero-folder tree is a valid `PST_OK`.** Driver: code reality (`no-folders.pst` already opens OK and the shell renders the empty row); FR-BROW-007 pairs an *empty* state with the *error* state as distinct outcomes. Consequence: pinned as AC-06 so FEAT-003 cannot regress it.

## 8. Escalations & open items
- **No architecture amendment needed**: the `damaged` column sits inside the existing `folders` entity; no new domain noun, no boundary change.
- **Open item — real encrypted PSTs**: the GUID heuristic must be re-validated when a genuine password-protected sample is available (TBD-003); synthetic `encrypted.pst` pins the contract in the meantime.
- **Open item — Windows lock semantics**: `flock` sees advisory locks only; detecting Outlook's exclusive share-mode lock requires a Windows runner — blocked on DEF-001 (no CI runners exist).
- **Open item — DEF-001**: the NFR-MNT-001 coverage gate is computed locally (as in FEAT-001 T10) until CI runners exist.
