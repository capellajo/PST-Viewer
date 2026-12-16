//! pstcore::open::records — mail item-table enumeration (FEAT-003 §5, D-116).
//!
//! Mail records are read through the *walk outcome*, never a raw offset:
//! the walk surfaces the NAFR `item_table_ref` (absolute 536) as an `ItemTable`
//! and each folder's slice start from the NPTR reserved u32 at offset 28. A
//! folder's records are exactly its slice `[start, start + count)` of the
//! 104-byte records after the 16-byte table header. Reads are grouped so one
//! chunk of ≤ 100 records is 10 400 bytes — inside the 64 KiB `read_at` bound
//! (D-109 stays coherent). Bodies are never touched: only `body_offset` and
//! `body_length` are recorded (NFR-PERF-003, FR-FILE-006).
//!
//! Failure semantics (D-116): a record whose `folder_id` names a folder the
//! walk did not produce is skipped, not stored — no damage. A short read (the
//! file ends inside the slice) or a wrong record class is skipped *and* marks
//! the folder damaged (FEAT-002 bit). A declared stride other than 104 is
//! unusable for this fixture format: the folder comes back damaged with no
//! records.

use super::read;

/// Table header: `record_count` u64 at 0, `stride` u64 at 8 (D-116).
pub const TABLE_HEADER_SIZE: usize = 16;
/// One mail record, as the fixture generator emits it (D-116).
pub const RECORD_SIZE: usize = 104;
/// Records read per `read_at` call: 100 × 104 = 10 400 bytes ≤ 64 KiB (§5.1).
const CHUNK_RECORDS: usize = 100;
/// Mail item class (§5.1 class table: 20 = mail item).
const MAIL_CLASS: u64 = 20;

// Record field offsets, pinned against `tests/fixtures/gen/gen.rs` (D-116).
const REC_FOLDER_ID: usize = 0;
const REC_CLASS: usize = 8;
const REC_SUBJECT: usize = 16;
const REC_SENDER: usize = 48;
const REC_BODY_OFFSET: usize = 72;
const REC_BODY_LENGTH: usize = 80;
const REC_SENT_AT: usize = 88;
const REC_IS_READ: usize = 96;
const REC_ATTACHMENT_COUNT: usize = 100;
const SUBJECT_UNITS: usize = 16;
const SENDER_UNITS: usize = 12;

/// The mail item table, surfaced by the walk (D-116). `offset` is the absolute
/// table position; records begin at `offset + TABLE_HEADER_SIZE`.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub struct ItemTable {
    pub offset: u64,
    pub record_count: u64,
    pub stride: u64,
}

impl ItemTable {
    /// Absolute offset of record `index`, or `None` if it lies beyond the
    /// declared record count.
    pub fn record_offset(&self, index: u64) -> Option<u64> {
        if index >= self.record_count || self.stride != RECORD_SIZE as u64 {
            return None;
        }
        Some(self.offset + TABLE_HEADER_SIZE as u64 + index * self.stride)
    }
}

/// One enumerated mail record (FR-BROW-004). `sent_at` stays the raw 100 ns
/// ticks; the index worker formats it (D-116).
#[derive(Debug, Clone, PartialEq, Eq)]
pub struct MailRecord {
    pub folder_id: u64,
    pub subject: String,
    pub sender: String,
    pub sent_at: u64,
    pub is_read: bool,
    pub attachment_count: u32,
    pub body_offset: u64,
    pub body_length: u64,
}

/// Outcome of enumerating one folder slice.
#[derive(Debug, Clone, PartialEq, Eq)]
pub struct FolderScan {
    pub records: Vec<MailRecord>,
    /// Slice could not be read completely, or a record had the wrong class:
    /// the folder's index is partial (FEAT-002 damaged bit).
    pub damaged: bool,
    /// Bytes this scan actually read — bodies are never among them.
    pub bytes_read: u64,
}

fn le_u64(buf: &[u8], at: usize) -> Option<u64> {
    if at + 8 > buf.len() {
        return None;
    }
    Some(u64::from_le_bytes([
        buf[at], buf[at + 1], buf[at + 2], buf[at + 3], buf[at + 4], buf[at + 5], buf[at + 6], buf[at + 7],
    ]))
}

