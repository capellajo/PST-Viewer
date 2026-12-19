//! Deterministic fixture generator for FEAT-001 (tasks.md T1), extended by
//! FEAT-002 (tasks.md T2) with the error-path variants.
//!
//! Emits a simplified MS-PST subset that the parser (header.rs / structure.rs,
//! technical-design §5.1) is built against. Regeneration is byte-identical:
//! the format is fully specified here, and the parser confirms these offsets
//! empirically (technical-design §8 open item 2, pinned in task 4).
//!
//! Format (all little-endian):
//!   header           @0     512 B: b"PST" + u32 version 0x00000013 +
//!                            16 B format GUID at bytes 8..24, rest zero-filled
//!   NAFR             @512   32 B: u64 id(1), u32 refcount(1), u32 pad,
//!                            u64 root_btree_ref, u64 item_table_ref
//!                            (the u64 at absolute offset 536 — D-116)
//!   root container   @544   class-3 node; child slots hold NPTR offsets of the
//!                            top-level folders (0 = absent)
//!   folder i         @592+128*i
//!     NPTR           32 B: u64 id, u64 btree_ref, u64 name_ref, u32 item_count,
//!                            u32 first_record_index (offset 28 — D-116)
//!     class-3 node   48 B: u64 id, u32 class(3), u32 rsv, u32 item_count, u32 rsv,
//!                            u64 child0, u64 child1, u64 child2
//!     class-10 name  48 B: u64 id, u32 class(10), u32 rsv, u32 name_len (UTF-16 code
//!                            units, max 12), u32 rsv, 24 B UTF-16LE name
//!   item table       @592+128*folder_count, only when the fixture carries mails
//!     header         16 B: u64 record_count, u64 stride (= 104)
//!     record         104 B: u64 folder_id, u64 class(20),
//!                            32 B subject (UTF-16LE, 16 code units),
//!                            24 B sender (UTF-16LE, 12 code units),
//!                            u64 body_offset, u64 body_length, u64 sent_at ticks,
//!                            u32 is_read, u32 attachment_count
//!     zero padding   the bodies the records point at live here; the indexer never
//!                            reads them (technical-design §5), so their bytes are zero
//!
//! Walk order the parser follows: header -> NAFR -> root container class-3 node
//! -> child NPTRs (recurse) -> name records. Unknown classes are skipped, not
//! fatal (§5.1). Fixtures without mails keep `item_table_ref = 0`: no table, no
//! records — their NPTR counts stay provisional estimates (§4).

use std::fs;
use std::io::Write;
use std::path::PathBuf;

const HEADER_SIZE: usize = 512;
const NAFR_SIZE: usize = 32;
const ROOT_NODE_OFFSET: usize = HEADER_SIZE + NAFR_SIZE; // 544
const CLASS3_SIZE: usize = 48;
const FOLDER_BASE: usize = ROOT_NODE_OFFSET + CLASS3_SIZE; // 592
const FOLDER_BLOCK: usize = 32 + 48 + 48; // NPTR + class-3 + class-10 = 128
const MAX_NAME_UNITS: usize = 12;

// The opt-in perf fixture (> 1 GiB, NFR-PERF-002/003); never committed.
const HUGE_SIZE: usize = 1_073_741_824 + 4096;

// NAFR item table (D-116): the u64 at absolute offset 536 is the reference to the
// mail item table; 0 means "this fixture has no table".
const RECORD_STRIDE: usize = 104; // 16-byte header + 104-byte records (D-116)
const SUBJECT_UNITS: usize = 16;
const SENDER_UNITS: usize = 12;
const BODY_STRIDE: usize = 32; // one body slot per record, inside the zero padding
const BODY_LENGTH: u64 = 24;
// 100 ns ticks; arbitrary epoch, only ever compared to itself
const SENT_AT_BASE: u64 = 1_200_000_000_000_000;
const DAY_TICKS: u64 = 86_400_000_000;

// Header identity bytes 8..24 (FEAT-002 §3.1 stage 3, D-101). Real MS-PST files
// carry a 16-byte format GUID here; the encrypted heuristic keys on the
// recognized Unicode-PST prefix `B8 06 …`. Every fixture carries it, otherwise
// the zero-filled heads (§2 divergence note) would all read as encrypted.
const UNICODE_PST_GUID: [u8; 16] = [
    0xB8, 0x06, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
];
// A foreign GUID: magic and version stay intact, identity does not match ->
// the header check must answer `Encrypted` (encrypted.pst).
const FOREIGN_GUID: [u8; 16] = [
    0xD0, 0x41, 0x03, 0x2A, 0x7E, 0x33, 0x55, 0x01, 0x12, 0x34, 0x56, 0x78, 0x9A, 0xBC, 0xDE, 0xF0,
];

