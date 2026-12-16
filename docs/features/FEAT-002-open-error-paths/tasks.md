# FEAT-002 — tasks

Design: `technical-design.md` (§ references below). One task per focused session.
Order is dependency order: schema → fixtures → domain → contract → shell wiring → E2E → verification.

> **Environment prerequisite, current state:** as recorded in FEAT-001 tasks.md — `cargo`/`rustc` via `~/.cargo/bin`, `g++`, CMake, Qt 6.10 dev headers, `QT_QPA_PLATFORM=offscreen` for QTest. `cargo llvm-cov` available for the coverage gate. No CI runners (DEF-001): anything gated on CI is demonstrated locally and recorded, not declared green.

---

- [ ] **1. Migration 0002 and the damage column**
  - **Does:** add `src/index/migrations/0002_folder_damage.sql` (up/down) exactly as design §4; register it in `MIGRATIONS` in `src/index/mod.rs`; give `FolderRow` a `damaged: bool` and have `replace_tree` write it (root and folders alike).
  - **Done when:** the migration applies cleanly up and down against a DB already at 0001 (runner demonstration, both directions); `replace_tree` round-trips a tree where one node has `damaged = true` and `all_folders` returns it with the flag preserved; rows for a different `pst_key` still stay out. *(demonstration for the migration; behaviour tests for the store.)*
  - **Design:** §4, §3.1.
  - **Cites:** FR-FILE-005, architecture §6 (folders entity unchanged — no escalation).

- [ ] **2. Fixture corpus extension**
  - **Does:** extend `tests/fixtures/gen/gen.rs`: emit the recognized Unicode-PST GUID at header bytes 8..24 (so existing fixtures stay clean under the new heuristic); derive `encrypted.pst` (valid magic + version 0x13, foreign GUID) and `damaged.pst` (root resolves, one child NPTR record cut by EOF) from the nested base by byte surgery; regenerate every fixture; document each variant's intended property in `tests/fixtures/README.md`.
  - **Done when:** regeneration is byte-deterministic (existing smoke test still passes on the new generator); `clean.pst`, `nested.pst`, `no-folders.pst` still open `PST_OK` in the current code (proving the GUID emission does not break FEAT-001); every new fixture's property is recorded in the README. *(demonstration — no ceremony test asserting mere existence beyond the regeneration check.)*
  - **Design:** §5, §2 (zero-filled-header divergence), §3.1 stage 3.
  - **Cites:** FR-FILE-004, FR-FILE-005, NFR-MNT-001.

- [ ] **3. Encrypted detection in the header check**
  - **Does:** in `src/open/header.rs`, after the version check, verify bytes 8..24 against the recognized GUID prefixes (§3.1); unknown identity with intact magic → `PstError::Encrypted`.
  - **Done when:** unit tests show `encrypted.pst` → `Encrypted`, `garbage.bin` still → `NotAPst`, an old-version head still → `UnsupportedFormat`, and every GUID-bearing fixture (clean/nested/no-folders/damaged/truncated) is *not* classified `Encrypted` — the heuristic rejects nothing clean (false-positive guard is part of the test, not a footnote). *(behaviour tests in `tests/header_check.rs`.)*
  - **Design:** §3.1, §5, D-101; AC-01, AC-02.
  - **Cites:** FR-FILE-004, UC-001 3b, NFR-REL-002.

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
