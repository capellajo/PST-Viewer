//! T1 done-when: the fixture corpus regenerates byte-identically, and the
//! committed fixtures carry the structural properties the parser will rely on.
//! FEAT-002 T2 extends the coverage to the two new error-path variants.
//! FEAT-003 T2 adds `mails.pst` and pins its item-table arithmetic (D-116):
//! the NAFR item-table reference, the 16-byte header, and the record index
//! every NPTR carries at offset 28.

use std::fs;
use std::path::Path;
use std::process::Command;

const FIXTURES: &str =
    "clean.pst nested.pst truncated.pst garbage.bin no-folders.pst encrypted.pst damaged.pst \
     mails.pst bulk.pst";

// Where the generator puts the mail item table, per D-116: directly after the
// last folder block (592 + 4 * 128 for a four-folder fixture).
const ITEM_TABLE_AT: usize = 592 + 4 * 128; // 1104
const FOLDER_BLOCK: usize = 128;
const RECORD_STRIDE: usize = 104;
const READ_BOUND: usize = 64 * 1024; // the `read_at` bound a chunk must fit in (D-109)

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
        .arg("--bulk")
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

    // bulk.pst (FEAT-003 T7): the fixture whose 200 000 records / 2000 chunks
    // make the chunk cadence span several 250 ms polls.
    let bulk_base = Path::new(env!("CARGO_MANIFEST_DIR")).join("tests/fixtures");
    let bulk = fs::read(bulk_base.join("bulk.pst")).expect("bulk.pst");
    let table = u64_at(&bulk, 536) as usize;
    assert_eq!(
        u64_at(&bulk, table) as usize,
        200_000,
        "bulk.pst carries exactly 200 000 records (2000 chunks, D-109)"
    );
    assert_eq!(u64_at(&bulk, table + 8) as usize, RECORD_STRIDE, "bulk.pst stride");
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

    // FEAT-003 T2: the FEAT-001/002 fixtures keep item_table_ref = 0, so their
    // folder counts stay provisional estimates and their bytes are unchanged.
    for name in ["clean.pst", "nested.pst", "truncated.pst", "no-folders.pst", "damaged.pst"] {
        let head = fs::read(base.join(name)).expect(name);
        assert_eq!(u64_at(&head, 536), 0, "{name} carries no item table");
        if name != "no-folders.pst" {
            assert_eq!(
                u32_at(&head, 592 + 28),
                0,
                "{name}'s first NPTR has no record index"
            );
        }
    }
}

#[test]
fn mails_fixture_pins_the_item_table_arithmetic() {
    let base = Path::new(env!("CARGO_MANIFEST_DIR")).join("tests/fixtures");
    let mails = fs::read(base.join("mails.pst")).expect("mails.pst");

    // D-116: the NAFR u64 at absolute 536 is the item-table reference.
    let table = u64_at(&mails, 536) as usize;
    assert_eq!(table, ITEM_TABLE_AT, "item_table_ref sits after the folder blocks");

    // 16-byte header: record_count, stride
    let record_count = u64_at(&mails, table) as usize;
    let stride = u64_at(&mails, table + 8) as usize;
    assert_eq!(record_count, 250, "mails.pst holds 250 mail records");
    assert_eq!(stride, RECORD_STRIDE, "record stride is 104 bytes (D-116)");

    // Chunk arithmetic the worker is built on (D-109): 250 records -> 100/100/50,
    // and a 100-record slice stays inside the 64 KiB read bound.
    assert_eq!(record_count / 100, 2, "two full chunks plus one partial");
    assert_eq!(record_count % 100, 50, "the third chunk is half full");
    assert!(
        100 * stride <= READ_BOUND,
        "a 100-record chunk is {} bytes, inside the {READ_BOUND} B read bound",
        100 * stride
    );

    // Each NPTR's reserved u32 at offset 28 names its first record, and that
    // record really belongs to that folder: 100 / 100 / 50 / 0.
    // start index and record count per folder, in walk order
    let layout = [(0u32, 100u32), (100, 100), (200, 50), (250, 0)];
    for (i, &(expected, count)) in layout.iter().enumerate() {
        let nptr = 592 + FOLDER_BLOCK * i;
        assert_eq!(u64_at(&mails, nptr), (i + 1) as u64, "folder {i} NPTR id");
        let start = u32_at(&mails, nptr + 28) as usize;
        assert_eq!(start, expected as usize, "folder {i} record index at NPTR offset 28");
        assert_eq!(
            u32_at(&mails, nptr + 24),
            count,
            "NPTR item_count at 24 is the slice length the record index starts"
        );
        assert_eq!(
            start + count as usize,
            if i + 1 < layout.len() {
                layout[i + 1].0 as usize
            } else {
                record_count
            },
            "folder {i}'s slice ends where the next folder's starts"
        );
        if start < record_count {
            let rec = table + 16 + start * stride;
            assert_eq!(
                u64_at(&mails, rec),
                (i + 1) as u64,
                "the record at index {start} carries folder id {}",
                i + 1
            );
            assert_eq!(u64_at(&mails, rec + 8), 20, "records are class 20 (mail items)");
        }
    }

    // Every folder_id in the table is one the walk finds, and the last record's
    // body sits inside the zero padding that the file actually contains.
    let file_len = mails.len();
    for rec in 0..record_count {
        let at = table + 16 + rec * stride;
        let folder_id = u64_at(&mails, at);
        assert!(
            (1..=4).contains(&folder_id),
            "record {rec} references folder {folder_id}, which is not in the tree"
        );
        // record layout (D-116): 0 folder_id, 8 class, 16 subject (32 B),
        // 48 sender (24 B), 72 body_offset, 80 body_length, 88 sent_at,
        // 96 is_read, 100 attachment_count
        let body_offset = u64_at(&mails, at + 72) as usize;
        let body_length = u64_at(&mails, at + 80) as usize;
        assert!(
            body_offset + body_length <= mails.len(),
            "record {rec} body at {body_offset}+{body_length} falls past EOF ({file_len})"
        );
        assert!(
            mails[body_offset..body_offset + body_length]
                .iter()
                .all(|&b| b == 0),
            "record {rec} body bytes are the zero padding the indexer never reads"
        );
    }

    // The whole table is inside the file, and the padding after it is zero.
    assert!(
        table + 16 + record_count * stride <= mails.len(),
        "the record table ends inside mails.pst"
    );
    assert_eq!(mails.len(), 35_184, "mails.pst size as documented in the README");
}