fn le_u32(buf: &[u8], at: usize) -> Option<u32> {
    if at + 4 > buf.len() {
        return None;
    }
    Some(u32::from_le_bytes([buf[at], buf[at + 1], buf[at + 2], buf[at + 3]]))
}

/// UTF-16LE units up to the first NUL, decoded lossily (subjects/senders in
/// the fixtures are ASCII; U+FFFD is the documented lossy fallback).
fn utf16_units(buf: &[u8], at: usize, max_units: usize) -> String {
    let mut units = Vec::new();
    for i in 0..max_units {
        let p = at + i * 2;
        if p + 2 > buf.len() {
            break;
        }
        let unit = u16::from_le_bytes([buf[p], buf[p + 1]]);
        if unit == 0 {
            break;
        }
        units.push(unit);
    }
    String::from_utf16_lossy(&units)
}

/// Enumerate one folder's slice of the item table (D-116, D-109).
///
/// `start` is the NPTR reserved u32 (index of the first record); `count` is
/// the NPTR item count. The slice is clamped to the declared record count, so
/// a folder whose start equals the count (Sent in `mails.pst`) yields an empty
/// scan without reading anything — and without damage.
pub fn enumerate_records(
    file: &mut std::fs::File,
    table: &ItemTable,
    folder_id: u64,
    start: u32,
    count: u32,
) -> Result<FolderScan, crate::open::PstError> {
    let mut scan = FolderScan { records: Vec::new(), damaged: false, bytes_read: 0 };

    if table.stride != RECORD_SIZE as u64 {
        // Declared stride does not match this format: nothing can be trusted.
        scan.damaged = true;
        return Ok(scan);
    }

    let start = start as u64;
    if start >= table.record_count {
        return Ok(scan); // empty slice: no read, no damage
    }
    let wanted = (count as u64).min(table.record_count - start);
    if wanted == 0 {
        return Ok(scan);
    }

    let per_read = CHUNK_RECORDS; // 100 × 104 = 10 400 B, inside the 64 KiB cap
    let mut remaining = wanted;
    let mut next = table
        .record_offset(start)
        .expect("start is inside the declared record count");

    while remaining > 0 {
        let n = remaining.min(per_read as u64) as usize;
        let want = n * RECORD_SIZE;
        let chunk = read::read_at(file, next, want)
            .map_err(|e| read::map_io_error(&e))?;
        scan.bytes_read += chunk.len() as u64;

        if chunk.len() < want {
            // File ends inside the slice: parse the whole records that are
            // there, mark the folder damaged, stop (D-116).
            scan.damaged = true;
        }

        for rec in 0..(chunk.len() / RECORD_SIZE) {
            let rec = &chunk[rec * RECORD_SIZE..rec * RECORD_SIZE + RECORD_SIZE];
            if le_u64(rec, REC_CLASS) != Some(MAIL_CLASS) {
                scan.damaged = true; // wrong class: skip this record
                continue;
            }
            let rec_folder = le_u64(rec, REC_FOLDER_ID).unwrap_or(0);
            if rec_folder != folder_id {
                // Record belongs to a folder the walk did not produce: skip,
                // no damage (D-116).
                continue;
            }
            scan.records.push(MailRecord {
                folder_id: rec_folder,
                subject: utf16_units(rec, REC_SUBJECT, SUBJECT_UNITS),
                sender: utf16_units(rec, REC_SENDER, SENDER_UNITS),
                sent_at: le_u64(rec, REC_SENT_AT).unwrap_or(0),
                is_read: le_u32(rec, REC_IS_READ).unwrap_or(0) != 0,
                attachment_count: le_u32(rec, REC_ATTACHMENT_COUNT).unwrap_or(0),
                body_offset: le_u64(rec, REC_BODY_OFFSET).unwrap_or(0),
                body_length: le_u64(rec, REC_BODY_LENGTH).unwrap_or(0),
            });
        }

        if chunk.len() < want {
            break;
        }
        remaining -= n as u64;
        next += want as u64;
    }

    Ok(scan)
}
