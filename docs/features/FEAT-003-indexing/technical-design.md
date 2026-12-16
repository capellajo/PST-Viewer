# FEAT-003 — Hintergrund-Indexierung mit Fortschritt, Abbruch und Dateiwechsel

Feature from plan: FEAT-003 (build sequence 3). Epic: Datei- und Ordnerzugriff.
Implements: FR-FILE-002 (Must), FR-FILE-007 (Must), FR-FILE-009 (Should), FR-BROW-004 (Must), FR-BROW-008 (Should).
Realizes: UC-001 (main step 5, step 8, alt 2a, exception 5b). Screens: SCR-DESK-002, SCR-DESK-003.
Binding NFRs: NFR-PERF-002 (≤ 1 min/GB), NFR-PERF-003 (≤ 1 GB extra RAM).
Realizes: ADR-004 (Indexing-Worker mit Abbruch), extends ADR-003 (Index), ADR-006 (C-ABI).
Status: Draft. Date: 2026-12-16.

## 1 Intent

Turn FEAT-001's synchronous `index_tree_on_open` stub into the architecture's Indexing-Worker: a chunked, background mail-metadata index per open PST, with a live progress readout, a user abort that stops indexing and releases the file, and a file-swap path that closes the current handle and clears the index before opening the next. The folder skeleton is already visible at open (FEAT-001/002); indexing makes counts and mail lists *grow* while it runs ("Partial ist normal", ux-foundations).

## 2 Codebase context

Conventions inherited unchanged from FEAT-001 §2 and FEAT-002 §2: errors are values, never exceptions; deciding logic lives in Rust, the C++ shell mirrors; all file IO through `open::read::open_read_only`/`read_at` with the 64 KiB/call bound; German UI strings centralized in `shell/src/messages.h`; migrations registered in `MIGRATIONS` in `src/index/mod.rs` with `-- up`/`-- down` markers; every ABI export wrapped in `guarded` (catch_unwind → `PST_ERR_INTERNAL`).

Reality the design must conform to (divergences noted where the design changes established behavior):

- `src/abi.rs` (v2): `pst_open` indexes the tree synchronously (`index_tree_on_open`) and marshals folders with `provisional`/`damaged` already in `PstFolderAbi` — the header comment `1 = count may still grow (FEAT-003)` is a live placeholder this feature fills.
- `src/open/mod.rs`: `HANDLES: Mutex<HashMap<PstHandle, File>>`; the handle is registered on open but never read back through the ABI; `open::close(handle)` removes it (handle 0 is a no-op sentinel).
- `shell/src/open_controller.cpp`: `openPst` calls `pst_close` **immediately** after marshalling — FEAT-003 replaces this with handle retention plus a polled worker.
- `shell/src/shell_window.cpp`: the list-pane and detail-pane exist as empty placeholders at `listMin`/`detailMin` (FEAT-001 §"pane skeleton"); the tree pane holds banner pair + placeholder; status bar shows `controller_.statusText()`.
- `shell/src/folder_tree_model.h`: `setFolders` rebuilds the whole flat node payload; incremental growth needs an in-place patch method (no rebuild).
- Current migrations: `0001_folders` (PK `(pst_key, id)`), `0002_folder_damage`. There is **no record walker** in `src/open/structure.rs` — `walk` counts nodes via reference counts only; FEAT-003 adds mail-record enumeration.
- FR-BROW-005 (pagination > 100 mails) is RTM-assigned to FEAT-004; here it serves only as the chunk-size driver (glossary "Chunk").

## 3 Contracts

### 3.1 Handle lifetime (breaking change, compat story in D-111)

A successful `pst_open` returns a handle that stays live until `pst_close`. The worker thread starts inside `pst_open` (after the tree is marshalled) if `PST_INDEX_DB` is set; without the env var the worker never starts and `pst_index_progress` returns `done=1, mails_indexed=0` — the no-op convention of `index_tree_on_open` is preserved.

### 3.2 Worker semantics

- Chunk = 100 mails (D-109): mail records are enumerated per folder in BFS order; each chunk of ≤ 100 records is inserted in one transaction, then the abort flag is checked.
- After each chunk commit, the folder's verified count is written to `folders.mail_count` and `count_provisional` set to 0 when that folder's records are fully enumerated.
- Abort (`pst_index_cancel`): sets `AtomicBool`; the worker stops at the next chunk boundary (latency ≤ one chunk, D-110), exits, and drops its `File` — no half-open handles (ADR-004 consequence). Partial rows remain (D-113).
- Failure inside the worker (SQL error, short read past damage) sets `failed=1` and ends the worker; the open itself is never retroactively failed (FEAT-002 §3 stage order stands).

### 3.3 ABI additions — version 3

