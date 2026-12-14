# FEAT-001 — PST öffnen: Struktur verifizieren, Ordnerbaum mit Zählern anzeigen

> Loop stage: detailed design (first artifact for this feature).
> Traced from: `docs/implementation-plan.md` §3 (FEAT-001 row), `docs/srs.md` (verbatim FR statements), `docs/use-cases.md` (UC-001), `docs/architecture.md` (ADR-001, 002, 003, 004, 006, 008; §8.2, §8.5), `docs/ux-foundations.md` §B4 (SCR-DESK-001/002/003), `docs/design.md` §3–4, `docs/tokens.json`.
> Codebase: no code exists yet (repo contains only `docs/`). This design therefore **establishes** the conventions later features inherit, against the architecture's stated container boundaries and the plan §2 skeleton contract.

---

## 1. Intent

From the empty shell, the user picks a PST file — via the native open dialog or by dragging it onto the window. The app proves the file is a structurally readable Unicode-PST, walks its folder structure, records the tree in the index, and shows nested folders with per-folder mail counts in the tree region within 5 s. The file is never written to, nothing is downloaded, and no Outlook component is touched.

**Realized requirements:** FR-FILE-001, FR-FILE-003, FR-FILE-006, FR-BROW-001, FR-IF-UI-001, FR-IF-UI-002, FR-IF-SW-001; constrained by NFR-PERF-001, NFR-COMP-002 (and NFR-PERF-003, NFR-SEC-001/003, NFR-REL-002/003 as binding constraints).
**Realized flows:** UC-001 main steps 1–4, and the "not a PST / structurally unreadable" exception (3a) at the boundary level.

**Explicit non-goals (owned by later features, not designed here):**
- FEAT-002: encrypted, truncated/corrupt, inaccessible-file handling and their UI states (FR-FILE-004, FR-FILE-005, FR-FILE-008, FR-BROW-007, NFR-REL-002 wording). FEAT-001 defines the shared error enum and the boundary rule; FEAT-002 fills in causes and phrasing.
- FEAT-003: background indexing, progress, cancellation, file switch (FR-FILE-002, 007, 009, FR-BROW-004, 008). FEAT-001 produces *provisional* counts from the folder structure only.
- FEAT-004: mail list, sorting, pagination, empty list state.

---

## 2. Codebase context

**What exists:** nothing executable. `docs/` only. So the "current schema" is empty, the "current contract conventions" are the architecture's container boundaries plus plan §2's skeleton table, and this file is the first contract in the repo.

**Conventions this design establishes (later features must follow them):**

1. **Errors are values, never exceptions.** Every function crossing the Rust→C boundary returns a code; Rust panics are contained by `catch_unwind` at the boundary (ADR-002, architecture §8.2).
2. **One shared error enum** (`pst_error_code` in `binding/include/pst_abi.h`, mirrored by `pstcore::abi::Error`) is defined once, here. Features add *causes*, not new boundary mechanisms.
3. **All index writes go through a store module** (`FolderStore` now, `MailStore` in FEAT-003). The UI never touches SQLite directly.
4. **Read-only file access is a type-level guarantee**, not a convention: the parser's only file handle is opened with `OpenOptions::read(true)`, and a test asserts byte-for-byte immutability (FR-FILE-006).
5. **Every module-boundary payload is a plain struct with a documented ownership/free rule** (ADR-006: the binding is thin and has no logic).
6. **Naming:** Rust crate `pstcore`, C bridge `pst_bridge`, Qt sources under `shell/`; fixtures under `tests/fixtures/`.

**Divergence from the plan's skeleton table** (reality-driven, recorded as decision D-004): plan §2 has the skeleton create both `folders` and `mails` tables. The `mails` schema cannot be designed before FEAT-003/FEAT-004 know which metadata they need; creating an empty table nobody writes to is dead schema. FEAT-001 ships migration `0001_folders` only.

**Toolchain reality checked on this machine:** `g++` present; `cargo`, `rustc`, `cmake`, `qmake` absent. ADR-008 explicitly reserved this as an unverified assumption. It is recorded as an open item in §8, not silently assumed.

