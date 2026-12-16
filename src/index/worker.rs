//! pstcore::index::worker — the background indexing worker (technical-design §3.2, D-107…D-113).
//!
//! Spawned *inside* `pst_open` when `PST_INDEX_DB` is set (D-107), it walks the
//! folder tree in the BFS order the parser produced, enumerates each folder's
//! record slice in ≤ 100-record chunks, and commits **one transaction per
//! chunk** (D-109). The abort flag is consulted only *between* chunks — never
//! mid-read (D-110). Progress lives in atomics in the handle registry, not in
//! SQLite (D-112), so polling never contends with the writer.
//!
//! Panic guard (§5.1): the worker body runs under `catch_unwind`; a panic
//! inside it surfaces as `failed`, never as an unwinding thread (§2 "errors
//! are values").

use crate::index::{FolderStore, NewMailRow};
use crate::open::records::{enumerate_records, ItemTable};
use crate::open::structure::FolderSlice;
use crate::open::FolderNode;
use std::collections::HashMap;
use std::sync::atomic::{AtomicBool, AtomicU32, Ordering};
use std::sync::Arc;
use std::thread::JoinHandle;

/// Records per committed transaction (D-109); `records.rs` caps its reads the
/// same way, so one chunk is one `read_at` call and one SQLite transaction.
pub const CHUNK_RECORDS: u32 = 100;

/// The worker's terminal states, as §3.3 names them: `done`, `aborted`,
/// `failed` are mutually exclusive in practice (a worker that aborted never
/// reaches done; a failed one stops at the failing chunk).
#[derive(Debug)]
pub struct Progress {
    mails_indexed: AtomicU32,
    mail_estimate: AtomicU32,
    done: AtomicBool,
    aborted: AtomicBool,
    failed: AtomicBool,
}

/// A point-in-time copy of the atomics (§3.3 `pst_progress`). Copying out is
/// cheap and never blocks the writer.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub struct ProgressSnapshot {
    pub mails_indexed: u32,
    pub mail_estimate: u32,
    pub done: bool,
    pub aborted: bool,
    pub failed: bool,
}

impl Progress {
    /// A fresh worker starts not-done, with the NPTR-derived estimate (§4:
    /// "≈ n" until the table is enumerated).
    pub fn new(mail_estimate: u32) -> Progress {
        Progress {
            mails_indexed: AtomicU32::new(0),
            mail_estimate: AtomicU32::new(mail_estimate),
            done: AtomicBool::new(false),
            aborted: AtomicBool::new(false),
            failed: AtomicBool::new(false),
        }
    }

    /// A worker that will never run (no index DB configured — §3.1) reports
    /// done with zero mails, so the shell shows no progress strip.
    pub fn finished_no_index(&self) {
        self.done.store(true, Ordering::Relaxed);
    }

    pub fn snapshot(&self) -> ProgressSnapshot {
        ProgressSnapshot {
            mails_indexed: self.mails_indexed.load(Ordering::Relaxed),
            mail_estimate: self.mail_estimate.load(Ordering::Relaxed),
            done: self.done.load(Ordering::Relaxed),
            aborted: self.aborted.load(Ordering::Relaxed),
            failed: self.failed.load(Ordering::Relaxed),
        }
    }

    /// Terminal means "polling can stop": done, aborted, or failed (§3.3).
    pub fn is_terminal(&self) -> bool {
        self.done.load(Ordering::Relaxed)
            || self.aborted.load(Ordering::Relaxed)
            || self.failed.load(Ordering::Relaxed)
    }
}