```c
#define PST_ABI_VERSION 3

typedef struct pst_progress {
    uint32_t mails_indexed;   /* rows committed so far */
    uint32_t mail_estimate;   /* sum of provisional counts at open */
    uint8_t  done;            /* 1 = finished naturally (or no-op mode) */
    uint8_t  aborted;         /* 1 = user cancelled */
    uint8_t  failed;          /* 1 = indexing errored */
} pst_progress;               /* 16 bytes, pinned by static_assert in the bridge */

typedef struct pst_mail {
    uint64_t       id;
    uint64_t       folder_id;
    const uint8_t *subject;   /* C-strings owned by the result, freed by pst_mail_free */
    const uint8_t *sender;
    const uint8_t *sent_at;
    uint8_t        is_read;
    uint32_t       attachment_count;
    uint64_t       body_offset;
    uint64_t       body_length; /* 0 = body not (yet) readable; FEAT-005 reads on demand */
} pst_mail;

int pst_index_progress(uint64_t handle, pst_progress *out);
int pst_index_cancel(uint64_t handle);
int pst_folder_snapshot(uint64_t handle, pst_folder *out, uint32_t max);
int pst_mail_list(uint64_t handle, uint64_t folder_id, uint32_t offset,
                  uint32_t limit, pst_mail *out, uint32_t *out_count);
void pst_mail_free(pst_mail *mails, uint32_t count);
```

Rules mirroring §3 of FEAT-001/002: every export `guarded`; invalid/zero handle → `PST_ERR_ARG` (8) with detail `"no such handle"`; `pst_index_cancel` on an already-finished worker is a no-op returning `PST_OK`; `limit` capped at 100 in the bridge (chunk/pagination driver, FR-BROW-005 belongs to FEAT-004); `pst_folder_snapshot` re-marshals live `folders` rows (verified counts, provisional flags) in rowid order. The bridge TU (`binding/pst_bridge.cpp`) regenerates with `static_assert(PST_ABI_VERSION == 3)`, `sizeof(pst_progress) == 16`, `sizeof(pst_mail) == 56`, `offsetof(pst_mail, body_length) == 48`.

### 3.4 Shell message rows (messages.h, verbatim German)

- `progressText(indexed, estimate)` → `„Indexierung: X von Y Mails“`; when estimate is 0 → `„Indexierung läuft“`.
- `indexingDone()` → `„Indexierung abgeschlossen“`; `indexingAborted()` → `„Indexierung abgebrochen — Teilindex verfügbar“`; `indexingFailed()` → `„Indexierung fehlgeschlagen“`.
- Status bar composition in `OpenController::statusText()`: file name + readable ratio (FEAT-002) + progress line; on abort/done the progress line becomes the terminal row (no regression to „Indexierung: noch nicht gestartet“ once a worker has run).

## 4 Schema changes

Migrations against the *current* state (0001, 0002 live). This is the physical realization of the Index entity (ADR-003): no new entity, no boundary or ownership change → **no architecture amendment**.

```sql
-- 0003_mail_index — mail metadata table (design §3.2)
-- up
CREATE TABLE IF NOT EXISTS mails (
    id               INTEGER PRIMARY KEY,
    pst_key          TEXT    NOT NULL,
    folder_id        INTEGER NOT NULL,
    subject          TEXT    NOT NULL DEFAULT '',
    sender           TEXT,
    sent_at          TEXT,
    is_read          INTEGER NOT NULL DEFAULT 0,
    attachment_count INTEGER NOT NULL DEFAULT 0,
    body_offset      INTEGER,
    body_length      INTEGER,
    FOREIGN KEY (pst_key, folder_id) REFERENCES folders(pst_key, id) ON DELETE CASCADE
);

CREATE INDEX IF NOT EXISTS idx_mails_folder ON mails (pst_key, folder_id, id);

-- down
DROP INDEX IF EXISTS idx_mails_folder;
DROP TABLE IF EXISTS mails;
```

`FolderStore::purge(pst_key)` (new): deletes the key's `folders` rows; the FK cascade clears `mails` (FR-BROW-008, deployment §7). Bodies are never stored — `body_offset`/`body_length` only, keeping NFR-PERF-003.

## 5 Component design