---

## 3. API contracts

### 3.1 Parser-Core internal contract (Rust)

```rust
// pstcore::open
pub struct FolderNode {
    pub id: u64,                 // PST folder id, unique within one PST
    pub parent_id: Option<u64>,  // None for the root container
    pub depth: u32,              // 0 for the root container
    pub name: String,            // UTF-8 display name
    pub mail_count: u32,         // from the folder's item count
    pub count_provisional: bool, // true: derived from structure, not yet enumerated
}

pub struct OpenOutcome {
    pub handle: PstHandle,       // live read-only handle + root id
    pub tree: Vec<FolderNode>,   // breadth-first, parents always before children
    pub total_folders: u32,
    pub total_mail_estimate: u32,
    pub flags: OpenFlags,        // bit 0: tree walk truncated (see 5.3)
}

pub enum PstError {
    NotAPst,            // signature mismatch            -> FR-FILE-003
    IoMissing,          // path does not exist           -> FEAT-002 (FR-FILE-008)
    IoPermission,       // permission denied             -> FEAT-002
    IoLocked,           // file locked by another process-> FEAT-002
    UnsupportedFormat,  // ANSI-PST / OST                -> FEAT-002 (TBD-002)
    Encrypted,          // password-protected            -> FEAT-002 (FR-FILE-004, TBD-003)
    BadStructure,       // header ok, no walkable folder list -> FEAT-002 (FR-BROW-007)
    InvalidArgument,    // null/empty path
    Internal,           // contained panic or unexpected IO
}

pub fn open(path: &str) -> Result<OpenOutcome, PstError>;
pub fn close(handle: PstHandle);
```

