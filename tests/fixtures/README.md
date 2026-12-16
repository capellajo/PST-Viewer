# Fixture corpus (FEAT-001 tasks.md T1, extended by FEAT-002 tasks.md T2)

All fixtures are emitted by `tests/fixtures/gen/gen.rs` (bin `gen-fixtures`)
and are byte-identical on every regeneration — the format is fully specified
in that file's doc comment and pinned by `tests/gen_fixtures_smoke.rs`.

Regenerate:

```sh
cargo run --quiet --bin gen-fixtures            # writes into tests/fixtures/
cargo run --quiet --bin gen-fixtures -- --out /tmp/fixtures --huge
```

The generator is a **simplified MS-PST subset**, not a real Outlook file:
technical-design §8 open item 2 defers the exact real-world offsets to
empirical pinning in task 4, so the parser (header.rs / structure.rs) is
built against exactly this layout. Little-endian throughout.

| fixture | bytes | property it tests |
|---|---|---|
| `clean.pst` | 848 | two-level tree: Postfach (d0, 5 mails) → Gelöschte (d1, 2). Well-formed, no flags. |
| `nested.pst` | 1104 | ≥2 levels: Postfach (d0, 10) → Inbox (d1, 4) → Archive (d2, 3), Sent (d1, 2). Breadth-first order check. |
| `truncated.pst` | 848 | nested.pst cut at the end of Inbox's name record. Postfach and Inbox resolve; Archive's and Sent's NPTRs fall past EOF → partial tree + `TRUNCATED` flag, no panic. |
| `garbage.bin` | 4096 | deterministic non-PST bytes (`(i*7+13) % 256`) → header signature mismatch → `PST_ERR_NOT_A_PST`. |
| `no-folders.pst` | 592 | valid header + NAFR, root container with no children → empty tree, `total_folders == 0` (D-106: valid, not an error). |
| `encrypted.pst` | 1104 | nested.pst with a **foreign** format GUID at bytes 8..24; magic and version 0x13 intact → header check answers `PST_ERR_ENCRYPTED` (D-101), not `NotAPst`. |
| `damaged.pst` | 1000 | nested.pst cut at 1000: root, Postfach, Inbox and Archive resolve; Sent's NPTR (976..1008) is clipped to 24 of 32 bytes → partial tree, `DAMAGED` flag, and Postfach carries `damaged = true` (D-105). |
| `huge.pst` | 1 GiB + 4 KiB | `--huge` only; nested.pst zero-padded. For the T9 perf gate (>1 GB, open < 5 s). Generated on demand, gitignored. |

Layout offsets (from `gen.rs`, all confirmed by hexdump):

- header @0 (512 B): `PST` + u32 version `0x13` + one pad byte + 16 B format
  GUID at bytes 8..24 (recognized Unicode-PST prefix `B8 06 …` on every clean
  fixture — without it the zero-filled heads would read as encrypted, §2
  divergence note)
- NAFR @512 (32 B): id, refcount, pad, `root_btree_ref = 544`, pad
- root container @544 (48 B class-3 node); its child slots hold the top-level
  folders' NPTR offsets (0 = absent)
- folder `i` @ `592 + 128*i`: NPTR (32 B) + class-3 child list (48 B) +
  class-10 name record (48 B, UTF-16LE, max 12 code units)