- **`src/open/records.rs`** (new, parser side): `enumerate_records(file, header, node_id) -> Vec<MailRecord>` — walks a folder's reference table with the bounded `read_at`; stops at the caps; records with short reads are skipped and flag the folder damaged (bit reuse, FEAT-002 §3).
- **`src/index/worker.rs`** (new): owns the chunk loop: for each folder in BFS order enumerate records, insert ≤ 100 per transaction, update counts, check `abort: Arc<AtomicBool>` between chunks; sets `done`/`aborted`/`failed` atomics. Takes the already-registered `File` by move — the registry state becomes `HandleState { worker_join: Option<JoinHandle>, progress: Arc<Progress>, abort: Arc<AtomicBool>, pst_key: String }`.
- **`src/abi.rs`**: v3 exports above; `pst_close` sets abort, joins the worker (join is bounded by chunk size, not by file size), purges the key, removes the handle. File swap in `pst_open`: if a handle already exists for the process, the shell closes it first (§5.3) — Rust does not auto-close on behalf of the UI.
- **`shell/src/open_controller.*`**: retains `handle_`; starts a 250 ms `QTimer` poll (D-114) that calls `pst_index_progress` + `pst_folder_snapshot`; `cancelIndexing()` public method wired to the abort control; `openPst`/`openViaDialog`/`openViaDrop` funnel through `closeCurrent()` (cancel → poll to exit or join on close → `pst_close`) before `pst_open` (FR-FILE-007); on swap the model is cleared before the new open (FR-BROW-008).
- **`shell/src/folder_tree_model.*`**: `applySnapshot(const pst_folder*, uint32_t)` patches counts/provisional/damage in place on the existing node vector, emitting per-node `dataChanged`; never rebuilds the tree.
- **`shell/src/shell_window.cpp`**: progress bar + „Abbrechen“ button in the tree region header area (SCR-DESK-003), object names `index-progress` / `index-cancel`; both hidden once `done || aborted || failed`; styling through tokens only (design-manifest pending in ui-design).

```mermaid
sequenceDiagram
  participant S as Shell (OpenController)
  participant A as ABI (Rust)
  participant W as Worker thread
  participant D as SQLite index
  S->>A: pst_open(path)
  A->>D: index_tree_on_open (sync, FEAT-001)
  A->>W: spawn chunk loop (holds File)
  S->>A: pst_index_progress (250 ms poll)
  W->>D: INSERT chunk (100 mails), update counts
  S->>A: pst_folder_snapshot → model.applySnapshot
  S->>A: pst_index_cancel (user)
  W->>W: stop at chunk boundary, drop File
  S->>A: pst_close(handle) → join + purge
  S->>A: pst_open(next) (swap path)
```

## 6 Acceptance criteria

- **AC-01** (FR-FILE-002, UC-001/5): after `pst_open` of a fixture with > 100 mails, the folder tree is visible while `progress.done == 0`; the progress line shows `X von Y`. *(store/ABI behaviour test + shell QTest.)*
- **AC-02** (FR-BROW-004, UC-001/8): between two snapshots, a folder's count never decreases and `pst_mail_list` returns monotonically more rows until `done`; the model patch updates counts without tree rebuild. *(behaviour tests at store, ABI and model level.)*
- **AC-03** (FR-FILE-009, UC-001/5b): `pst_index_cancel` → `progress.aborted == 1` within one poll cadence; `progress.mails_indexed` frozen afterwards; the worker thread has exited (file handle released — demonstrated by worker exit + fd count); partial rows queryable. *(behaviour tests.)*
- **AC-04** (FR-FILE-007, UC-001/alt 2a): opening a second file after the first: old handle returns `PST_ERR_ARG` on progress query; registry holds exactly one live handle. *(behaviour test.)*
- **AC-05** (FR-BROW-008): swap/close → `purge` leaves zero `folders`/`mails` rows for the key; shell model empty (`emptyTree()` status). *(behaviour tests + shell QTest.)*
- **AC-06** (NFR-PERF-002): indexing `huge.pst` measured locally (DEF-001) ≤ 1 min per GiB; recorded in `docs/features/FEAT-003-indexing/perf-measurement.md` per the FEAT-001 precedent.
- **AC-07** (NFR-PERF-003): peak RSS delta while indexing `huge.pst` ≤ 1 GB; bodies never read (only `body_offset`/`body_length` stored). *(local measurement.)*
- **AC-08** (ADR-006): bridge `static_assert`s pin v3, sizes and offsets; every v3 export panic-safe via `guarded` (probe convention). *(compile + ABI test.)*

## 7 Decisions