`open()` performs, in order: bounded header read → signature and format-version check → root-node resolution → folder-structure walk. It returns before any indexing starts (that is FEAT-003's job).

### 3.2 The C-ABI (the plan's handoff contract for FEAT-001)

`binding/include/pst_abi.h`:

```c
#define PST_ABI_VERSION 1

typedef enum {
    PST_OK              = 0,
    PST_ERR_NOT_A_PST   = 1,
    PST_ERR_IO_MISSING  = 2,
    PST_ERR_IO_PERM     = 3,
    PST_ERR_IO_LOCKED   = 4,
    PST_ERR_UNSUPPORTED = 5,
    PST_ERR_ENCRYPTED   = 6,
    PST_ERR_BAD_STRUCT  = 7,
    PST_ERR_ARG         = 8,
    PST_ERR_INTERNAL    = 9
} pst_error_code;

typedef struct {
    uint64_t id;
    uint64_t parent_id;      /* 0 = no parent (root container) */
    uint32_t depth;
    const char* name;        /* UTF-8, owned by the result */
    uint32_t mail_count;
    uint8_t  provisional;    /* 1 = count may still grow (FEAT-003) */
} pst_folder;

typedef struct {
    pst_error_code  code;
    uint64_t        handle;        /* 0 unless code == PST_OK */
    const pst_folder* folders;     /* contiguous array; NULL on error */
    uint32_t        folder_count;
    uint32_t        mail_estimate;
    uint8_t         flags;         /* bit 0: tree walk truncated */
    const char*     detail;        /* UTF-8 diagnostic or NULL */
} pst_open_result;

pst_error_code pst_open(const char* path, pst_open_result* out);
pst_error_code pst_close(uint64_t handle);
void         pst_result_free(pst_open_result* out);
uint32_t     pst_abi_version(void);
```

**Boundary rules (contract tests assert each one):**

1. `pst_open` never returns without writing `out->code`; a null `out` or null/empty `path` yields `PST_ERR_ARG`, not a crash.
2. No C++ exception and no Rust panic may cross the boundary: the bridge wraps every exported call in `std::panic::catch_unwind` and converts a panic into `PST_ERR_INTERNAL`.
3. Ownership: `folders` and `detail` are valid until `pst_result_free`; the caller must free before the next `pst_open`. Calling `pst_result_free` on an already-freed result is safe (idempotent: fields are zeroed).
4. `pst_close(0)` is a no-op returning `PST_OK`; handles are released exactly once.
5. The bridge contains **no logic**: it marshals, it does not decide. Folder ordering, count semantics and error mapping live in Rust.

**Error enum → German UI message** (the mapping table FEAT-002 will refine for rows 2–7; FEAT-001 must render rows 1 and 9):

| code | cause (plain German, next step included) | owning FR |
|---|---|---|
| `PST_ERR_NOT_A_PST` | "Die Datei ist keine Outlook-PST-Datei. Bitte eine .pst-Datei auswählen." | FR-FILE-003 |
| `PST_ERR_BAD_STRUCT` | "Die Ordnerstruktur der Datei ist nicht lesbar." | FEAT-002 (FR-BROW-007) |
| `PST_ERR_UNSUPPORTED` | "Dieses Dateiformat wird nicht unterstützt (nur Unicode-PST)." | FEAT-002 (TBD-002) |
| `PST_ERR_ENCRYPTED` | "Die Datei ist verschlüsselt oder passwortgeschützt." | FEAT-002 (FR-FILE-004) |
| `PST_ERR_IO_*` | cause-specific: nicht gefunden / kein Zugriff / durch ein anderes Programm gesperrt | FEAT-002 (FR-FILE-008) |
| `PST_ERR_INTERNAL` | "Die Datei konnte nicht gelesen werden. Versuch erneut oder andere Datei wählen." | fallback, NFR-REL-002 |

Strings are externalized (`NFR-USE-002`): the table lives in one header/constant file, layouts must tolerate ~30 % longer English strings.

### 3.3 Index & Search contract (Rust, SQLite)

```rust
// pstcore::index
pub struct FolderStore { /* owns the connection */ }

impl FolderStore {
    pub fn replace_tree(&self, pst_key: &str, tree: &[FolderNode]) -> Result<u32, IndexError>;
    pub fn all_folders(&self, pst_key: &str) -> Result<Vec<FolderRow>, IndexError>;
}
```

- `pst_key` is a stable identity for the opened file: `sha256(normalized_path) ++ file_size_bytes`. It scopes every row so a leftover row from a previously opened PST can never be confused with the current one (the full clear-on-switch is FEAT-003 / FR-BROW-008).
- `replace_tree` is the **only** write path for folders in FEAT-001: it clears the index — every row of other `pst_key` values, then this key's own rows — before inserting the tree in payload order, so re-opening the same file replaces rather than collides (§8 escalation 1).
- `pst_open` returns the tree payload; the shell calls `replace_tree` and renders from the payload, not from SQLite, in FEAT-001 (ADR-004: writes and reads stay decoupled; the tree is small enough to render directly).

### 3.4 Log record for an open attempt

Structured line written to the app-data log (NFR-REL-003, plan §6 foundations):

```
ts=2026-12-14T10:12:03Z event=pst_open outcome=ok path_hash=… folders=14 mail_estimate=4312 elapsed_ms=187
ts=… event=pst_open outcome=error code=1 path_hash=… elapsed_ms=4
```

No path in plain text is logged beyond a hash — mail content never enters the log (NFR-SEC-002, §8.4).

---

## 4. Schema changes

Against the *current* state (no tables). Migration runner: numbered SQL files in `index/migrations/`, applied at first DB open, `PRAGMA foreign_keys = ON`.

**`0001_folders.sql` (up)**

```sql
CREATE TABLE IF NOT EXISTS folders (
    pst_key           TEXT    NOT NULL,
    id                INTEGER NOT NULL,          -- 64-bit PST folder id
    parent_id         INTEGER,                   -- NULL for the root container
    name              TEXT    NOT NULL,
    depth             INTEGER NOT NULL DEFAULT 0,
    mail_count        INTEGER NOT NULL DEFAULT 0,
    count_provisional INTEGER NOT NULL DEFAULT 1,
    indexed_at        TEXT    NOT NULL,
    PRIMARY KEY (pst_key, id)
);

CREATE INDEX IF NOT EXISTS idx_folders_parent  ON folders (pst_key, parent_id);
CREATE INDEX IF NOT EXISTS idx_folders_depth   ON folders (pst_key, depth);
```

**down**

```sql
DROP INDEX IF EXISTS idx_folders_depth;
DROP INDEX IF EXISTS idx_folders_parent;
DROP TABLE IF EXISTS folders;
```

Mapping to the conceptual model: this is the physical table behind the **Index & Search** container's `folders` entity (ADR-003: metadata only, no bodies). No new domain noun is introduced — the folder is already a first-class entity in the architecture's model. No FK on `parent_id`: PST folder ids are 64-bit and the composite primary key makes a self-referencing FK awkward for no benefit; parent existence is validated in `replace_tree` (decision D-003).

The count rule: `mail_count` comes from the folder's item count in its structure block; `count_provisional = 1` because the actual message entries are enumerated only by FEAT-003. The flag is what lets the UI show "≈ 123" honestly (plan §7 provisional-count gap).

---

## 5. Component design

### 5.1 `pstcore::open` (Parser-Core) — replaces the skeleton stub

- `header.rs` — bounded 64-byte read; checks the `PST` signature and the format-version field; anything else is a `PstError`. Files under 512 bytes are `NotAPst`.
- `structure.rs` — root-node resolution and the folder walk: root container → its folder subnodes → each folder's item-count block and its child reference list, recursively. Returns `Vec<FolderNode>` breadth-first, parents before children (this ordering makes the insert and the tree rendering both trivial).
- `read.rs` — the only IO primitive: `read_at(&file, offset, len)`, with `len` capped at 64 KiB. The whole structure walk is capped at 2 MiB of reads and 2 s of elapsed time; hitting either cap sets `OpenFlags::TRUNCATED` and returns the partial tree instead of failing (this is the seam FEAT-002 turns into the "teilweise beschädigt" banner).

The folder display name's exact source block must be pinned empirically against the fixture corpus during implementation (task 4); the design deliberately isolates name extraction in one function so a correction stays localized. MS-PST is documented only by the public spec and real files vary (architecture §11) — the walk is written so unknown subnode classes are skipped, not fatal.

**Read-only guarantee (FR-FILE-006):** `OpenOptions` is constructed with `read(true)` and no other open call exists in the crate; a clippy-style rule plus the immutability test enforce it.

### 5.2 `binding` (Binding-Layer)

`pst_bridge.cpp` mirrors the struct field-by-field and calls `pst_open`/`pst_close` in the Rust crate. `static_assert` on the enum values and a contract test comparing the Rust variant count to the C enum keep the two in sync. No branching logic here.

### 5.3 `shell` (UI-Shell)

- `OpenController::openPst(path)` — the single entry point; both the toolbar "Öffnen" action (native file dialog) and the window's drag & drop handler call it (FR-IF-UI-002 → AC-04). It calls `pst_open`, on success calls `FolderStore::replace_tree`, then hands the payload to the tree model; on error it sets the banner and leaves the tree in the "Kein Postfach geöffnet" state.
- `FolderTreeModel` (QAbstractTreeModel) built from the payload; provisional counts render in `--color-text-muted` at `--text-meta` (design.md §4 Folder tree).
- `StatusBar` shows the PST name and "Indexierung: noch nicht gestartet" (FEAT-003 replaces that text).
- Screens themselves (SCR-DESK-001/002/003 layouts, states, tokens) are **ui-design's half**; the shell here only needs the model/controller wiring and the token-driven style hooks.

### 5.4 Flow

```mermaid
flowchart LR
  u["User: Dialog oder Drag & Drop"] --> oc["OpenController.openPst(path)"]
  oc --> abi["pst_open(path, result)"]
  abi --> hdr["Parser-Core: Header-Prüfung"]
  hdr --> walk["Parser-Core: Struktur-Walk (bounded reads)"]
  walk --> res["OpenOutcome: handle + tree payload"]
  res --> store["FolderStore.replace_tree"]
  res --> model["FolderTreeModel"]
  store --> db["SQLite: folders (migration 0001)"]
  model --> tree["Tree-Region (tokens.json)"]
  oc --> log["Structured log line"]
```

---

## 6. Acceptance criteria

Each is what acceptance-verification will later check.

| AC | Criterion | Cites | How verified |
|---|---|---|---|
| AC-01 | Opening `fixtures/clean.pst` via the file dialog renders the real folder tree, including a nested folder, in the tree region | FR-FILE-001, FR-IF-UI-002, FR-BROW-001, UC-001 1–4 | E2E on the built binary |
| AC-02 | Nested folders appear with correct parent/child relationships and per-folder counts; tree for the nested fixture is complete | FR-BROW-001, UC-001 4 | parser unit test + E2E assertion |
| AC-03 | The tree is visible within 5 s for a fixture PST on reference hardware | NFR-PERF-001 | instrumented E2E timing assertion |
| AC-04 | Dialog and drag & drop reach the identical code path (same controller call, same log record shape) | FR-IF-UI-002 | QTest on OpenController + log inspection |
| AC-05 | The three shell regions are present and styled from `tokens.json` in both light and dark role sets | FR-IF-UI-001, design.md §3 | render demonstration (ui-design owns the screen spec) |
| AC-06 | Opening a non-PST file shows the mapped plain-language banner, the tree stays in the empty state, and the process keeps running with a window | FR-FILE-003, UC-001 3a | contract test + E2E (exit code 0, window open) |
| AC-07 | The opened file is byte-identical and has an unchanged mtime after open and close | FR-FILE-006 | unit test: SHA-256 before/after, mtime compare |
| AC-08 | No exception, abort or unhandled panic crosses the Rust→C boundary for any designed error input | architecture §8.2, NFR-REL-002 (boundary only) | contract tests feeding malformed inputs |
| AC-09 | Structure-only opening of the >1 GB fixture stays under the 1 GB extra-RAM ceiling | NFR-PERF-003 (constraint), ADR-004 | instrumented RSS measurement in the performance test |
| AC-10 | Every open attempt writes exactly one structured log record with outcome, code and elapsed time | NFR-REL-003, plan §6 | log assertion in E2E |
| AC-11 | The build and tests succeed on Ubuntu LTS and Windows runners with no network access and no Microsoft/Outlook dependency | FR-IF-SW-001, NFR-COMP-002 | CI two-target run + no-network gate |
| AC-12 | Parser-Core coverage for the open/structure modules ≥ 80 % | NFR-MNT-001, ADR-008 | `cargo-llvm-cov` CI gate |

**E2E obligation, computed:** the architecture's cross-cutting testing entry (§8.5/ADR-008) names no specific critical flows but mandates a thin E2E suite run against real PST fixtures. UC-001 is FEAT-001's only traced use case, and FEAT-001 demonstrably runs end-to-end (real binary, real fixture, visible tree). Therefore **one E2E journey is owed** (AC-01/03/06), and it must run against real fixtures — not stubs.

**Gold-plating check:** nothing here implements FEAT-002/003/004 behaviour. The enum rows for encrypted/unsupported/inaccessible are defined but their *behaviour and wording polish* is explicitly deferred.

---

## 7. Design decisions (feature-local mini-ADRs)

**D-001 — One contiguous result struct instead of per-node handles.** Driver: ADR-006 demands the thinnest possible binding; a single array plus one free function is the smallest safe surface. Cost: the caller must copy before freeing if it wants to keep data — acceptable, the tree is small.

**D-002 — Composite primary key `(pst_key, id)` rather than bare `id`.** Driver: PST folder ids are only unique within one file; a bare `id` would let a stale row from a previous PST collide before FEAT-003's clear-on-switch exists. Consequence: every query is pst_key-scoped, which FEAT-003/004 inherit.

**D-003 — No foreign key on `parent_id`.** Driver: self-referencing a composite key adds fragility for no gain; the payload is guaranteed parent-first by the walk, and `replace_tree` validates parent presence. Recorded divergence from a naive reading of ADR-003.

**D-004 — `mails` table deferred to FEAT-003.** Driver: designing a table whose columns nobody writes yet is guesswork. Divergence from plan §2's skeleton row, flagged for implementation-planning to reconcile if it wants the skeleton to match.

**D-005 — Counts are provisional by contract, not by accident.** Driver: UC-001 5a/plan §7 require honest "counts grow" behaviour later. The flag makes the UI wording (≈) possible without FEAT-003 existing.

**D-006 — Bounded structure walk (2 MiB read cap, 2 s, 10 000 nodes) with a truncation flag.** Driver: NFR-PERF-001 (5 s) and NFR-PERF-003 (1 GB) are hard ceilings; a runaway walk on a malformed file would break them. Returning a partial tree is better than failing, and it is the hook FEAT-002 will surface as a warning.

**D-007 — Shell renders from the payload, not from SQLite, in FEAT-001.** Driver: ADR-004 decouples indexing from display; the tree is small and already in memory. Writing to SQLite in the same breath keeps the schema and the write path exercised without pretending indexing exists.

---

## 8. Escalations & open items

No escalation reached the schema or the acceptance criteria: the change lives entirely inside the `folders` entity the architecture's Index & Search container already owns (ADR-003). No new entity, no ownership change, no consistency-boundary crossing. The read-only guarantee, error-as-value rule and chunked-read ceiling all trace to existing ADRs.

**Escalation 1 — `replace_tree` semantics (§3.3). Resolved in code.** As written, the only write path deleted rows for *other* `pst_key` values. §5.3 has `openPst` call `replace_tree` on every successful open, and AC-04 opens the same file twice (dialog, then drag & drop), so the second payload collided with `PRIMARY KEY (pst_key, id)`. Demonstrated: `tests/folder_store.rs::replace_tree_is_scoped_to_its_pst_key` (re-replace of one key) and `tests/index_seam.rs` (second write of the same pst). Resolution: the write clears this key's own rows as well — §3.3 amended accordingly; the contract signature, the schema and every acceptance criterion are unchanged. Owner: feature-implementation.

**Escalation 2 — toolbar and status-bar heights have no token entry. Resolved in code.** `docs/design.md` §3 names the toolbar as 48 px and the status bar as 28 px, but `docs/tokens.json` declares no such dimensions, and the design system's rule (design.md §2: UI code reads tokens, never raw values) forbids writing those literals into the shell. Resolution: the shell composes them from declared primitives — toolbar `size.control.height + 2·size.space.xs` (40 + 8), status bar `size.text.micro + 2·size.space.sm` (12 + 16) — exposed as `Tokens::toolbarHeight()`/`Tokens::statusBarHeight()` and asserted live by `shell/tests/test_token_rendering.cpp::heightsComposedFromTokens`, which recomposes the same expression from the token file. No schema, contract or acceptance criterion is affected. If the design-system owner wants these heights normative rather than derived, the fix is a `size.layout` entry in `tokens.json` — that is that owner's change, not this feature's.

Open items the loop cannot resolve alone:

1. **Toolchain gap — resolved on this machine.** `cargo`/`rustc` were available from the start (under `~/.cargo/bin`, not on `PATH`); `cmake` and the Qt 6.10 dev headers now are too, so the shell and its QTest suite compile and run locally (`qmake` still absent — CMake is the build path §5.3 uses). No CI runners exist yet, so that alternative remains unused. Status change only; no design content is affected.
2. **MS-PST offsets and the folder-name source need fixture confirmation.** The public spec is the only reference and real files vary (§11). The design isolates the walk and name extraction so a correction is a one-function change; the first implementation task against real fixtures is where this is settled. Owner: feature-implementation.
3. **Provisional-count wording** (plan §7 gap) is a UI decision, not a technical one; the flag exists, the wording belongs to ui-design.
4. **Skeleton-scope ownership.** Plan §2 says the walking skeleton precedes FEAT-001, but no `docs/features/` or scaffolding notes exist. Task 1 here is the FEAT-001-relevant slice of that skeleton; if project-scaffolding runs separately, its output must match §3/§4 of this design.
