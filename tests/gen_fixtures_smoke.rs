//! T1 done-when: the fixture corpus regenerates byte-identically, and the
//! committed fixtures carry the structural properties the parser will rely on.
//! FEAT-002 T2 extends the coverage to the two new error-path variants.

use std::fs;
use std::path::Path;
use std::process::Command;

const FIXTURES: &str =
    "clean.pst nested.pst truncated.pst garbage.bin no-folders.pst encrypted.pst damaged.pst";

fn u64_at(bytes: &[u8], off: usize) -> u64 {
    let mut b = [0u8; 8];
    b.copy_from_slice(&bytes[off..off + 8]);
    u64::from_le_bytes(b)
}

fn u32_at(bytes: &[u8], off: usize) -> u32 {
    let mut b = [0u8; 4];
    b.copy_from_slice(&bytes[off..off + 4]);
    u32::from_le_bytes(b)
}

fn generate(out: &Path) {
    let status = Command::new(env!("CARGO_BIN_EXE_gen-fixtures"))
        .arg("--out")
        .arg(out)
        .status()
        .expect("fixture generator ran");
    assert!(status.success(), "gen-fixtures exited non-zero");
}

#[test]
fn regeneration_is_byte_identical() {
    let dir = std::env::temp_dir().join("pst-fixture-smoke");
    fs::create_dir_all(&dir).expect("temp dir");
    generate(&dir);

    for name in FIXTURES.split_whitespace() {
        let committed = Path::new(env!("CARGO_MANIFEST_DIR")).join("tests/fixtures").join(name);
        let regenerated = dir.join(name);
        let a = fs::read(&committed).unwrap_or_else(|e| panic!("committed fixture {name}: {e}"));
        let b = fs::read(&regenerated).unwrap_or_else(|e| panic!("regenerated {name}: {e}"));
        assert_eq!(a, b, "{name} is not reproducible byte-for-byte");
    }

    // huge.pst is opt-in only (gitignored; built for the T9 perf gate)
    assert!(
        !dir.join("huge.pst").exists(),
        "huge.pst must not appear without --huge"
    );
}

#[test]
fn committed_fixtures_have_their_documented_structure() {
    let base = Path::new(env!("CARGO_MANIFEST_DIR")).join("tests/fixtures");
    let nested = fs::read(base.join("nested.pst")).expect("nested.pst");
    let truncated = fs::read(base.join("truncated.pst")).expect("truncated.pst");
    let garbage = fs::read(base.join("garbage.bin")).expect("garbage.bin");

    // header signature and version
    assert_eq!(&nested[..3], b"PST", "nested.pst header signature");
    assert_eq!(&truncated[..3], b"PST", "truncated.pst keeps a valid header");
    assert_ne!(&garbage[..3], b"PST", "garbage.bin must fail the header check");

    // NAFR root_btree_ref points at the root container (544), whose first
    // child slot is the first folder block (592)
    assert_eq!(u64_at(&nested, 512 + 16), 544, "NAFR root_btree_ref");
    assert_eq!(u64_at(&nested, 544 + 24), 592, "root container child0");

    // folder 0's NPTR agrees with where the bytes actually are
    assert_eq!(u64_at(&nested, 592), 1, "folder 0 NPTR id");
    assert_eq!(u64_at(&nested, 592 + 8), 624, "folder 0 btree_ref");
    assert_eq!(u64_at(&nested, 592 + 16), 672, "folder 0 name_ref");

    // truncation cuts exactly after Inbox's name record: 848 bytes, and
    // Archive's NPTR (offset 848) is beyond EOF
    assert_eq!(truncated.len(), 848, "truncated.pst size");

    // FEAT-002 T2: every PST fixture now carries the recognized Unicode-PST
    // GUID at bytes 8..24, so the encrypted heuristic (§3.1 stage 3) has no
    // clean file to false-positive on.
    let encrypted = fs::read(base.join("encrypted.pst")).expect("encrypted.pst");
    let damaged = fs::read(base.join("damaged.pst")).expect("damaged.pst");
    for name in ["clean.pst", "nested.pst", "truncated.pst", "no-folders.pst"] {
        let head = fs::read(base.join(name)).expect(name);
        assert_eq!(
            &head[8..10],
            &[0xB8, 0x06],
            "{name} carries the recognized GUID prefix"
        );
    }

    // encrypted.pst: magic and version intact, identity foreign
    assert_eq!(&encrypted[..3], b"PST", "encrypted.pst keeps a valid signature");
    assert_eq!(
        u32_at(&encrypted, 3),
        0x0000_0013,
        "encrypted.pst reports the supported version"
    );
    assert_ne!(&encrypted[8..10], &[0xB8, 0x06], "encrypted.pst GUID is foreign");

    // damaged.pst: the root container resolves, Postfach, Inbox and Archive read
    // whole, and exactly one child reference — Sent's NPTR at 976 — is cut by
    // EOF, so the walk loses one folder and can flag its parent
    assert_eq!(damaged.len(), 1000, "damaged.pst size");
    assert_eq!(u64_at(&damaged, 512 + 16), 544, "damaged.pst root_btree_ref");
    assert_eq!(u64_at(&damaged, 544 + 24), 592, "damaged.pst root child0 (Postfach)");
    assert_eq!(u64_at(&damaged, 624 + 24), 720, "Postfach lists Inbox (whole block)");
    assert_eq!(u64_at(&damaged, 624 + 32), 976, "Postfach still lists Sent (cut record)");
    assert_eq!(u64_at(&damaged, 848), 3, "Archive's NPTR (848..880) is fully inside");
    assert_eq!(u64_at(&damaged, 848 + 8), 880, "Archive's child list is fully inside");
    assert!(
        damaged.len() < 976 + 32,
        "Sent's NPTR at 976 is cut by EOF -> exactly one short read"
    );
    assert!(
        damaged.len() >= 976,
        "the cut lands inside Sent's NPTR, not before it"
    );
    assert_eq!(u64_at(&damaged, 976), 4, "Sent's surviving NPTR id");
    assert_eq!(u64_at(&damaged, 976 + 8), 1008, "Sent's btree_ref lies past EOF");
}
