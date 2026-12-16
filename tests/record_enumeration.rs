//! FEAT-003 T3 — done-when for mail record enumeration (design §5, D-116,
//! D-109; AC-01/AC-02; FR-FILE-002, FR-BROW-004, NFR-PERF-003, FR-FILE-006).
//!
//! Observed runs pinned here:
//! - `mails.pst`: the walk surfaces the item table (1104, 250 records, stride
//!   104) and each folder's slice; the slices enumerate 100/100/50/0 across a
//!   chunk boundary with per-scan byte counts 10 400/10 400/5 200/0.
//! - A record whose `folder_id` names a folder the walk did not produce is
//!   skipped, not stored, and not counted as damage.
//! - A deliberately clipped table (file ends inside a slice) marks the folder
//!   damaged, yields the whole records that are present, and does not panic.
//! - A copy with the body region cut off still enumerates all 250 records with
//!   their `body_offset`/`body_length` intact: enumeration reads only the
//!   record slice, never body bytes (26 000 bytes, nothing past table end).
//! - A declared stride other than 104 is untrustworthy: damaged, no records.
//! - The mail-less fixtures expose no table at all.

use pstcore::open::{
    header,
    read,
    records,
    structure,
};
use std::fs;
use std::path::{Path, PathBuf};

// Layout pinned by tests/fixtures/gen/gen.rs and tests/gen_fixtures_smoke.rs.
const TABLE_OFFSET: usize = 1104;
const RECORDS_START: usize = 1120; // TABLE_OFFSET + 16-byte header
const RECORD_COUNT: usize = 250;
const RECORD_SIZE: usize = 104;
const TABLE_END: usize = RECORDS_START + RECORD_COUNT * RECORD_SIZE; // 27 120
// Bodies sit in the zero padding directly after the table (gen.rs).
const BODY_BASE: u64 = 27_120;

fn fixture(name: &str) -> PathBuf {
    PathBuf::from(env!("CARGO_MANIFEST_DIR"))
        .join("tests/fixtures")
        .join(name)
}

fn temp_path(tag: &str, name: &str) -> PathBuf {
    let dir = std::env::temp_dir().join(format!("pstcore-t3-{tag}"));
    fs::create_dir_all(&dir).expect("temp dir");
    dir.join(name)
}

/// Write a copy of `mails.pst` with bytes replaced at `at`, or the file clipped.
fn mutated_fixture(
    tag: &str,
    at: usize,
    replacement: &[u8],
    truncate_at: Option<usize>,
) -> PathBuf {
    let path = temp_path(tag, "mails.pst");
    let mut bytes = fs::read(fixture("mails.pst")).expect("fixture readable");
    if !replacement.is_empty() {
        bytes[at..at + replacement.len()].copy_from_slice(replacement);
    }
    if let Some(end) = truncate_at {
        bytes.truncate(end);
    }
    fs::write(&path, bytes).expect("write mutated fixture");
    path
}

fn walk_of(path: &Path) -> structure::WalkOutcome {
    let mut file = read::open_read_only(path.to_str().expect("utf-8 path"))
        .expect("fixture opens read-only");
    let info = header::check_header(&mut file).expect("header accepted");
    structure::walk(&mut file, &info).expect("walk completes")
}

/// Enumerate one folder slice from the walk outcome on a fresh handle.
fn scan_folder(
    path: &Path,
    table: &records::ItemTable,
    folder_id: u64,
    slice: structure::FolderSlice,
) -> records::FolderScan {
    let mut file = read::open_read_only(path.to_str().expect("utf-8 path"))
        .expect("fixture opens read-only");
    records::enumerate_records(&mut file, table, folder_id, slice.record_start, slice.record_count)
        .expect("enumeration returns Ok (short reads are damage, not errors)")
}

