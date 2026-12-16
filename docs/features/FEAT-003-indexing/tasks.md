# FEAT-003 — tasks

Design: `technical-design.md` (§ references below), `ui-design.md`. One task per focused session.
Order is dependency order: schema → fixtures → record enumeration → worker → contract → shell wiring → E2E → verification.

> **Environment prerequisite, current state:** as recorded in FEAT-001/FEAT-002 tasks.md — `cargo`/`rustc` via `~/.cargo/bin`, `g++`, CMake, Qt 6.10 dev headers, `QT_QPA_PLATFORM=offscreen` for QTest. `cargo llvm-cov` available for the coverage gate. No CI runners (DEF-001): anything gated on CI is demonstrated locally and recorded, not declared green.

---

- [x] **1. Migration 0003, purge, and the store's thread safety**
  - **Does:** add `src/index/migrations/0003_mail_index.sql` (up/down) exactly as design §4; register it in `MIGRATIONS`; add `FolderStore::insert_mail_chunk` (one transaction per 100-record chunk, D-109) and `FolderStore::update_count(pst_key, folder_id, count, provisional)`; implement `FolderStore::purge(pst_key)` (delete the key's `folders` rows; FK cascade clears `mails`, §4); replace `RefCell<Connection>` with `Mutex<Connection>` (D-117).
  - **Done when:** the migration applies cleanly up and down on a DB already at 0002 (runner demonstration, both directions); a 100-row chunk round-trips into `mails` and the FK rejects a row whose `(pst_key, folder_id)` has no folder; `purge` on one key empties that key's `folders` and `mails` while a second key's rows survive (cascade proven by row counts, not asserted); `update_count` never decreases a count; the store is callable from two threads simultaneously without `SQLITE_BUSY` (a spawned thread inserts while the main thread queries). *(demonstration for the migration; behaviour tests for the store.)*
  - **Demonstration (run, not asserted):** `cargo test --test folder_store` → **14 passed, 0 failed**; the five new cases ran:
    - `migration_0003_applies_on_top_of_a_database_already_at_0002 ... ok` — the DB is seeded by hand with the 0001 and 0002 up halves plus their bookkeeping rows and a folder row, then opened: applied = `[1, 2, 3]`, `insert_mail_chunk` writes 5 rows against the pre-existing folder, `rollback()` drops `mails` (`sqlite_master` no longer lists it, `mail_count` returns `Err(IndexError::Sql(_))`), reopening re-applies.
    - `a_hundred_row_chunk_round_trips_and_orphans_are_rejected ... ok` — 100 rows in one call, `mail_count == 100`; a chunk with `folder_id = 999` returns `Err(IndexError::Sql(_))` (`SQLITE_CONSTRAINT_FOREIGNKEY`, extended code 787) and the count stays 100 — the whole chunk is one transaction (D-109).
    - `purge_cascades_to_mails_and_spares_the_other_key ... ok` — `purge(key_a)` returns 100 (the cascade count), key A's `folders` and `mails` are empty, key B's folder row and its 10 mails survive.
    - `update_count_only_grows_and_round_trips_the_provisional_flag ... ok` — 5, then an offer of 3 leaves 7… i.e. 5 → 3 rejected → 7 accepted; flag ends `false`.
    - `one_connection_serves_the_worker_and_the_shell_at_once ... ok` — a spawned thread commits five 100-row chunks while the main thread polls `all_folders`/`mail_count` every 5 ms; no `SQLITE_BUSY`, no borrow panic, every observation monotonic, final count 500 (D-117).
    - Full suite after the refactor: `cargo test` → **50 passed, 0 failed** (was 45); `cargo clippy --all-targets` → clean.
  - **Design:** §4, §5, D-112, D-117.
  - **Cites:** FR-FILE-002, FR-BROW-004, FR-FILE-009 (purge on close), architecture §6 (mails entity — no escalation).
  - **Side effect found while running it (recorded, not papered over):** foreign keys are enforced on the store's connection, so `replace_tree`'s `DELETE FROM folders WHERE pst_key != ?1` (§3.3) already cascades into `mails`. That is the right semantics for "opening a file replaces the index", but it means a second key's rows cannot be seeded through `replace_tree` before the first key's mails exist — the purge test seeds key B's folder row directly to avoid measuring a cascade that `replace_tree` already performed.

- [ ] **2. Fixture corpus extension: enumerable mail records**
  - **Does:** extend `tests/fixtures/gen/gen.rs` so fixtures carry a real NAFR item table per D-116: `item_table_ref` at absolute offset 536, 16-byte header {record_count u64, stride u64 = 104}; NPTR nodes carry the reserved u32 at offset 28 naming the index of their first record; emit mail records with `folder_id` matching a walked folder and class 20. Add `mails.pst` with > 100 mails (≥ 250, spread so at least one folder crosses a chunk boundary) and give `--huge` a real item table with mail bodies parked in the zero padding. Document the format and each variant's intended property in `tests/fixtures/README.md`.
  - **Done when:** regeneration is byte-deterministic (two runs diff clean); every FEAT-001/FEAT-002 fixture still opens with unchanged codes, flags and folder counts (the corpus check re-runs, not re-written); `mails.pst`'s record_count and chunk arithmetic are pinned in the README (250 records × 104 bytes; a 100-record slice = 10 400 bytes ≤ the 64 KiB `read_at` bound); the NPTR record index of each folder is derivable from the generated bytes. *(demonstration — no ceremony test asserting mere existence beyond the regeneration check.)*
  - **Demonstration (run, not asserted):** *(fill with run outputs when the task completes.)*
  - **Design:** §4, §5, D-109, D-116.
  - **Cites:** NFR-MNT-001, FR-FILE-002, AC-01, AC-02.
  - **Design-consistent detail to pin:** design §5 names `enumerate_records(file, header, node_id)`; the walk outcome must surface `item_table_ref` and the NPTR slice start (offset 28) for that signature to work at all — this task makes the bytes match the contract.

- [ ] **3. Record enumeration in the open layer**
  - **Does:** add `src/open/records.rs`: `enumerate_records(file, header, node_id) -> Vec<MailRecord>` per design §5 — slice start from the NPTR reserved field, 104-byte records (D-116); unknown `folder_id` → skip; short read or wrong class → skip and mark the folder damaged (FEAT-002 bit); bodies are never read, only `body_offset`/`body_length` recorded (NFR-PERF-003, AC-07).
  - **Done when:** on `mails.pst` the root-adjacent folders enumerate the expected counts across chunk boundaries (e.g. a 250-record table yields 100/100/50 slices for three folders); a record with a foreign `folder_id` is skipped, not stored; a deliberately clipped table marks the folder damaged instead of panicking; a mail whose body bytes lie in the zero padding is enumerated with a correct `body_offset`/`body_length` while the file is never read past its record slice. *(behaviour tests in `tests/record_enumeration.rs`.)*
  - **Demonstration (run, not asserted):** *(fill with run outputs when the task completes.)*
  - **Design:** §5, D-109, D-110, D-116; AC-01, AC-02.
  - **Cites:** FR-FILE-002, FR-BROW-004, NFR-PERF-003, FR-FILE-006 (read-only guarantee).

- [ ] **4. Background worker and handle registry**
  - **Does:** add `src/index/worker.rs` spawning a `std::thread` inside `pst_open` when `PST_INDEX_DB` is set (D-107); registry entry becomes `HandleState { file, worker_join: Option<JoinHandle>, progress: Arc<Progress>, abort: Arc<AtomicBool>, pst_key }`; worker loops over folders, reads 100-record chunks, commits one transaction per chunk (D-109), checks `abort` only between chunks (D-110), sets `done`/`aborted`/`failed`; `pst_close` sets abort, joins, purges, removes the handle; the handle stays live until close (D-111 — breaking change to FEAT-001 usage, ABI v3 forces the rebuild, D-111 compat story).
  - **Done when:** after `pst_open` of `mails.pst` with an index DB, `progress.done == 0` immediately while `pst_folder_snapshot` already returns the tree (D-108); counts grow monotonically and never decrease (AC-02); `pst_index_cancel` flips `aborted` within one chunk, `mails_indexed` freezes, and the worker thread has exited (join returns); a second `pst_open` after `pst_close` of the first leaves exactly one live handle (AC-04); `pst_close` purges so no `folders`/`mails` rows remain for the key (AC-05); cancel on an already-finished worker is a no-op `PST_OK`; the worker never panics across the corpus — a worker error surfaces as `failed` (AC-07). *(behaviour tests at store/worker level plus a panic-guard test.)*
  - **Demonstration (run, not asserted):** *(fill with run outputs when the task completes.)*
  - **Design:** §3.3, §5, D-107, D-108, D-109, D-110, D-111, D-112, D-113; AC-01, AC-02, AC-03, AC-04, AC-05.
  - **Cites:** FR-FILE-002, FR-FILE-007, FR-FILE-009, FR-BROW-004, FR-BROW-008, NFR-PERF-003, ADR-004.

- [ ] **5. ABI v3: progress, snapshot and mail-list exports**
  - **Does:** `binding/include/pst_abi.h`: `PST_ABI_VERSION` 2 → 3; add `pst_progress` (16 bytes) and `pst_mail` (56 bytes, `offsetof(body_length) == 48`) per §3.3; declare `pst_index_progress`, `pst_index_cancel`, `pst_folder_snapshot`, `pst_mail_list`, `pst_mail_free`. Mirror in `src/abi.rs` (all exports `guarded`; invalid/zero handle → `PST_ERR_ARG` with detail `"no such handle"`; cancel on finished worker → no-op `PST_OK`; `limit` capped at 100). Bridge: `static_assert`s for version, `sizeof(pst_progress) == 16`, `sizeof(pst_mail) == 56`, `offsetof(pst_mail, body_length) == 48` (rule 5: asserts only, no logic).
  - **Done when:** `tests/abi_layout.rs` pins the new sizes/offsets and asserts version 3; the C contract suite runs green: progress after `pst_open` of `mails.pst` shows `done == 0` with a nonzero estimate; snapshot after indexing returns all four counts; `pst_mail_list(handle, folder, 0, 100, …)` returns ≤ 100 rows with `out_count` matching and `pst_mail_free` releasing them; `pst_index_progress(0, …)` → `PST_ERR_ARG`; FEAT-002 checks still pass unchanged (no contract silently weakened). *(demonstration: `make -C binding run` named checks, as in FEAT-001/FEAT-002 T5/T6.)*
  - **Demonstration (run, not asserted):** *(fill with run outputs when the task completes.)*
  - **Design:** §3.3, D-111; AC-08.
  - **Cites:** ADR-006, NFR-REL-002, FR-FILE-002, FR-FILE-009.

- [ ] **6. Shell wiring: progress strip, „Abbrechen", swap funnel**
  - **Does:** `OpenController` keeps the handle open across the session; 250 ms `QTimer` polls `pst_index_progress` (D-114) while `!done && !aborted && !failed`; `shell_window.cpp` renders the determinate progress strip in the tree-region header (object names `index-progress`, `index-cancel`, hidden once terminal) and „Abbrechen" wired to `pst_index_cancel`; `FolderTreeModel::applySnapshot` patches counts in place, never rebuilds; `closeCurrent()` funnel (cancel → join → `pst_close` → clear model) before every `pst_open` (D-115); status bar carries the §3.4 terminal row once the worker ran; styling through tokens only, per ui-design U-012–U-014 (info fill on info-soft track; indeterminate bar only when `mail_estimate == 0`; „Abbrechen" 40 px visual / 44 px hit).
  - **Done when:** QTest shows: opening `mails.pst` with an index DB first paints the strip (bar fill < 100 % at the first poll, terminal row absent); after indexing completes the strip and button are gone and `indexingDone()` appears in the status line; `index-progress`/`index-cancel` are not visible in the terminal state; opening a second file clears the model before the new tree loads (FR-BROW-008) and the first handle is gone (AC-04); clicking „Abbrechen" hides the strip and puts `indexingAborted()` in the status line while the already-indexed tree stays browsable (D-113); the QSS contains no raw hex (NFR-USE-002). *(behaviour tests at controller and model level.)*
  - **Demonstration (run, not asserted):** *(fill with run outputs when the task completes.)*
  - **Design:** §3.3, §3.4, §5, D-111, D-113, D-114, D-115; AC-01, AC-02, AC-04, AC-05.
  - **Cites:** FR-FILE-002, FR-FILE-007, FR-FILE-009, FR-BROW-004, FR-BROW-008, NFR-USE-002; ui-design SCR-DESK-003/002 supplements.

