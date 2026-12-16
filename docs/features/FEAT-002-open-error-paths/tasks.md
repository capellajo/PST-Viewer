# FEAT-002 — tasks

Design: `technical-design.md` (§ references below). One task per focused session.
Order is dependency order: schema → fixtures → domain → contract → shell wiring → E2E → verification.

> **Environment prerequisite, current state:** as recorded in FEAT-001 tasks.md — `cargo`/`rustc` via `~/.cargo/bin`, `g++`, CMake, Qt 6.10 dev headers, `QT_QPA_PLATFORM=offscreen` for QTest. `cargo llvm-cov` available for the coverage gate. No CI runners (DEF-001): anything gated on CI is demonstrated locally and recorded, not declared green.

---

- [x] **1. Migration 0002 and the damage column**
  - **Does:** add `src/index/migrations/0002_folder_damage.sql` (up/down) exactly as design §4; register it in `MIGRATIONS` in `src/index/mod.rs`; give `FolderRow` a `damaged: bool` and have `replace_tree` write it (root and folders alike).
  - **Done when:** the migration applies cleanly up and down against a DB already at 0001 (runner demonstration, both directions); `replace_tree` round-trips a tree where one node has `damaged = true` and `all_folders` returns it with the flag preserved; rows for a different `pst_key` still stay out. *(demonstration for the migration; behaviour tests for the store.)*
  - **Demonstration (run, not asserted):** `tests/folder_store.rs` — `migration_0002_applies_on_top_of_a_database_already_at_0001` seeds a raw connection with 0001's up half plus a `schema_migrations` row for number 1 and a pre-0002 folder row, then `FolderStore::open` applies only 0002: the legacy row reads back `damaged == false` (DEFAULT 0), the bookkeeping table reads `vec![1, 2]`, and a 3-node tree round-trips with flags `vec![true, false, true]` (`rows[2].name == "Versteckt"`) while the `legacy-key` rows are still invisible to the new key. `rollback_removes_the_damage_column_and_reopening_restores_it` proves the down direction — the runner walks `MIGRATIONS.iter().rev()`, so 0002's `DROP COLUMN` runs while `folders` still exists (forward order would fail with "no such table: folders"); after rollback `sqlite_master` has no `folders` table, and re-opening re-applies both and restores `vec![true, false, true]`. `the_0002_down_half_drops_only_the_damage_column` runs 0002's down half in isolation: `all_folders` then errors (`IndexError::Sql`, the column is gone) while a projection of the surviving columns still returns all three rows, the damaged one intact (`"Versteckt | 2 | 1 | 1 |…"`). `cargo test` green (folder_store 9/0, header_check 12, structure_walk 7, gen_fixtures_smoke 2, index_seam 1, open_read_only 1); `cargo clippy --all-targets` clean; `make -C binding run` → `ABI contract: 30 passed, 0 failed`.
  - **Design-consistent enabling step (not an escalation):** `replace_tree` takes `&[crate::open::FolderNode]`, so writing the column (this task's "Does") requires `FolderNode` to carry it — `pub damaged: bool` was added in T1 as a *field only* (2 construction sites in `src/open/structure.rs`, 11 fixture literals in the tests set it to `false`); the damage-setting semantics stay in T5 per D-105. §4's "root and folders alike" is honoured: the root container node (id 0) has the column too.
  - **Design:** §4, §3.1.
  - **Cites:** FR-FILE-005, architecture §6 (folders entity unchanged — no escalation).

- [x] **2. Fixture corpus extension**
  - **Does:** extend `tests/fixtures/gen/gen.rs`: emit the recognized Unicode-PST GUID at header bytes 8..24 (so existing fixtures stay clean under the new heuristic); derive `encrypted.pst` (valid magic + version 0x13, foreign GUID) and `damaged.pst` (root resolves, one child NPTR record cut by EOF) from the nested base by byte surgery; regenerate every fixture; document each variant's intended property in `tests/fixtures/README.md`.
  - **Done when:** regeneration is byte-deterministic (existing smoke test still passes on the new generator); `clean.pst`, `nested.pst`, `no-folders.pst` still open `PST_OK` in the current code (proving the GUID emission does not break FEAT-001); every new fixture's property is recorded in the README. *(demonstration — no ceremony test asserting mere existence beyond the regeneration check.)*
  - **Design:** §5, §2 (zero-filled-header divergence), §3.1 stage 3.
  - **Cites:** FR-FILE-004, FR-FILE-005, NFR-MNT-001.
  - **Demonstration (run, not asserted):**
    - *Determinism:* the generator was run twice into separate directories (`/tmp/gen-a`, `/tmp/gen-b`) and `diff -r` reported no difference; the committed corpus then matched a fresh generation byte-for-byte via `gen_fixtures_smoke::regeneration_is_byte_identical` (2 passed, 0 failed — the other test is the structural guard below).
    - *GUID emission (§2 divergence closed):* every clean fixture now carries `B8 06` at bytes 8..24, with one pad byte at offset 7 so the 16-byte GUID lands exactly at the documented offset (the u32 version field ends at byte 7). `encrypted.pst` is the nested base with `D0 41 03 2A …` written over those same bytes — magic and version 0x13 untouched.
    - *Sizes after regeneration:* clean 848, nested 1104, truncated 848, garbage.bin 4096, no-folders 592, encrypted 1104, damaged 1000. (`huge.pst` only appears with `--huge`; absent from the corpus check.)
    - *FEAT-001 unaffected:* after regeneration `header_check` (12 passed) still opens `clean.pst` and `nested.pst` as `PST_OK`, and `structure_walk` (7 passed) still walks `nested.pst` to the expected tree and `no-folders.pst` to a root-only tree. `folder_store` 9 passed, `index_seam` 1, `open_read_only` 1, `abi_layout` 3 — full suite green; `cargo clippy --all-targets` emitted no warnings.
    - *`damaged.pst` surgery:* the cut is at 1000, chosen from the layout arithmetic rather than guessed — folder blocks start at 592 with stride 128, so Sent's NPTR is 976..1008 (not 1008, which is its child-list offset). At 1000 exactly one record is clipped: Postfach's child list at 624 still names Inbox (720, whole block) and Sent (976), Archive's NPTR (848..880) and child list (880..928) are intact, and Sent's NPTR reads 24 of 32 bytes with its `btree_ref` (1008) past EOF. The smoke test pins these facts (`u64_at(976) == 4`, `u64_at(984) == 1008`, `len == 1000`), so T5 has a fixture whose partial tree and single unresolved child reference are provable, not assumed.
  - **Design-consistent detail (not an escalation):** README gained the two new rows and the layout section now documents the header GUID; `tests/folder_store.rs` (T1) passes the synthetic size `1240` to `pst_key("tests/fixtures/damaged.pst", …)` for a hand-built key. `pst_key` only hashes path + size and never reads the file, so the stale size is cosmetic and no assertion about the fixture is weakened — recorded here so the T5/T9 pass can reconcile it.

- [x] **3. Encrypted detection in the header check**
  - **Does:** in `src/open/header.rs`, after the version check, verify bytes 8..24 against the recognized GUID prefixes (§3.1); unknown identity with intact magic → `PstError::Encrypted`.
  - **Done when:** unit tests show `encrypted.pst` → `Encrypted`, `garbage.bin` still → `NotAPst`, an old-version head still → `UnsupportedFormat`, and every GUID-bearing fixture (clean/nested/no-folders/damaged/truncated) is *not* classified `Encrypted` — the heuristic rejects nothing clean (false-positive guard is part of the test, not a footnote). *(behaviour tests in `tests/header_check.rs`.)*
  - **Design:** §3.1, §5, D-101; AC-01, AC-02.
  - **Cites:** FR-FILE-004, UC-001 3b, NFR-REL-002.
  - **Demonstration (run, not asserted):** five new behaviour tests in `tests/header_check.rs` (suite now 17 passed, 0 failed):
    - *AC-01:* `encrypted_fixture_is_classified_encrypted` — `encrypted.pst` (magic `PST`, version 0x13, foreign GUID `D0 41 03 2A …`) → `PstError::Encrypted`.
    - *§2 divergence closed:* `a_head_with_no_format_guid_at_all_reads_as_encrypted` — a copy of `clean.pst` with bytes 8..24 zero-filled, i.e. exactly the pre-T2 fixture shape §2 warned about, is reported `Encrypted`. This is the expected consequence of the heuristic, not a regression: the corpus was regenerated in T2 so no real fixture has that shape.
    - *Stage order held (§3.1):* `the_guid_check_only_runs_after_magic_and_version_pass` — `garbage.bin` with a full 16-byte foreign GUID planted in the GUID window still → `NotAPst`; `clean.pst` with `bytes[3] = 0x09` *and* the foreign GUID still → `UnsupportedFormat`. The GUID never gets a chance to outrank the earlier stages.
    - *D-101 alias:* `the_ansi_guid_alias_is_not_flagged_encrypted` — `clean.pst` with `47 F0` at 8..9 opens `PST_OK` (belt-and-braces path; real ANSI heads are caught one stage earlier by the version check).
    - *AC-02 false-positive guard:* `no_clean_fixture_is_false_positive_encrypted` loops over clean/nested/no-folders/damaged/truncated, asserts `check_header` returns `Ok` with version 0x13 and that `open()` never yields `Encrypted` — panics naming the actual error if one does.
    - Full suite green: header_check 17, structure_walk 7, folder_store 9, gen_fixtures_smoke 2, index_seam 1, open_read_only 1, abi_layout 3; `cargo clippy --all-targets` clean; `make -C binding run` → `ABI contract: 30 passed, 0 failed`.
  - **Design-consistent fix (not an escalation):** `structure_walk::build_chain_fixture` (the synthetic 12 000-folder head used by the node-cap test) wrote `PST` + version and then zero-filled to 512, so under the new stage-3 heuristic its own head tripped `Encrypted` and the cap test failed at `check_header`. The synthetic head now emits the same pad byte at 7 and `B8 06` at 8..9 as `gen/gen.rs`, which is exactly what §2/§5 require of any fixture the walk is asked to read. No assertion was relaxed: the cap test still asserts bit 0 set and exactly `NODE_CAP` nodes.

- [ ] **4. Lock probe and the three IO causes**
  - **Does:** in `src/open/read.rs`, after a successful read-only open, probe an exclusive advisory lock (`libc::flock(fd, LOCK_EX | LOCK_NB)`); `EWOULDBLOCK`/`EBUSY` → `IoLocked`. Add the `libc` dependency. `map_io_error` keeps NotFound/PermissionDenied mapping.
  - **Done when:** unit tests over a missing path → `IoMissing`; a fixture with mode 000 → `IoPermission`; a fixture held under an external `flock` (taken in the test via the same libc call) → `IoLocked`; a normally opened fixture still returns OK and the probe never writes to the file (SHA-256 + mtime identical before/after, the FEAT-001 AC-07 guarantee holds). *(behaviour tests; probe is read-open + advisory only per D-102.)*
  - **Design:** §3.1 stage 2, §5, D-102; AC-05.
  - **Cites:** FR-FILE-008, UC-001 3d, FR-FILE-006 (read-only guarantee).

- [ ] **5. Damage semantics in the walk**
  - **Does:** in `src/open/structure.rs`, separate the two causes currently conflated on bit 0: cap hits set `OpenFlags::TRUNCATED` (bit 0, semantics narrowed per D-103); short reads and unusable records set `OpenFlags::DAMAGED` (bit 1) and mark the parent folder `damaged = true` (§3.1, D-105); add `DAMAGED = OpenFlags(2)` and `FolderNode.damaged`. Pin the FR-BROW-007 contract: unresolvable root → `BadStructure`; zero folders → `PST_OK` with `total_folders == 0`.
  - **Done when:** `damaged.pst` yields a partial tree, bit 1 set, bit 0 clear, and the node with the unresolved child reference flagged; `huge.pst` (cap) sets bit 0 only, bit 1 clear; `truncated.pst` (short read) now sets bit 1 — the FEAT-001 assertions that read bit 0 on it are updated to the new semantics (design-consistent narrowing, D-103, recorded in this task's notes); `no-folders.pst` opens OK with 0 folders; garbage/encrypted/damaged fixtures never panic. *(demonstrated in `tests/structure_walk.rs` + an added panic-guard test.)*
  - **Design:** §3.1, §5, D-103, D-105, D-106; AC-03, AC-04, AC-06, AC-07.
  - **Cites:** FR-FILE-005, FR-BROW-007, UC-001 3c/4b, NFR-REL-002.

- [ ] **6. ABI amendment and contract tests**
  - **Does:** `binding/include/pst_abi.h`: `pst_folder` gains `uint8_t damaged;` after `provisional`; flags bit 1 documented as damaged; `PST_ABI_VERSION` 1 → 2. Mirror in `src/abi.rs`; update `binding/tests/abi_contract.cpp` expectations.
  - **Done when:** `cargo test` `tests/abi_layout.rs` pins the new struct size/offsets and asserts version 2; the C contract suite runs green: `damaged.pst` → flags bit 1 set, per-folder damaged bytes matching the Rust tree; `encrypted.pst` → `PST_ERR_ENCRYPTED`, `folders == NULL`, no crash; `pst_close(0)` and double-free behaviour unchanged; enum variant count still 9 (`static_assert` passes). *(demonstration: `make -C binding run` named checks, as in FEAT-001 T5.)*
  - **Design:** §3.2, D-103; AC-01, AC-07, AC-09.
  - **Cites:** ADR-006, NFR-REL-002 (boundary), FR-FILE-004/005.

- [ ] **7. Shell wiring: message rows, banner logic, damage surfacing**
  - **Does:** `shell/src/messages.h`: add verbatim German rows for codes 2–4 (§3.3) and `damagedWarning()`; `bannerFor` maps 2/3/4; `warningFor` gains the damaged case. `OpenController`: bit 1 → damaged banner alongside the partial tree, status bar „X von Y Ordnern lesbar“; `FolderTreeModel` exposes a `damaged` role for the tree view. *The visual marker's final look is ui-design's half (SCR-DESK-001/003); this task supplies the wiring it binds to.*
  - **Done when:** QTest shows: missing/unreadable/locked fixtures each produce their own banner row string (not the row-1 fallback); `damaged.pst` opens (no error banner) with the damaged warning shown and the flagged node observable in the model role; `encrypted.pst` shows the encrypted banner and the window survives; code 8 still falls back to row 1 (D-104 pinned by a test). *(behaviour tests at controller level.)*
  - **Design:** §3.3, §5, D-104; AC-01, AC-03, AC-05, AC-06, AC-09.
  - **Cites:** FR-FILE-004, FR-FILE-005, FR-FILE-008, FR-BROW-007, NFR-USE-002, NFR-REL-002.

- [ ] **8. E2E extension: UC-001 exception paths on the real binary**
  - **Does:** extend `shell/tests/e2e_journey.cpp` (existing automation seam: `PST_E2E_SHOT`/`PST_E2E_HOLD`/argv fixture) to run UC-001 exception paths 3b, 3c, 3d through the real `pstshell`: `encrypted.pst`, `damaged.pst`, and a locked fixture. *(E2E is owed: UC-001 is in architecture §6.1 critical flows.)*
  - **Done when:** ctest green with the new journeys: encrypted → banner pixels + window survives (exit 0 after hold); damaged → partial tree pixels *and* warning banner, exit 0; locked → ioLocked banner row, window survives. Windows-side execution deferred as in FEAT-001 (no runners, DEF-001) — the journey is headless and target-independent. *(demonstration: `ctest --test-dir shell/build` run counts, as in FEAT-001 T8.)*
  - **Design:** §6 AC-01/03/05/07, E2E-obligation note.
  - **Cites:** UC-001 exception 3b/3c/3d; NFR-REL-002.

- [ ] **9. Verification pass**
  - **Does:** re-run every suite (Rust, ABI contract, shell QTest, ctest), measure the coverage gate on `open/header.rs`, `open/read.rs`, `open/structure.rs`, compute AC-by-AC against observed behaviour, and check §8 open items are still honestly recorded.
  - **Done when:** all tasks above checked; coverage ≥ 80 % regions/lines on the new open-path code (measured locally with `cargo llvm-cov`; CI half unmeasurable until DEF-001 — recorded, not declared); every AC in §6 has an observed demonstration or is written into `docs/defects.md`; clippy clean; no WIP markers. *(demonstration: run outputs recorded here.)*
  - **Design:** §6, §8.
  - **Cites:** all traced FRs; NFR-MNT-001, ADR-008.