#[test]
fn walk_surfaces_item_table_and_folder_slices() {
    let walk = walk_of(&fixture("mails.pst"));
    let table = walk.item_table.expect("mails.pst carries an item table");
    assert_eq!(table.offset, TABLE_OFFSET as u64);
    assert_eq!(table.record_count, RECORD_COUNT as u64);
    assert_eq!(table.stride, RECORD_SIZE as u64);

    // Four folders: Postfach (1) 0..100, Inbox (2) 100..200, Archive (3)
    // 200..250, Sent (4) 250.. — start equals the count, slice empty.
    let expected = [
        (1u64, 0u32, 100u32),
        (2, 100, 100),
        (3, 200, 50),
        (4, 250, 0),
    ];
    for (id, start, count) in expected {
        let slice = walk.folder_slices.get(&id).expect("slice for every walked folder");
        assert_eq!(*slice, structure::FolderSlice { record_start: start, record_count: count });
    }
    // The 16-byte table header read must not be misread as damage.
    assert!(!walk.flags.contains(pstcore::open::OpenFlags::DAMAGED));
    assert!(!walk.flags.contains(pstcore::open::OpenFlags::TRUNCATED));
}

#[test]
fn slices_enumerate_across_the_chunk_boundary() {
    let path = fixture("mails.pst");
    let walk = walk_of(&path);
    let table = walk.item_table.expect("table present");

    // Postfach: one full chunk of 100 records = 10 400 bytes.
    let postfach = scan_folder(&path, &table, 1, *walk.folder_slices.get(&1).unwrap());
    assert_eq!(postfach.records.len(), 100);
    assert_eq!(postfach.bytes_read, 100 * 104);
    assert!(!postfach.damaged);
    assert_eq!(postfach.records[0].subject, "Mail 0");
    assert_eq!(postfach.records[0].sender, "sender0");
    assert_eq!(postfach.records[99].subject, "Mail 99");

    // Inbox: second full chunk, starts exactly at the chunk boundary.
    let inbox = scan_folder(&path, &table, 2, *walk.folder_slices.get(&2).unwrap());
    assert_eq!(inbox.records.len(), 100);
    assert_eq!(inbox.bytes_read, 100 * 104);
    assert_eq!(inbox.records[0].subject, "Mail 100");

    // Archive: the partial 50-record chunk crossing the 100-record boundary.
    let archive = scan_folder(&path, &table, 3, *walk.folder_slices.get(&3).unwrap());
    assert_eq!(archive.records.len(), 50);
    assert_eq!(archive.bytes_read, 50 * 104);
    assert_eq!(archive.records[0].subject, "Mail 200");
    assert_eq!(archive.records[49].subject, "Mail 249");

    // Sent: start == record_count → empty slice, zero bytes, no damage.
    let sent = scan_folder(&path, &table, 4, *walk.folder_slices.get(&4).unwrap());
    assert!(sent.records.is_empty());
    assert_eq!(sent.bytes_read, 0);
    assert!(!sent.damaged);

    // Field extraction on the partial chunk: read flag and attachment count.
    let rec = &archive.records[4]; // global record 204: is_read 204%2=0, attachments 204%3=0
    assert_eq!(rec.is_read, 204 % 2 != 0);
    assert_eq!(rec.attachment_count, (204 % 3) as u32);
    assert_eq!(rec.body_length, 24);
    assert_eq!(rec.body_offset, BODY_BASE + 204 * 32);
    assert!(rec.sent_at > 0);
}

#[test]
fn foreign_folder_id_record_is_skipped_not_stored() {
    // Point record 0's folder_id at a folder the walk never produced (999).
    let path = mutated_fixture("foreign", RECORDS_START, &999u64.to_le_bytes(), None);
    let walk = walk_of(&path);
    let table = walk.item_table.expect("table present");
    let scan = scan_folder(&path, &table, 1, *walk.folder_slices.get(&1).unwrap());

    assert_eq!(scan.records.len(), 99, "the foreign record is skipped");
    assert_eq!(scan.records[0].subject, "Mail 1");
    assert!(scan.records.iter().all(|r| r.folder_id == 1));
    // Skipping is not damage (D-116).
    assert!(!scan.damaged);
    assert!(!walk.flags.contains(pstcore::open::OpenFlags::DAMAGED));
}