struct Folder {
    name: &'static str,
    mail_count: u32,
    children: Vec<usize>, // indices into the folder list
}

fn u32(out: &mut Vec<u8>, v: u32) {
    out.extend_from_slice(&v.to_le_bytes());
}
fn u64(out: &mut Vec<u8>, v: u64) {
    out.extend_from_slice(&v.to_le_bytes());
}

fn nptr_offset(i: usize) -> u64 {
    (FOLDER_BASE + FOLDER_BLOCK * i) as u64
}

fn utf16_fixed(out: &mut Vec<u8>, s: &str, units: usize) {
    let mut written = 0;
    for c in s.chars().take(units) {
        out.extend_from_slice(&(c as u16).to_le_bytes());
        written += 2;
    }
    while written < units * 2 {
        out.push(0);
        written += 1;
    }
}

// Index of the first item-table record of each folder, in folder order: records
// are laid out folder by folder, so the slice start is the running total.
fn record_starts(folders: &[Folder]) -> Vec<u32> {
    let mut starts = Vec::with_capacity(folders.len());
    let mut acc: u32 = 0;
    for f in folders {
        starts.push(acc);
        acc += f.mail_count;
    }
    starts
}

fn item_table_offset(folders: &[Folder]) -> usize {
    FOLDER_BASE + FOLDER_BLOCK * folders.len()
}

fn append_item_table(out: &mut Vec<u8>, folders: &[Folder], starts: &[u32]) {
    let record_count: u32 = folders.iter().map(|f| f.mail_count).sum();
    u64(out, record_count as u64);
    u64(out, RECORD_STRIDE as u64);

    // Bodies live in the zero padding immediately after the records: the indexer
    // records body_offset/body_length but never reads them (§5), so their bytes
    // stay zero and only their positions have to be inside the file.
    let body_base = out.len() + record_count as usize * RECORD_STRIDE;
    for (i, f) in folders.iter().enumerate() {
        for k in 0..f.mail_count {
            let rec = starts[i] + k;
            u64(out, i as u64 + 1); // folder_id, matching the walked NPTR id
            u64(out, 20); // class: mail item
            utf16_fixed(out, &format!("Mail {rec}"), SUBJECT_UNITS);
            utf16_fixed(out, &format!("sender{rec}"), SENDER_UNITS);
            u64(out, (body_base + rec as usize * BODY_STRIDE) as u64);
            u64(out, BODY_LENGTH);
            u64(out, SENT_AT_BASE + rec as u64 * DAY_TICKS);
            u32(out, rec % 2);
            u32(out, rec % 3);
        }
    }
    out.resize(body_base + record_count as usize * BODY_STRIDE + 64, 0);
}

fn class3(out: &mut Vec<u8>, id: u64, item_count: u32, children: &[usize]) {
    u64(out, id);
    u32(out, 3);
    u32(out, 0);
    u32(out, item_count);
    u32(out, 0);
    for k in 0..3 {
        let child = children.get(k).map(|c| nptr_offset(*c)).unwrap_or(0);
        u64(out, child);
    }
}

