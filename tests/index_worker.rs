//! FEAT-003 T4: the indexing worker, its progress contract and the handle
//! wiring around it (D-107…D-113; AC-01/02/03/04/05/07).
//!
//! Demonstrations, in the order §5.1 and tasks.md fix them:
//! 1. a full run on `mails.pst` indexes all 250 records, clears the
//!    provisional flags, and `close` purges every row for the key (AC-05);
//! 2. the tree is in the store before the first progress poll (D-108);
//! 3. progress counts only increase (AC-02);
//! 4. aborting between chunks freezes progress and leaves exactly the
//!    committed chunks in the store (AC-01/AC-03, D-110) — driven by a direct
//!    spawn with a fabricated 10 000-record slice so the abort window is wide;
//! 5. `cancel`/`close` on the open path wire the same semantics end to end;
//! 6. live handles: open/close never leave two alive (AC-04), unknown handles
//!    cancel false (§3.2 rule 4);
//!    7/8. worker failures (FK violation, panic) surface as `failed`, never as a
//!    panicking thread (AC-07, §5.1).
//!
//! `PST_INDEX_DB` is process-global and cargo runs tests in one binary
//! concurrently, so the env-touching tests serialize on `ENV_LOCK`. The
//! direct-spawn tests (4, 7, 8) never touch the env and run in parallel.

use pstcore::index::{pst_key, FolderStore};
use pstcore::index::worker::{self, Progress};
use pstcore::open::{close, live_handle_count, open, progress, cancel, FolderNode};
use pstcore::open::records::ItemTable;
use pstcore::open::structure::FolderSlice;
use std::collections::HashMap;
use std::sync::atomic::{AtomicBool, Ordering};
use std::sync::{Arc, Mutex};
use std::time::{Duration, Instant};

static ENV_LOCK: Mutex<()> = Mutex::new(());

const MAILS: &str = "tests/fixtures/mails.pst";
const TABLE: ItemTable = ItemTable {
    offset: 1104,
    record_count: 250,
    stride: 104,
};

fn fresh_db(tag: &str) -> String {
    let path = std::env::temp_dir()
        .join(format!("pst-worker-{}-{}.sqlite", std::process::id(), tag))
        .to_string_lossy()
        .into_owned();
    let _ = std::fs::remove_file(&path);
    path
}

fn fixture_size() -> u64 {
    std::fs::metadata(MAILS).expect("mails.pst fixture exists").len()
}

fn wait_terminal(handle: u64) -> worker::ProgressSnapshot {
    for _ in 0..1_000 {
        let snap = progress(handle).expect("handle is live until it is closed");
        if snap.done || snap.aborted || snap.failed {
            return snap;
        }
        std::thread::sleep(Duration::from_millis(5));
    }
    panic!("worker did not reach a terminal state within 5 s");
}

fn root_node() -> FolderNode {
    FolderNode {
        id: 0,
        parent_id: None,
        depth: 0,
        name: "Root".into(),
        mail_count: 0,
        count_provisional: false,
        damaged: false,
    }
}

fn folder_node(id: u64) -> FolderNode {
    FolderNode {
        id,
        parent_id: Some(0),
        depth: 1,
        name: format!("Folder {id}"),
        mail_count: 100,
        count_provisional: true,
        damaged: false,
    }
}

#[test]
fn a_full_run_indexes_250_mails_and_close_purges_them() {
    let _guard = ENV_LOCK.lock().unwrap_or_else(|p| p.into_inner());
    let db = fresh_db("full");
    std::env::set_var("PST_INDEX_DB", &db);

    let outcome = open(MAILS).expect("open must succeed with the index db set");
    let key = pst_key(MAILS, fixture_size());
    let snap = wait_terminal(outcome.handle);
    assert!(
        snap.done && !snap.aborted && !snap.failed,
        "a run over the 250-record table ends done: {snap:?}"
    );
    assert_eq!(snap.mails_indexed, 250, "AC-01: every NPTR record indexed");
    assert_eq!(snap.mail_estimate, 250, "the NPTR-derived estimate is exact here (§4)");

    let store = FolderStore::open(&db).expect("store opens after the worker is terminal");
    assert_eq!(store.mail_count(&key).unwrap(), 250);
    let rows = store.all_folders(&key).unwrap();
    assert_eq!(rows.len(), 5, "root plus the four mails.pst folders");
    let by_id: HashMap<u64, (u32, bool)> = rows
        .iter()
        .map(|r| (r.id, (r.mail_count, r.count_provisional)))
        .collect();
    for (id, expected) in [(1u64, 100u32), (2, 100), (3, 50), (4, 0)] {
        let (count, provisional) = *by_id.get(&id).expect("folder row present");
        assert_eq!(count, expected, "verified count for folder {id} (FR-BROW-004)");
        assert!(!provisional, "D-113: the provisional flag clears once the slice is fully enumerated");
    }

    // D-110: cancelling a terminal worker is a no-op that still reports success.
    assert!(cancel(outcome.handle));
    assert_eq!(progress(outcome.handle), Some(snap), "cancel after finish changes nothing");

    close(outcome.handle);
    assert_eq!(store.folder_count().unwrap(), 0, "AC-05: close purges this key's rows");
    assert_eq!(store.mail_count(&key).unwrap(), 0, "the FK cascade clears the mail rows");
    assert_eq!(live_handle_count(), 0);
    std::env::remove_var("PST_INDEX_DB");
}

