//! pstcore::open::structure — root resolution and the bounded folder walk
//! (technical-design §3.1 stages 3–4, §5.1 caps, D-005/D-006).
//!
//! The walk is breadth-first (parents before children, §3.1) and is hard
//! bounded: 2 MiB of reads, 2 s elapsed, 10 000 nodes. Neither failure mode
//! aborts the walk — a partial tree is a valid outcome (AC-09, NFR-PERF-003) —
//! but the two causes are reported on different bits (§3.1, D-103): a cap hit
//! sets `OpenFlags::TRUNCATED` (bit 0), a short read or an unusable record
//! sets `OpenFlags::DAMAGED` (bit 1) and marks the affected parent node
//! `damaged` (D-105). Unknown subnode classes are skipped, not fatal (§5.1).
//! The fixture layout this parser is built against is the one
//! `tests/fixtures/gen/gen.rs` emits, confirmed empirically against the
//! corpus (design §8 open item 2, pinned by task 4).

use crate::open::{FolderNode, OpenFlags, PstError};
use crate::open::records::ItemTable;
use super::header::HeaderInfo;
use super::read;
use super::records;
use std::collections::{HashMap, HashSet, VecDeque};
use std::time::{Duration, Instant};

// --- layout constants, verified against the fixtures (gen/gen.rs) ---
const NAFR_SIZE_READ: usize = 32;
const NAFR_ROOT_REF: usize = 16; // id(8) + refcount(4) + pad(4)
// NAFR offset 24 (absolute 536) holds the mail item table reference (D-116).
// The walk already reads these 32 bytes, so surfacing it costs no extra read.
const NAFR_ITEM_TABLE: usize = 24;
const NPTR_SIZE: usize = 32;
const NPTR_ID: usize = 0;
const NPTR_BTREE: usize = 8;
const NPTR_NAME: usize = 16;
const NPTR_COUNT: usize = 24;
// NPTR reserved u32 at 28: index of this folder's first item-table record (D-116).
const NPTR_RECORD_START: usize = 28;

const CLASS3_SIZE: usize = 48;
const CLASS3_CLASS: usize = 8;
const CLASS3_CHILD0: usize = 24;

const CLASS10_SIZE: usize = 48;
const CLASS10_CLASS: usize = 8;
const CLASS10_NAME_LEN: usize = 16;
const CLASS10_NAME_DATA: usize = 24;
const NAME_MAX_UNITS: usize = 12;

const CLASS_FOLDER: u32 = 3;
const CLASS_NAME: u32 = 10;

// --- §5.1 bounds (D-006) ---
pub const READ_CAP_BYTES: u64 = 2 * 1024 * 1024;
pub const TIME_CAP: Duration = Duration::from_secs(2);
pub const NODE_CAP: usize = 10_000;

/// One folder's slice of the mail item table (D-116): the NPTR reserved u32
/// at 28 gives `record_start`, the NPTR item count at 24 gives `record_count`.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub struct FolderSlice {
    pub record_start: u32,
    pub record_count: u32,
}

#[derive(Debug, Clone, PartialEq, Eq)]
pub struct WalkOutcome {
    pub tree: Vec<FolderNode>,
    pub flags: OpenFlags,
    /// Bytes actually pulled through the bounded reader — measured by tests.
    pub bytes_read: u64,
    /// The mail item table declared in the NAFR, if any (D-116). `None` for
    /// the FEAT-001/002 fixtures, which carry no table (byte-compatible).
    pub item_table: Option<ItemTable>,
    /// Per-folder record slices, keyed by folder id. The root container has
    /// no slice. FEAT-003's worker enumerates in BFS `tree` order (D-109).
    pub folder_slices: HashMap<u64, FolderSlice>,
}

/// Reads routed through the one `read_at` primitive, counting bytes so the
/// 2 MiB cap can fire (and be observed) — §5.1.
struct BoundedReader<'a> {
    file: &'a mut std::fs::File,
    bytes_read: u64,
}

impl<'a> BoundedReader<'a> {
    fn read(&mut self, offset: u64, len: usize) -> Result<Vec<u8>, PstError> {
        if self.bytes_read >= READ_CAP_BYTES {
            return Err(PstError::Internal); // never reached: callers check first
        }
        let got = read::read_at(self.file, offset, len).map_err(|e| read::map_io_error(&e))?;
        self.bytes_read += got.len() as u64;
        Ok(got)
    }
}

fn le_u32(b: &[u8], at: usize) -> Option<u32> {
    if at + 4 <= b.len() {
        Some(u32::from_le_bytes([b[at], b[at + 1], b[at + 2], b[at + 3]]))
    } else {
        None
    }
}