fn build_tree(folders: &[Folder], with_table: bool) -> Vec<u8> {
    let mut out = Vec::new();
    let starts = record_starts(folders);
    let has_table = with_table && folders.iter().any(|f| f.mail_count > 0);

    // header: magic, version, one pad byte, then the format GUID at bytes 8..24
    // (§3.1 stage 3). The pad keeps the GUID at the documented offset: the
    // version field ends at byte 7, not 8.
    out.extend_from_slice(b"PST");
    u32(&mut out, 0x0000_0013);
    out.push(0);
    out.extend_from_slice(&UNICODE_PST_GUID);
    out.resize(HEADER_SIZE, 0);

    // NAFR: the u64 at absolute 536 is the item-table reference (D-116); 0 when
    // the fixture has no mail records at all.
    u64(&mut out, 1);
    u32(&mut out, 1);
    u32(&mut out, 0);
    u64(&mut out, ROOT_NODE_OFFSET as u64);
    u64(&mut out, if has_table { item_table_offset(folders) as u64 } else { 0 });

    // root container: top-level folders are those nobody else lists as a child
    let top_level: Vec<usize> = (0..folders.len())
        .filter(|i| !folders.iter().any(|f| f.children.contains(i)))
        .collect();
    class3(&mut out, 0, 0, &top_level);

    // per-folder block
    for (i, f) in folders.iter().enumerate() {
        // NPTR
        u64(&mut out, i as u64 + 1);
        u64(&mut out, (FOLDER_BASE + FOLDER_BLOCK * i + 32) as u64);
        u64(&mut out, (FOLDER_BASE + FOLDER_BLOCK * i + 80) as u64);
        u32(&mut out, f.mail_count);
        u32(&mut out, if has_table { starts[i] } else { 0 });

        // class-3 child list
        class3(&mut out, i as u64 + 1, f.mail_count, &f.children);

        // class-10 name
        u64(&mut out, i as u64 + 1);
        u32(&mut out, 10);
        u32(&mut out, 0);
        u32(&mut out, f.name.chars().count() as u32);
        u32(&mut out, 0);
        let mut name = Vec::new();
        for c in f.name.chars().take(MAX_NAME_UNITS) {
            name.extend_from_slice(&(c as u16).to_le_bytes());
        }
        name.resize(MAX_NAME_UNITS * 2, 0);
        out.extend_from_slice(&name);
    }

    if has_table {
        append_item_table(&mut out, folders, &starts);
    }
    out
}

fn clean() -> Vec<Folder> {
    // two levels only: Postfach (d0) -> Gelöschte (d1)
    vec![
        Folder { name: "Postfach", mail_count: 5, children: vec![1] },
        Folder { name: "Gelöschte", mail_count: 2, children: vec![] },
    ]
}

fn nested() -> Vec<Folder> {
    // >= 2 levels: Postfach (d0) -> Inbox (d1) -> Archive (d2), Sent (d1)
    vec![
        Folder { name: "Postfach", mail_count: 10, children: vec![1, 3] },
        Folder { name: "Inbox", mail_count: 4, children: vec![2] },
        Folder { name: "Archive", mail_count: 3, children: vec![] },
        Folder { name: "Sent", mail_count: 2, children: vec![] },
    ]
}

fn mails() -> Vec<Folder> {
    // FEAT-003: more than 100 mails so the worker crosses a chunk boundary
    // (D-109). 100 / 100 / 50 records -> slices [0..100), [100..200), [200..250):
    // Postfach's last record and Inbox's first sit in different chunks, and
    // Archive's slice fills only half of the third. Sent has no records at all,
    // so its slice start (250) is exactly the table length -> an empty slice.
    vec![
        Folder {
            name: "Postfach",
            mail_count: 100,
            children: vec![1],
        },
        Folder {
            name: "Inbox",
            mail_count: 100,
            children: vec![2],
        },
        Folder {
            name: "Archive",
            mail_count: 50,
            children: vec![],
        },
        Folder {
            name: "Sent",
            mail_count: 0,
            children: vec![],
        },
    ]
}

fn huge_tree() -> Vec<Folder> {
    // 10 000 records = 100 exactly full chunks over the same four-folder shape,
    // the shape AC-06/AC-07 time.
    vec![
        Folder {
            name: "Postfach",
            mail_count: 4000,
            children: vec![1, 3],
        },
        Folder {
            name: "Inbox",
            mail_count: 3000,
            children: vec![2],
        },
        Folder {
            name: "Archive",
            mail_count: 2000,
            children: vec![],
        },
        Folder {
            name: "Sent",
            mail_count: 1000,
            children: vec![],
        },
    ]
}

fn bulk_tree() -> Vec<Folder> {
    // 200 000 records = 2000 chunks over the same four-folder shape. AC-06's
    // 10 000-record fixture indexes in well under one 250 ms poll interval
    // (measured: done at the first timer poll), so the E2E journeys in T7
    // cannot observe a *live* strip on it. This fixture spans ~4 polls, which
    // makes the painted partial bar a provable state rather than a lucky one.
    vec![
        Folder {
            name: "Postfach",
            mail_count: 80000,
            children: vec![1, 3],
        },
        Folder {
            name: "Inbox",
            mail_count: 60000,
            children: vec![2],
        },
        Folder {
            name: "Archive",
            mail_count: 40000,
            children: vec![],
        },
        Folder {
            name: "Sent",
            mail_count: 20000,
            children: vec![],
        },
    ]
}