#[test]
fn the_tree_is_in_the_store_at_the_first_poll() {
    let _guard = ENV_LOCK.lock().unwrap_or_else(|p| p.into_inner());
    let db = fresh_db("first");
    std::env::set_var("PST_INDEX_DB", &db);

    let outcome = open(MAILS).expect("open succeeds");
    let key = pst_key(MAILS, fixture_size());

    // D-108: open() returns with the tree already committed; the first poll is
    // either mid-run (not done yet) or the run finished before we polled — the
    // honest disjunction, since a 250-record run can complete in a few ms.
    let first = progress(outcome.handle).expect("handle is live");
    assert!(!first.aborted && !first.failed);
    assert!(
        !first.done || first.mails_indexed == 250,
        "the tree snapshot exists before the first mail chunk commits: {first:?}"
    );

    // The folder rows are written synchronously before open returns. Reading
    // the store while the worker commits chunks can hit SQLITE_BUSY, so retry.
    let store = FolderStore::open(&db).expect("store opens");
    let mut rows = None;
    for _ in 0..100 {
        if let Ok(r) = store.all_folders(&key) {
            if r.len() == 5 {
                rows = Some(r);
                break;
            }
        }
        std::thread::sleep(Duration::from_millis(10));
    }
    let rows = rows.expect("the replace_tree commit is visible at the first poll (D-108)");
    assert!(rows.iter().any(|r| r.id == 0), "the root container is row one of the snapshot");

    wait_terminal(outcome.handle);
    close(outcome.handle);
    std::env::remove_var("PST_INDEX_DB");
}

#[test]
fn progress_counts_only_increase() {
    let _guard = ENV_LOCK.lock().unwrap_or_else(|p| p.into_inner());
    let db = fresh_db("monotonic");
    std::env::set_var("PST_INDEX_DB", &db);

    let outcome = open(MAILS).expect("open succeeds");
    let mut last = progress(outcome.handle).expect("handle is live");
    let mut polls = 0;
    loop {
        let now = progress(outcome.handle).expect("handle is live");
        assert!(
            now.mails_indexed >= last.mails_indexed,
            "AC-02: progress went backwards {last:?} -> {now:?}"
        );
        last = now;
        polls += 1;
        if now.done || now.aborted || now.failed {
            break;
        }
        std::thread::sleep(Duration::from_millis(2));
    }
    assert_eq!(last.mails_indexed, 250);
    assert!(polls >= 2, "there was at least one non-terminal poll to compare");
    close(outcome.handle);
    std::env::remove_var("PST_INDEX_DB");
}

#[test]
fn abort_between_chunks_freezes_progress_and_keeps_committed_rows() {
    // Direct spawn with a fabricated 10 000-record slice: the table only has
    // 250 records, so only the first chunk yields rows while the worker still
    // iterates 100 chunk boundaries — a wide, deterministic abort window (D-110).
    let db = fresh_db("abort");
    let store = Arc::new(FolderStore::open(&db).expect("store opens"));
    let key = pst_key(MAILS, fixture_size());
    let tree = vec![root_node(), folder_node(1)];
    store.replace_tree(&key, &tree).expect("tree committed (FK needs it)");

    let mut slices = HashMap::new();
    slices.insert(1, FolderSlice { record_start: 0, record_count: 10_000 });
    let prog = Arc::new(Progress::new(250));
    let abort = Arc::new(AtomicBool::new(false));
    let join = worker::spawn(
        MAILS,
        Arc::clone(&store),
        &key,
        &tree,
        Some(TABLE),
        &slices,
        Arc::clone(&prog),
        Arc::clone(&abort),
    );

    // Busy-poll (atomics only, no store contention) until the first chunk has
    // committed — the fastest legal point to abort. The time budget is wide
    // because thread startup competes with the other parallel tests.
    let deadline = Instant::now() + Duration::from_secs(2);
    while prog.snapshot().mails_indexed < 100 {
        if prog.is_terminal() {
            panic!("worker ended before the first chunk committed: {:?}", prog.snapshot());
        }
        if Instant::now() > deadline {
            panic!("first chunk never committed within the time budget");
        }
    }
    abort.store(true, Ordering::Relaxed);
    join.join().expect("the worker thread itself never panics (§5.1 guard)");

    let snap = prog.snapshot();
    assert!(
        snap.aborted && !snap.done && !snap.failed,
        "AC-01/AC-03: abort lands between chunks: {snap:?}"
    );
    assert_eq!(snap.mails_indexed, 100, "exactly the committed chunk remains counted");
    assert_eq!(prog.snapshot(), snap, "progress is frozen after the abort (AC-03)");

    let mail_rows = store.mail_count(&key).expect("no contention after terminal");
    assert_eq!(mail_rows, 100, "committed chunks stay, never-committed ones do not");
    // Honest note: the folder's own count field carries the processed-record
    // total (MAX-ed by update_count), not the row count, for the aborted slice.
    let root_count = store
        .all_folders(&key)
        .expect("rows readable")
        .iter()
        .any(|r| r.id == 1 && r.count_provisional);
    assert!(root_count, "an aborted slice leaves its count provisional (D-113)");
}

