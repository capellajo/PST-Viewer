# FEAT-003 — Performance measurement: background indexing (T8)

**Reference hardware:** Intel Core Ultra 7 270K Plus, 24 CPUs, 60 GiB RAM, Linux 7.0.0-48-generic (same machine as the FEAT-001 measurement).
**Fixtures:** `tests/fixtures/huge.pst` — 1 073 745 920 bytes (≈ 1.02 GiB), the >1 GiB variant of §5.1; `tests/fixtures/bulk.pst` — 27 201 184 bytes, 200 000 records in the NAFR item table (2 000 chunks), added in this feature precisely because the chunk cadence is otherwise unobservable (see the caveat at the end).

**Method (run, not asserted):** the real `pstshell` through the automation seam (`PST_DATA_DIR`, fixture as `argv[1]`, `PST_E2E_SHOT_TERMINAL` quits as soon as the controller reports a terminal index state). Peak RSS is the whole-process high-water mark from `/usr/bin/time -v` (`Maximum resident set size`), three reps per fixture; the baseline is the same binary opened with no fixture, which subtracts the fixed Qt window footprint. Indexing elapsed is read from the env-gated state trace (`PST_E2E_TRACE`), which timestamps the first tick at which `done=1` — i.e. open → last chunk committed, including Qt startup and first paint.

**Numbers (every run exited 0):**

| Fixture | Indexing finished at | Records committed | Chunk commits | Peak RSS (3 reps) | Process wall time |
|---|---|---|---|---|---|
| baseline, no fixture | — | — | — | 70 660 / 71 240 / 70 356 kB | 0.08 s |
| `nested.pst` (tree only) | t = 243 ms | 0 (no item table reached) | 0 | 74 528 / 75 348 / 74 300 kB | 0.09 s |
| `mails.pst` | t = 244 ms | 250 | 3 | 74 728 / 74 824 / 74 600 kB | 0.09 s |
| `huge.pst` (1.02 GiB) | t = 260 / 239 / 259 ms | 10 000 | 100 | 77 148 / 75 484 / 77 748 kB | 0.35–0.69 s |
| `bulk.pst` (200 000 records) | t = 500 ms | 200 000 | 2 000 | 76 508 / 76 936 / 76 960 kB | 0.09–0.10 s |

**AC-06 (NFR-PERF-002, ≤ 1 min per GiB):** indexing the 1.02 GiB `huge.pst` completes **≈ 0.25 s** after open — roughly **240×** inside the bound. Chunk-commit throughput is measured separately on the 200 000-record fixture: 2 000 transactions of 100 rows each commit within ~500 ms, i.e. ~4 000 chunk commits per second. The §3.4 open record reports `elapsed_ms=0` for both files, because the bounded walk (≤ 2 MiB read, §5.1) never touches the rest of the file.

**AC-07 (NFR-PERF-003, ≤ 1 GB extra RAM):** peak RSS while indexing `huge.pst` averages 76.8 MB against a 70.8 MB baseline — **≈ 6 MB extra**, two orders of magnitude below the ceiling. The 1 GiB file is never mapped: reads are bounded `read_at` slices (≤ 64 KiB per chunk, D-109/D-116), and mail bodies are never fetched — `open/records.rs` records `body_offset`/`body_length` only, pinned by `bodies_are_never_read_only_offsets_are_recorded`. The worker's in-flight buffer is one 100-record chunk (10 400 bytes) at a time; progress counters live in the handle registry as atomics (D-112), not in SQLite.

**Honesty about the fixture (technical-design §8):** `huge.pst`'s padding region contains no reachable NAFR nodes, so its item table holds only 10 000 records (verified: the trace reports `estimate=10000`, `indexed=10000`). AC-06 therefore measures the *file-size* side of the criterion on a genuinely >1 GiB file and the *record-throughput* side on `bulk.pst`. Both are far inside the bounds, so the conclusion does not depend on that split — but the split is real and is not hidden.

**Observation on observability (recorded, not a contract change):** with the 250 ms poll cadence (D-114), a mid-index strip is physically paintable only when indexing spans more than one poll. `mails.pst` (250 records) and `huge.pst` (10 000 records) both reach `done` at the first poll (t ≈ 244 ms and t ≈ 239–260 ms), so the E2E partial-bar journey uses `bulk.pst`, whose ~500 ms indexing window gives several determinate partial states. This is why `gen-fixtures --bulk` exists.

**Caveats:** all figures are local (DEF-001 — no CI runners, no Windows machine); peak RSS is the whole-process high-water mark, so "extra" is the fixture peak minus the baseline peak. Reps were run back-to-back on an idle machine; the trace timestamps are steady-clock relative to the observer start, which is a few milliseconds after the open.