fn le_u64(b: &[u8], at: usize) -> Option<u64> {
    if at + 8 <= b.len() {
        Some(u64::from_le_bytes([
            b[at], b[at + 1], b[at + 2], b[at + 3], b[at + 4], b[at + 5], b[at + 6], b[at + 7],
        ]))
    } else {
        None
    }
}

/// Folder name from the class-10 record (§5.1: one isolated function).
///
/// Design assumption: UTF-16LE code units, at most 12 (the fixture format and
/// MS-PST's PNAME record both cap there). A record whose class is not 10, or
/// whose declared length is unusable, yields an empty name — the node is kept
/// with no name rather than the walk failing.
///
/// The second return value is whether the name record was usable: §5 keeps the
/// empty-name tolerance but counts the record as a failure, which marks the
/// parent damaged (D-105). A folder with no name reference at all (`name_ref ==
/// 0`) is not a failure — the record is simply absent, as for the root
/// container.
fn extract_name(reader: &mut BoundedReader, name_ref: u64) -> Result<(String, bool), PstError> {
    if name_ref == 0 {
        return Ok((String::new(), true));
    }
    let rec = reader.read(name_ref, CLASS10_SIZE)?;
    if rec.len() < CLASS10_SIZE || le_u32(&rec, CLASS10_CLASS) != Some(CLASS_NAME) {
        return Ok((String::new(), false));
    }
    let units = le_u32(&rec, CLASS10_NAME_LEN).unwrap_or(0).min(NAME_MAX_UNITS as u32) as usize;
    let mut code_units = Vec::with_capacity(units);
    for i in 0..units {
        let at = CLASS10_NAME_DATA + 2 * i;
        if at + 2 > rec.len() {
            break;
        }
        code_units.push(u16::from_le_bytes([rec[at], rec[at + 1]]));
    }
    // from_utf16_lossy handles surrogate pairs; an orphan half becomes U+FFFD
    // rather than aborting the walk.
    Ok((String::from_utf16_lossy(&code_units), true))
}