- **D-107 — `std::thread` worker, not an async runtime.** Driver: ADR-004 (in-process worker), crate has no async dependency; abort is a plain flag check. Rejected: tokio — dependency weight against NFR-PERF-003. Consequence: join on close is blocking but bounded by chunk size.
- **D-108 — the folder tree stays synchronously indexed at open; only mail metadata is backgrounded.** Driver: FR-FILE-002 ("already-read folders available"), tree is bounded (10 000-node cap). Rejected: async tree too — delays first paint for no gain. Consequence: FEAT-001's `index_tree_on_open` remains as-is.
- **D-109 — chunk = 100 mails per transaction.** Driver: glossary "Chunk" and FR-BROW-005's pagination size (FEAT-004) make the growth cadence visible and aligned. Consequence: cancel latency ≤ 100 mails.
- **D-110 — abort is checked only between chunks, never mid-read.** Driver: bounded `read_at` already makes mid-chunk states safe; no half-open handles. Consequence: ADR-004's "clean cancellation" requirement met at chunk granularity.
- **D-111 — handle lifetime changes from auto-close to open-until-close (breaking change to FEAT-001 §3 usage).** Driver: FR-FILE-007/009 need a live handle to cancel/close. Compat story: all consumers are in-repo and rebuilt together; ABI version 3 forces the bridge rebuild (FEAT-002 D-103 precedent).
- **D-112 — progress state lives in the handle registry as atomics, not in SQLite.** Driver: transient runtime state; NFR-PERF-003 keeps DB metadata-only. Consequence: a crash mid-index leaves the DB consistent per chunk commit.
- **D-113 — abort leaves the partial index; clearing happens only on close/replace.** Driver: FR-FILE-009 releases *resources*, not data; FR-BROW-008 scopes clearing to close/replace; "Partial ist normal" (ux-foundations). Consequence: aborted trees remain browsable (AC-03).
- **D-114 — 250 ms shell QTimer polling, no Rust→Qt callback ABI.** Driver: ADR-006 thin-bridge rule; 4 Hz is ample for a progress bar. Consequence: UI never starves the worker (poll is a cheap read).
- **D-115 — swap sequence in OpenController: cancel → join → `pst_close` → `pst_open`.** Driver: FR-FILE-007/008 order: old file must be fully released and cleared before the new tree loads. Consequence: no two live handles ever.
- **D-116 — mail enumeration reads the item table through the walk outcome, not a raw offset.** Driver: design §5's `enumerate_records(file, header, node_id)` signature does not match the actual walk — the NAFR `item_table_ref` sits at absolute offset 536, and the table header (16 bytes: `record_count` u64, `stride` u64 = 104) is only reachable via the structure walk. The walk outcome therefore surfaces `item_table_ref`; the slice start for a folder comes from the NPTR node's reserved u32 at offset 28 (index of the first record). Records are 104 bytes: {folder_id u64, class u64 = 20, subject/sender UTF-16LE, body_offset/body_length u64, sent_at ticks u64, is_read, attachment_count}. A 100-record chunk is 10 400 bytes ≤ the 64 KiB `read_at` bound (D-109 stays coherent). Unknown `folder_id` → skip; short read or wrong class → skip and mark the folder damaged (FEAT-002 bit). Consequence: record parsing is pinned to the fixture format the generator produces, not to an imagined offset.
- **D-117 — `FolderStore` switches from `RefCell<Connection>` to `Mutex<Connection>`.** Driver: the worker and shell-side snapshot queries share one handle-bound store; `RefCell` is not thread-safe and rusqlite's default busy timeout is 0 (SQLITE_BUSY under concurrent access). Consequence: `Mutex` serializes the two access paths; no connection pooling (NFR-PERF-003).
- **D-118 — §3.3's size prose contradicts LP64 alignment; layout is pinned by measurement.** Driver: §3.3 states `sizeof(pst_progress) == 16` and `sizeof(pst_mail) == 56` with `offsetof(pst_mail, body_length) == 48`. A gcc-measured C program over §3.3's exact field list proves this cannot hold on LP64: `pst_progress` is 4+4+1+1+1 = 11 bytes → padded to **12**, not 16; in `pst_mail` the pointers sit at 16/24/32, `is_read` at 40, `attachment_count` at 44, `body_offset` at 48, and `body_length` (8-byte aligned) lands at **56**, making the struct **64** bytes. Decision: implement the field list exactly as §3.3 writes it and pin the *measured* values (`12`, `64`, `offsetof(body_length) == 56`) in the bridge `static_assert`s and `tests/abi_layout.rs`; the shell reads fields, never assumes struct sizes. Consequence: header, Rust mirror and assertions share one measured truth; the deviation is numeric, not structural.

## 8 Escalations & open items

- No architecture amendment: worker and progress are ADR-004's existing entity, realized physically here.
- `huge.pst` fixture nodes are all unreachable (FEAT-001 §perf note): AC-06/AC-07 measure walk + chunk-commit throughput on it, but the mail-row count will be small; the perf line remains honest — flagged in perf-measurement.md rather than faked.
- ui-design is done (ui-design.md, manifest SCR-DESK-003 `loading` supplement): the progress strip uses `--color-info` fill on `--color-info-soft` track, „Abbrechen" is a plain-text button at 40 px visual / 44 px hit (U-014); the indeterminate-bar exception is pinned to `mail_estimate == 0` (U-012). The „Indexierung" vs design §4's „Indizierung läuft" wording conflict is routed to the amendment path (U-015, mirroring U-008).
- DEF-001 (no CI): AC-06/AC-07 measured locally only.