fn no_folders() -> Vec<Folder> {
    // valid header + NAFR; the root container has no children -> zero folders
    vec![]
}

fn garbage() -> Vec<u8> {
    // deterministic non-PST bytes
    let mut out = Vec::new();
    for i in 0..4096u32 {
        out.push(((i * 7 + 13) % 256) as u8);
    }
    out
}

fn main() {
    let args: Vec<String> = std::env::args().collect();
    let mut out = PathBuf::from("tests/fixtures");
    let mut huge = false;
    let mut bulk = false;
    let mut i = 1;
    while i < args.len() {
        match args[i].as_str() {
            "--out" => {
                out = PathBuf::from(&args[i + 1]);
                i += 2;
            }
            "--huge" => {
                huge = true;
                i += 1;
            }
            "--bulk" => {
                bulk = true;
                i += 1;
            }
            a => {
                eprintln!("unknown argument: {a}");
                std::process::exit(2);
            }
        }
    }

    fs::create_dir_all(&out).expect("create output directory");
    // FEAT-001/FEAT-002 fixtures carry no item table: their NPTR counts are
    // provisional estimates and their bytes are pinned by the existing tests.
    let nested_bytes = build_tree(&nested(), false);

    // Cut exactly at the end of Inbox's name record (offset 848): Postfach and
    // Inbox resolve fully, Archive's NPTR and Sent's NPTR fall past EOF ->
    // a partial tree plus the truncated flag, no panic (T4 done-when).
    const TRUNCATE_AT: usize = 592 + FOLDER_BLOCK * 2;
    let truncated = nested_bytes[..TRUNCATE_AT].to_vec();

    // encrypted.pst (FEAT-002 §3.1 stage 3, D-101): a well-formed nested body
    // whose header identity is not a recognized PST GUID. Magic and version
    // stay intact, so the header check must answer Encrypted, not NotAPst.
    let mut encrypted = nested_bytes.clone();
    encrypted[8..24].copy_from_slice(&FOREIGN_GUID);

    // damaged.pst (FEAT-002 §3.1 stage 4, D-105): nested.pst cut at 1000. The
    // root container (544) resolves and Postfach, Inbox and Archive read fully;
    // exactly one child NPTR — Sent's, at 976 — is cut by EOF (24 of 32 bytes),
    // so the walk yields a partial tree and flags the parent (Postfach) that
    // could not resolve that reference. 1000 is chosen so no other record is
    // clipped: Archive's block ends at 976, Sent's name record is never reached.
    const DAMAGE_CUT: usize = 1000;
    let damaged = nested_bytes[..DAMAGE_CUT].to_vec();

    let corpus = [
        ("clean.pst", build_tree(&clean(), false)),
        ("nested.pst", nested_bytes.clone()),
        ("truncated.pst", truncated),
        ("garbage.bin", garbage()),
        ("no-folders.pst", build_tree(&no_folders(), false)),
        ("encrypted.pst", encrypted),
        ("damaged.pst", damaged),
        // FEAT-003 T2: the mail-bearing fixture (>100 records, chunk-crossing)
        ("mails.pst", build_tree(&mails(), true)),
    ];
    for (name, bytes) in corpus {
        let path = out.join(name);
        let mut f = fs::File::create(&path).expect("create fixture");
        f.write_all(&bytes).expect("write fixture");
        println!("wrote {} ({} bytes)", path.display(), bytes.len());
    }

    if huge {
        // >1 GiB variant for the perf gate (AC-06/AC-07): the four-folder shape
        // with a real 10 000-record item table — 100 exactly full chunks — then
        // zero padding up to just over a GiB. The padding is where the records'
        // bodies park, so the indexer reads nothing past the record slices.
        // Generated on demand, never committed (see .gitignore).
        let mut big = build_tree(&huge_tree(), true);
        big.resize(HUGE_SIZE, 0);
        let path = out.join("huge.pst");
        let mut f = fs::File::create(&path).expect("create huge fixture");
        f.write_all(&big).expect("write huge fixture");
        println!("wrote {} ({} bytes)", path.display(), big.len());
    }

    if bulk {
        // The T7 E2E indexing journeys: 40 000 records, no GiB padding.
        let bytes = build_tree(&bulk_tree(), true);
        let path = out.join("bulk.pst");
        let mut f = fs::File::create(&path).expect("create bulk fixture");
        f.write_all(&bytes).expect("write bulk fixture");
        println!("wrote {} ({} bytes)", path.display(), bytes.len());
    }
}