#[test]
fn cancelling_through_the_handle_freezes_progress_at_the_store_state() {
    let _guard = ENV_LOCK.lock().unwrap_or_else(|p| p.into_inner());
    let db = fresh_db("cancel-open");
    std::env::set_var("PST_INDEX_DB", &db);

    let outcome = open(MAILS).expect("open succeeds");
    let key = pst_key(MAILS, fixture_size());
    assert!(
        cancel(outcome.handle),
        "cancel reports success for a live handle (D-110)"
    );
    let snap = wait_terminal(outcome.handle);
    assert!(!snap.failed);
    assert!(snap.done || snap.aborted);

    let store = FolderStore::open(&db).expect("store opens");
    assert_eq!(
        store.mail_count(&key).unwrap(),
        snap.mails_indexed,
        "progress never claims more than the store holds — true for both abort and done"
    );

    close(outcome.handle);
    assert_eq!(store.folder_count().unwrap(), 0, "close purges the key (AC-05)");
    assert_eq!(store.mail_count(&key).unwrap(), 0);
    std::env::remove_var("PST_INDEX_DB");
}

#[test]
fn open_close_never_leaves_two_live_handles() {
    let _guard = ENV_LOCK.lock().unwrap_or_else(|p| p.into_inner());
    let db = fresh_db("handles");
    std::env::set_var("PST_INDEX_DB", &db);

    let before = live_handle_count();
    let a = open(MAILS).expect("first open");
    assert_eq!(live_handle_count(), before + 1, "AC-04: exactly one handle after open");
    wait_terminal(a.handle);
    close(a.handle);
    assert_eq!(live_handle_count(), before, "close releases the handle and joins the worker");

    let b = open(MAILS).expect("reopen after close");
    assert_eq!(live_handle_count(), before + 1);
    assert!(!cancel(0), "handle 0 is the ABI sentinel, never live (§3.2 rule 4)");
    assert!(!cancel(999_999), "unknown handles cancel false");
    close(0); // no-op (§3.2 rule 4)
    close(b.handle);
    assert_eq!(live_handle_count(), before);
    std::env::remove_var("PST_INDEX_DB");
}

#[test]
fn a_store_error_surfaces_as_failed_not_a_panic() {
    // AC-07: the FK violation is handled as a value inside the worker.
    let db = fresh_db("fk");
    let store = Arc::new(FolderStore::open(&db).expect("store opens — no tree rows written"));
    let key = "fk-test-key";
    let tree = vec![root_node(), folder_node(1)];
    let mut slices = HashMap::new();
    slices.insert(1, FolderSlice { record_start: 0, record_count: 100 });
    let prog = Arc::new(Progress::new(250));
    let abort = Arc::new(AtomicBool::new(false));
    let join = worker::spawn(
        MAILS,
        store,
        key,
        &tree,
        Some(TABLE),
        &slices,
        Arc::clone(&prog),
        abort,
    );
    join.join().expect("join Ok: the failure was caught, not unwound (§5.1)");
    let snap = prog.snapshot();
    assert!(
        snap.failed && !snap.done && !snap.aborted,
        "FK failure must surface as failed: {snap:?}"
    );
    assert_eq!(snap.mails_indexed, 0, "the failing chunk's transaction is rolled back");
}

#[test]
fn a_panic_inside_the_worker_surfaces_as_failed() {
    // §5.1 panic guard: the fabricated slice starts at u32::MAX. The first
    // chunk clips safely (start >= record_count => empty scan, D-116); the
    // second computes record_start + processed = u32 overflow, which panics
    // in the debug build cargo test uses. catch_unwind turns it into failed.
    let db = fresh_db("panic");
    let store = Arc::new(FolderStore::open(&db).expect("store opens"));
    let key = "panic-test-key";
    let tree = vec![root_node(), folder_node(1)];
    store.replace_tree(key, &tree).expect("tree committed");
    let mut slices = HashMap::new();
    slices.insert(1, FolderSlice { record_start: u32::MAX, record_count: 200 });
    let prog = Arc::new(Progress::new(0));
    let abort = Arc::new(AtomicBool::new(false));
    let join = worker::spawn(
        MAILS,
        store,
        key,
        &tree,
        Some(TABLE),
        &slices,
        Arc::clone(&prog),
        abort,
    );
    join.join().expect("catch_unwind swallowed the panic: join returns Ok");
    let snap = prog.snapshot();
    assert!(
        snap.failed && !snap.done && !snap.aborted,
        "a panic inside the worker becomes failed, never an unwinding thread: {snap:?}"
    );
}