#[test]
fn clipped_table_marks_folder_damaged_without_panicking() {
    // Clip the file 25 records into the Archive slice: 1120 + 225*104 = 24 520.
    let path = mutated_fixture("clipped", 0, &[], Some(RECORDS_START + 225 * RECORD_SIZE));
    let walk = walk_of(&path);
    let table = walk.item_table.expect("table header still readable");

    let archive = scan_folder(&path, &table, 3, *walk.folder_slices.get(&3).unwrap());
    assert!(archive.damaged, "slice ends inside the file");
    assert_eq!(archive.records.len(), 25, "only whole records are parsed");
    assert_eq!(archive.bytes_read, 25 * 104);
    assert_eq!(archive.records[0].subject, "Mail 200");
    assert_eq!(archive.records[24].subject, "Mail 224");

    // Slices that still lie completely inside the clipped file are unaffected.
    let postfach = scan_folder(&path, &table, 1, *walk.folder_slices.get(&1).unwrap());
    let inbox = scan_folder(&path, &table, 2, *walk.folder_slices.get(&2).unwrap());
    assert_eq!(postfach.records.len(), 100);
    assert_eq!(inbox.records.len(), 100);
    assert!(!postfach.damaged && !inbox.damaged);
}

#[test]
fn bodies_are_never_read_only_offsets_are_recorded() {
    // Cut the file exactly at the table end: every body (27 104..35 184) is
    // gone, yet enumeration must still succeed for all 250 records because it
    // never touches body bytes (NFR-PERF-003, FR-FILE-006).
    let path = mutated_fixture("nobodies", 0, &[], Some(TABLE_END));
    let walk = walk_of(&path);
    let table = walk.item_table.expect("table header still readable");

    let mut total_records = 0;
    let mut total_bytes = 0;
    for id in [1u64, 2, 3] {
        let slice = *walk.folder_slices.get(&id).unwrap();
        let scan = scan_folder(&path, &table, id, slice);
        assert_eq!(scan.records.len(), slice.record_count as usize);
        assert!(!scan.damaged);
        total_records += scan.records.len();
        total_bytes += scan.bytes_read;
    }
    assert_eq!(total_records, RECORD_COUNT);
    assert_eq!(total_bytes, (RECORD_COUNT * RECORD_SIZE) as u64, "exactly the record slice was read");

    // The recorded body positions point past the (truncated) file — proof the
    // bodies were never fetched, only their coordinates stored.
    let archive = scan_folder(&path, &table, 3, *walk.folder_slices.get(&3).unwrap());
    let farthest = &archive.records[49];
    assert_eq!(farthest.body_offset, BODY_BASE + 249 * 32);
    assert_eq!(farthest.body_length, 24);
    assert!(farthest.body_offset + farthest.body_length > TABLE_END as u64);
}

#[test]
fn unusable_stride_is_damaged_not_garbage() {
    let path = fixture("mails.pst");
    let table = records::ItemTable {
        offset: TABLE_OFFSET as u64,
        record_count: RECORD_COUNT as u64,
        stride: 128, // declared stride does not match the 104-byte format
    };
    let mut file = read::open_read_only(path.to_str().expect("utf-8 path")).expect("open");
    let scan = records::enumerate_records(&mut file, &table, 1, 0, 100).expect("Ok");
    assert!(scan.damaged);
    assert!(scan.records.is_empty());
    assert_eq!(scan.bytes_read, 0, "nothing is read when the stride is untrustworthy");
}

#[test]
fn mail_less_fixtures_expose_no_table() {
    for name in ["clean.pst", "nested.pst"] {
        let walk = walk_of(&fixture(name));
        assert!(walk.item_table.is_none(), "{name} has no item table reference");
        // The root container is not an NPTR node, so it has no slice: exactly
        // one slice per real folder.
        assert_eq!(walk.folder_slices.len(), walk.tree.len() - 1, "one slice per folder node");
        // NPTR still advertises a count, but there is no table to start from:
        // every slice reports record_start 0 and must never be enumerated.
        for node in walk.tree.iter().filter(|n| n.id != 0) {
            let slice = walk.folder_slices[&node.id];
            assert_eq!(slice.record_start, 0, "{name}: no record start without a table");
            assert_eq!(slice.record_count, node.mail_count);
        }
    }
}