- [ ] **7. E2E extension: UC-001 indexing journeys on the real binary**
  - **Does:** extend `shell/tests/e2e_journey.cpp` with the FEAT-003 journeys through the real `pstshell`: (a) open `mails.pst` with an index DB, hold, observe the progress strip pixels mid-index (determinate fill, info tint), then completion; (b) abort mid-index via the real `index-cancel` button press, observe the aborted status line and a still-painted partial tree; (c) swap: open `nested.pst`, then `clean.pst` through the real file-open path, assert the old model is cleared before the new rows appear (FR-BROW-008) and no two handles live. *(E2E is owed: UC-001 indexing is in architecture §6.1 critical flows.)*
  - **Done when:** ctest green with the new journeys; the mid-index strip is proven by painted info-tint runs with a partial bar, not by a status string; the abort journey proves terminal-state pixels (no strip, warning status ink); the swap journey proves empty-before-load through the status/model counts in the log. Windows-side execution deferred as in FEAT-001/FEAT-002 (no runners, DEF-001). *(demonstration: `ctest --test-dir shell/build` run counts.)*
  - **Demonstration (run, not asserted):** *(fill with run outputs when the task completes.)*
  - **Design:** §6 AC-01/02/03/04/05, E2E-obligation note.
  - **Cites:** UC-001 (5, 5b, alt 2a), FR-FILE-002/007/009, FR-BROW-004/008.

- [ ] **8. Verification pass**
  - **Does:** re-run every suite (Rust, ABI contract, shell QTest, ctest), measure the coverage gate on `index/mod.rs`, `index/worker.rs`, `open/records.rs`, compute AC-by-AC against observed behaviour, write `docs/features/FEAT-003-indexing/perf-measurement.md` (AC-06: `huge.pst` walk + chunk-commit timing locally; AC-07: peak RSS delta locally, honest about unreachable nodes per §8), and fill the RTM `_TBD_` verification cells for FR-FILE-002/007/009, FR-BROW-004/008, NFR-PERF-002/003.
  - **Done when:** all tasks above checked; coverage ≥ 80 % regions/lines on the three new files (measured locally; CI half unmeasurable until DEF-001 — recorded, not declared); every AC in §6 has an observed demonstration or is written into `docs/defects.md`; clippy clean; no WIP markers; RTM cells for this feature no longer read `_TBD_`. *(demonstration: run outputs recorded here.)*
  - **Demonstration (run, not asserted):** *(fill with run outputs when the task completes.)*
  - **Design:** §6, §8.
  - **Cites:** all traced FRs; NFR-MNT-001, NFR-PERF-002, NFR-PERF-003, ADR-008.