/// Spawn the indexing thread. The store is shared as an `Arc` (D-117 made
/// `FolderStore` `Sync` precisely for this); the worker opens *its own*
/// read-only `File`, so the live handle in the registry stays usable and the
/// worker's file is dropped when the thread ends (§3.2).
// The signature mirrors the D-107 contract: every piece of handle state the
// worker needs is passed explicitly, no hidden struct.
#[allow(clippy::too_many_arguments)]
pub fn spawn(
    path: &str,
    store: Arc<FolderStore>,
    pst_key: &str,
    tree: &[FolderNode],
    item_table: Option<ItemTable>,
    folder_slices: &HashMap<u64, FolderSlice>,
    progress: Arc<Progress>,
    abort: Arc<AtomicBool>,
) -> JoinHandle<()> {
    let path = path.to_string();
    let key = pst_key.to_string();
    // BFS tree order (D-109); the root container carries no slice (§3.2).
    let folders: Vec<(u64, FolderSlice)> = tree
        .iter()
        .skip(1)
        .filter_map(|node| folder_slices.get(&node.id).copied().map(|slice| (node.id, slice)))
        .collect();

    std::thread::spawn(move || {
        // D-116 guard: a fixture with NPTR counts but no item table has nothing
        // to enumerate — the index is complete with zero mails.
        let Some(table) = item_table else {
            progress.done.store(true, Ordering::Relaxed);
            return;
        };
        // §5.1 panic guard: run() cannot escape the thread as an unwind.
        let outcome = std::panic::catch_unwind(|| {
            run(&path, &store, &key, &folders, &table, &progress, &abort);
        });
        if outcome.is_err() {
            progress.failed.store(true, Ordering::Relaxed);
        }
    })
}

fn run(
    path: &str,
    store: &FolderStore,
    key: &str,
    folders: &[(u64, FolderSlice)],
    table: &ItemTable,
    progress: &Progress,
    abort: &AtomicBool,
) {
    let mut file = match crate::open::read::open_read_only(path) {
        Ok(file) => file,
        Err(_) => {
            progress.failed.store(true, Ordering::Relaxed);
            return;
        }
    };

    let mut indexed: u32 = 0;
    'folders: for &(folder_id, slice) in folders {
        let total = slice.record_count;
        if total == 0 {
            // Empty slice: the NPTR count was 0 and the table confirms it —
            // verified 0, provisional flag cleared (FR-BROW-004).
            if store.update_count(key, folder_id, 0, false).is_err() {
                progress.failed.store(true, Ordering::Relaxed);
                return;
            }
            continue;
        }

        let mut processed = 0u32;
        while processed < total {
            // D-110: the abort flag is checked exactly at chunk boundaries,
            // never inside a read or a transaction.
            if abort.load(Ordering::Relaxed) {
                progress.aborted.store(true, Ordering::Relaxed);
                break 'folders;
            }

            let take = (total - processed).min(CHUNK_RECORDS);
            let scan = match enumerate_records(&mut file, table, folder_id, slice.record_start + processed, take) {
                Ok(scan) => scan,
                Err(_) => {
                    progress.failed.store(true, Ordering::Relaxed);
                    return;
                }
            };

            let rows: Vec<NewMailRow> = scan
                .records
                .iter()
                .map(|r| NewMailRow {
                    folder_id: r.folder_id,
                    subject: r.subject.clone(),
                    sender: (!r.sender.is_empty()).then(|| r.sender.clone()),
                    // Raw NAFR ticks as decimal text; the UI formats later
                    // (design §4 leaves the encoding open, §8 open item 2).
                    sent_at: (r.sent_at > 0).then(|| r.sent_at.to_string()),
                    is_read: r.is_read,
                    attachment_count: r.attachment_count,
                    body_offset: r.body_offset,
                    body_length: r.body_length,
                })
                .collect();

            if store.insert_mail_chunk(key, &rows).is_err() {
                progress.failed.store(true, Ordering::Relaxed);
                return;
            }

            processed += take;
            indexed += rows.len() as u32;
            progress.mails_indexed.store(indexed, Ordering::Relaxed);

            // After every committed chunk the count is the *verified* number
            // of records enumerated for this folder so far (AC-02: it can
            // only grow, `update_count` MAXes it). Provisional stays true
            // until the slice is fully enumerated (D-113).
            let complete = processed == total;
            if store.update_count(key, folder_id, processed, !complete).is_err() {
                progress.failed.store(true, Ordering::Relaxed);
                return;
            }
        }
    }

    // `done` means "ran to completion". An aborted run is terminal through
    // `aborted` alone, so the UI can tell "finished" from "cut short"
    // (ui-design §5: the terminal row distinguishes indexingDone from
    // indexingAborted).
    if !progress.aborted.load(Ordering::Relaxed) {
        progress.done.store(true, Ordering::Relaxed);
    }
}