/// Resolve the root container from the NAFR (stage 3) and walk the folder
/// tree breadth-first (stage 4).
///
/// The root container itself is a node in `tree` (id 0, `parent_id: None`,
/// depth 0). The fixture format gives it no name record, so its name is pinned
/// to the empty string — recorded as a design-consistent deviation in the
/// task commit (§3.1 names no root label).
pub fn walk(file: &mut std::fs::File, header: &HeaderInfo) -> Result<WalkOutcome, PstError> {
    let start = Instant::now();
    let mut reader = BoundedReader {
        file,
        bytes_read: 0,
    };

    // Stage 3: NAFR at offset 512 carries the root btree reference.
    let nafr = reader.read(512, NAFR_SIZE_READ)?;
    if nafr.len() < NAFR_SIZE_READ {
        return Err(PstError::BadStructure);
    }
    let root_ref = le_u64(&nafr, NAFR_ROOT_REF).unwrap_or(0);
    if root_ref == 0 || root_ref >= header.file_size {
        // A root pointer that is absent or points past the declared file size
        // is a broken body, not a truncation: the tree cannot be partial.
        return Err(PstError::BadStructure);
    }

    // FEAT-003 (D-116): the mail item table reference lives in the same NAFR
    // read. Its 16-byte header is fetched once here so enumeration never
    // guesses an offset; FEAT-001/002 fixtures declare no table (ref 0).
    let mut item_table = None;
    let mut table_head_damaged = false;
    let item_table_ref = le_u64(&nafr, NAFR_ITEM_TABLE).unwrap_or(0);
    if item_table_ref != 0 && item_table_ref < header.file_size {
        let table_head = reader.read(item_table_ref, records::TABLE_HEADER_SIZE)?;
        if table_head.len() >= records::TABLE_HEADER_SIZE {
            item_table = Some(ItemTable {
                offset: item_table_ref,
                record_count: le_u64(&table_head, 0).unwrap_or(0),
                stride: le_u64(&table_head, 8).unwrap_or(0),
            });
        } else {
            // A declared table whose header cannot be read is a broken body:
            // no enumeration is possible, the file is damaged (FEAT-002 bit).
            table_head_damaged = true;
        }
    }
    let root = reader.read(root_ref, CLASS3_SIZE)?;
    if root.len() < CLASS3_SIZE || le_u32(&root, CLASS3_CLASS) != Some(CLASS_FOLDER) {
        return Err(PstError::BadStructure);
    }

    let mut tree = Vec::new();
    let mut folder_slices: HashMap<u64, FolderSlice> = HashMap::new();
    // Two distinct failure causes, two bits (D-103): a cap hit truncates, a
    // short read or an unusable record damages.
    let mut truncated = false;
    let mut damaged = table_head_damaged;
    // Which folder ids lost a child reference (D-105). Breadth-first order
    // means a parent is always pushed before its children are popped, so every
    // id inserted here is present in `tree` when the walk ends.
    let mut damaged_ids: HashSet<u64> = HashSet::new();

    // The root container is a node, not a folder: id 0, no name, depth 0.
    tree.push(FolderNode {
        id: 0,
        parent_id: None,
        depth: 0,
        name: String::new(),
        mail_count: 0,
        count_provisional: false,
        // The root container carries the flag too (§3.1); the post-pass after
        // the walk fills it in (D-105).
        damaged: false,
    });

    let mut queue: VecDeque<(u64, u64, u32)> = VecDeque::new();
    for k in 0..3 {
        let child = le_u64(&root, CLASS3_CHILD0 + 8 * k).unwrap_or(0);
        if child != 0 {
            queue.push_back((child, 0u64, 1u32));
        }
    }

    // Stage 4: breadth-first, parents before children (§3.1), bounded (§5.1).
    while let Some((nptr_ref, parent_id, depth)) = queue.pop_front() {
        if tree.len() >= NODE_CAP || reader.bytes_read >= READ_CAP_BYTES || start.elapsed() >= TIME_CAP {
            truncated = true;
            break;
        }

        let nptr = reader.read(nptr_ref, NPTR_SIZE)?;
        if nptr.len() < NPTR_SIZE {
            // Short read: this reference never became a folder, so the parent's
            // subtree is provably incomplete (§3.1, D-105) — not a cap hit.
            damaged = true;
            damaged_ids.insert(parent_id);
            continue;
        }
        let btree_ref = le_u64(&nptr, NPTR_BTREE).unwrap_or(0);
        let node = reader.read(btree_ref, CLASS3_SIZE)?;
        if node.len() < CLASS3_SIZE || le_u32(&node, CLASS3_CLASS) != Some(CLASS_FOLDER) {
            // Unknown subnode class: skipped, not fatal (§5.1). The reference
            // still failed to resolve, so the parent is damaged (§3.1).
            damaged = true;
            damaged_ids.insert(parent_id);
            continue;
        }

        let id = le_u64(&nptr, NPTR_ID).unwrap_or(0);
        let (name, name_record_ok) =
            extract_name(&mut reader, le_u64(&nptr, NPTR_NAME).unwrap_or(0))?;
        if !name_record_ok {
            // §5: the empty-name tolerance stays, but an unusable name record
            // counts as a failed reference for the parent.
            damaged = true;
            damaged_ids.insert(parent_id);
        }
        let mail_count = le_u32(&nptr, NPTR_COUNT).unwrap_or(0);
        // D-116: the NPTR reserved u32 at 28 is the index of this folder's
        // first item-table record. FEAT-001/002 fixtures leave it 0.
        folder_slices.insert(
            id,
            FolderSlice {
                record_start: le_u32(&nptr, NPTR_RECORD_START).unwrap_or(0),
                record_count: mail_count,
            },
        );
        tree.push(FolderNode {
            id,
            parent_id: Some(parent_id),
            depth,
            name,
            mail_count,
            // Entries are only enumerated by FEAT-003; the UI shows "≈" (§4).
            count_provisional: true,
            // Set below, once every child reference of every node has been tried.
            damaged: false,
        });

        for k in 0..3 {
            let child = le_u64(&node, CLASS3_CHILD0 + 8 * k).unwrap_or(0);
            if child != 0 {
                queue.push_back((child, id, depth + 1));
            }
        }
    }

    // D-105: a folder is damaged exactly when one of its child references failed
    // to resolve. Breadth-first order guarantees every id recorded here is
    // already in the tree, so the flag can be applied in one pass at the end.
    for node in &mut tree {
        if damaged_ids.contains(&node.id) {
            node.damaged = true;
        }
    }

    let mut flags = OpenFlags::default();
    if truncated {
        flags.0 |= OpenFlags::TRUNCATED.0;
    }
    if damaged {
        flags.0 |= OpenFlags::DAMAGED.0;
    }

    Ok(WalkOutcome {
        tree,
        flags,
        bytes_read: reader.bytes_read,
        item_table,
        folder_slices,
    })
}
