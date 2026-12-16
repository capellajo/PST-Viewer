//! pstcore::open — the open path (technical-design §3.1, §5.1).
//!
//! The payload types are the contract §3.1 fixes. `open()` runs the stages in
//! the order §3.1 fixes: bounded header read → signature/format-version check
//! → root-node resolution → folder walk. With an index database configured it
//! then writes the folder tree to the store synchronously and spawns the
//! indexing worker (FEAT-003, D-107/D-108); it still returns before any mail
//! is read. The header stage lives in `header.rs` (task 3); the root
//! resolution and walk live in `structure.rs` (task 4). Errors are values,
//! never exceptions (§2).

pub mod header;
pub mod read;
pub mod records;
pub mod structure;

use crate::index;
use std::collections::HashMap;
use std::fs::File;
use std::sync::atomic::{AtomicBool, AtomicU64, Ordering};
use std::sync::{Arc, Mutex, OnceLock};
use std::thread::JoinHandle;

/// Opaque handle to an opened PST, issued by `open` and released by `close`.
pub type PstHandle = u64;

/// One node of the folder tree as the parser returns it (§3.1).
///
/// `tree` is breadth-first: every parent appears before its children.
/// `count_provisional` is `true` because message entries are enumerated only
/// by FEAT-003 — the UI renders "≈ 123" honestly (§4).
#[derive(Debug, Clone, PartialEq, Eq)]
pub struct FolderNode {
    pub id: u64,
    pub parent_id: Option<u64>,
    pub depth: u32,
    pub name: String,
    pub mail_count: u32,
    pub count_provisional: bool,
    /// Per-folder damage marker (D-105): true when at least one of this node's
    /// child references failed to resolve, i.e. its subtree is provably
    /// incomplete. The root container can carry the flag too (§3.1).
    pub damaged: bool,
}

/// Walk state carried in the outcome (§3.1: two distinct causes, two bits).
///
/// §3.1 names only the bits; §5.1 names the triggers. This bitfield newtype
/// pins them as plain integers so the bridge (§3.2) can mirror the field
/// without the Rust enum leaking across the ABI. D-103 narrowed bit 0 to
/// cap-truncation only; the short-read/unusable-record cause moved to bit 1.
#[derive(Debug, Clone, Copy, PartialEq, Eq, Default)]
pub struct OpenFlags(pub u32);

impl OpenFlags {
    /// Set when the 2 MiB / 2 s / 10 000-node cap ended the walk early (§5.1, D-006).
    pub const TRUNCATED: OpenFlags = OpenFlags(1);
    /// Set when the walk hit at least one short read or unusable record
    /// (§3.1 damage semantics, D-103/D-105).
    pub const DAMAGED: OpenFlags = OpenFlags(2);

    pub fn contains(&self, flag: OpenFlags) -> bool {
        self.0 & flag.0 == flag.0
    }
}

/// The contract error enum (§3.1). Every stage failure maps to one of these;
/// nothing escapes `open()` as an exception (§2).
#[derive(Debug, Clone, PartialEq, Eq)]
pub enum PstError {
    NotAPst,
    IoMissing,
    IoPermission,
    IoLocked,
    UnsupportedFormat,
    Encrypted,
    BadStructure,
    InvalidArgument,
    Internal,
}

/// The payload `open()` returns (§3.1).
#[derive(Debug, Clone, PartialEq, Eq)]
pub struct OpenOutcome {
    pub handle: PstHandle,
    pub tree: Vec<FolderNode>,
    pub total_folders: u32,
    pub total_mail_estimate: u32,
    pub flags: OpenFlags,
}

/// What a live handle owns (FEAT-003, D-111): the read-only `File` (whose
/// flock lasts until it drops, so close is the only unlock path), the worker
/// thread — `None` when no index was configured or the store write failed —
/// the shared progress atomics, the abort flag, and the store key so close
/// can purge exactly this file's rows (AC-05).
struct HandleState {
    // Held purely for its lifetime: dropping it releases the read-only file
    // and its flock (D-111). It is never read.
    _file: File,
    worker_join: Option<JoinHandle<()>>,
    progress: Arc<index::worker::Progress>,
    abort: Arc<AtomicBool>,
    pst_key: String,
    /// The store this handle opened (T5): snapshot and mail-list queries read
    /// live rows through it (D-117). `None` when no index was configured or
    /// the store write failed — §3.1's no-op convention then answers with zero
    /// rows instead of an error.
    store: Option<Arc<index::FolderStore>>,
    /// Folder name C-strings in payload order (root container skipped), built
    /// once at open. Snapshot `name` pointers borrow these (§3.3): a 250 ms
    /// poll (D-114) would otherwise leak a fresh `CString` every time. Valid
    /// for the handle's lifetime; freed when the state drops at close.
    abi_names: Vec<std::ffi::CString>,
}

/// Live read-only handles, keyed by the opaque id (§3.1: "live read-only
/// handle + root id"). `OnceLock` because `Mutex::new(HashMap::new())` is not
/// a `const` static initializer; handle 0 is never issued, so it stays the
/// ABI's "no handle" sentinel (§3.2 rule 4).
static HANDLES: OnceLock<Mutex<HashMap<PstHandle, HandleState>>> = OnceLock::new();
static NEXT_HANDLE: AtomicU64 = AtomicU64::new(1);

fn registry() -> &'static Mutex<HashMap<PstHandle, HandleState>> {
    HANDLES.get_or_init(|| Mutex::new(HashMap::new()))
}

/// Open a PST read-only and run the stages §3.1 fixes, in order.
pub fn open(path: &str) -> Result<OpenOutcome, PstError> {
    if path.is_empty() {
        return Err(PstError::InvalidArgument);
    }

    // Stage 1: the only open call in the crate, strictly read-only (§5.1, FR-FILE-006).
    let mut file = read::open_read_only(path).map_err(|e| read::map_io_error(&e))?;

    // Stage 2: bounded 64-byte head, signature and format version (§5.1).
    let header = header::check_header(&mut file)?;

    // Stages 3 and 4: root-node resolution and the bounded breadth-first
    // folder walk (§3.1, §5.1, D-005/D-006).
    let walk = structure::walk(&mut file, &header)?;

    // The root container is a node but not a folder: total_folders counts the
    // entries below it. The estimate saturates so a pathological tree cannot
    // wrap (AC-09: caps bound behaviour, not correctness of the sum).
    let tree = walk.tree;
    let total_folders = (tree.len() - 1) as u32;
    let estimate = tree
        .iter()
        .fold(0u32, |acc, node| acc.saturating_add(node.mail_count));

    // FEAT-003 (D-107/D-108): with an index database configured, the folder
    // tree lands in the store synchronously — the tree snapshot is readable
    // before the first progress poll — and the mail worker is spawned only
    // after that write, so mail rows always have their folder rows (FK). An
    // index failure never fails the open (§5.3, ADR-004): note it on stderr
    // and report a terminal, empty progress instead.
    let progress = Arc::new(index::worker::Progress::new(estimate));
    let abort = Arc::new(AtomicBool::new(false));
    let mut worker_join = None;
    let mut key = String::new();
    let mut store_slot: Option<Arc<index::FolderStore>> = None;
    let mut abi_names: Vec<std::ffi::CString> = Vec::new();
    if let Some(db) = index::index_db_path() {
        let size = std::fs::metadata(path).map(|m| m.len()).unwrap_or(0);
        key = index::pst_key(path, size);
        match index::FolderStore::open(&db) {
            Ok(store) => {
                let store = Arc::new(store);
                match store.replace_tree(&key, &tree) {
                    Ok(_) => {
                        // Cache the name strings once (T5): ids and names are
                        // stable while the handle lives — only counts move
                        // (D-110) — so snapshot polls borrow them instead of
                        // allocating a fresh CString every 250 ms (D-114).
                        abi_names = tree
                            .iter()
                            .skip(1)
                            .map(|node| {
                                std::ffi::CString::new(node.name.clone())
                                    .unwrap_or_else(|_| std::ffi::CString::new("").expect("empty CString"))
                            })
                            .collect();
                        store_slot = Some(Arc::clone(&store));
                        worker_join = Some(index::worker::spawn(
                            path,
                            store,
                            &key,
                            &tree,
                            walk.item_table,
                            &walk.folder_slices,
                            Arc::clone(&progress),
                            Arc::clone(&abort),
                        ));
                    }
                    Err(e) => {
                        eprintln!("pstcore: index write failed ({e}); indexing skipped");
                        progress.finished_no_index();
                    }
                }
            }
            Err(e) => {
                eprintln!("pstcore: index db unusable ({e}); indexing skipped");
                progress.finished_no_index();
            }
        }
    } else {
        // No index configured: progress is terminal from the start, the shell
        // never polls (D-114 skips polling on done).
        progress.finished_no_index();
    }

    let handle = NEXT_HANDLE.fetch_add(1, Ordering::Relaxed);
    match registry().lock() {
        Ok(mut map) => {
            map.insert(
                handle,
                HandleState {
                    _file: file,
                    worker_join,
                    progress,
                    abort,
                    pst_key: key,
                    store: store_slot,
                    abi_names,
                },
            );
        }
        Err(_) => {
            // Don't orphan a spawned thread: abort it and join before the error.
            abort.store(true, Ordering::Relaxed);
            if let Some(join) = worker_join {
                let _ = join.join();
            }
            return Err(PstError::Internal);
        }
    }

    Ok(OpenOutcome {
        handle,
        tree,
        total_folders,
        total_mail_estimate: estimate,
        flags: walk.flags,
    })
}

/// Release the handle. `close(0)` is a no-op (§3.2 boundary rule 4); an
/// unknown handle closes silently. Closing means: abort the worker, join it,
/// purge this key's rows from the store (AC-05), then drop the `File` — the
/// flock ends exactly when the handle dies (D-111).
pub fn close(handle: PstHandle) {
    if handle == 0 {
        return;
    }
    let state = match registry().lock() {
        Ok(mut map) => map.remove(&handle),
        Err(_) => return,
    };
    let Some(state) = state else {
        return;
    };
    state.abort.store(true, Ordering::Relaxed);
    if let Some(join) = state.worker_join {
        // The worker wraps its body in catch_unwind (§5.1 guard), so join
        // never propagates a panic into the caller.
        let _ = join.join();
    }
    if let Some(db) = index::index_db_path() {
        match index::FolderStore::open(&db) {
            Ok(store) => {
                if let Err(e) = store.purge(&state.pst_key) {
                    eprintln!("pstcore: index purge failed ({e})");
                }
            }
            Err(e) => eprintln!("pstcore: index purge skipped ({e})"),
        }
    }
    // state.file drops here: the read-only file and its lock are released.
}

/// Current progress snapshot for a live handle; `None` for an unknown handle
/// (the ABI maps that to `PST_ERR_ARG`, §3.2 rule 4).
pub fn progress(handle: PstHandle) -> Option<index::worker::ProgressSnapshot> {
    let map = registry().lock().ok()?;
    map.get(&handle).map(|state| state.progress.snapshot())
}

/// Set the abort flag for a live handle (D-110). Returns `false` only for an
/// unknown handle; cancelling a worker that already reached a terminal state
/// is a no-op that still reports success.
pub fn cancel(handle: PstHandle) -> bool {
    let map = match registry().lock() {
        Ok(map) => map,
        Err(_) => return false,
    };
    match map.get(&handle) {
        Some(state) => {
            if !state.progress.is_terminal() {
                state.abort.store(true, Ordering::Relaxed);
            }
            true
        }
        None => false,
    }
}

/// Live folder rows for a handle in rowid order — the same payload order
/// `pst_open` marshalled — plus the handle's cached name pointers (T5, §3.3).
/// `None` for an unknown handle; `Ok(vec![])` when no index was configured:
/// the snapshot answers with zero rows, never an error (§3.1 no-op).
pub fn folder_snapshot_rows(
    handle: PstHandle,
) -> Option<Result<Vec<index::FolderRow>, index::IndexError>> {
    let map = registry().lock().ok()?;
    let state = map.get(&handle)?;
    Some(match state.store.as_ref() {
        Some(store) => store.all_folders(&state.pst_key),
        None => Ok(Vec::new()),
    })
}

/// Cached name pointers for a handle's snapshot rows (payload order, root
/// container already skipped by the caller in `abi.rs`). `None` for unknown
/// handles. The pointers stay valid until the handle is closed (D-111).
pub fn snapshot_names(handle: PstHandle) -> Option<Vec<*const u8>> {
    let map = registry().lock().ok()?;
    let state = map.get(&handle)?;
    Some(state.abi_names.iter().map(|s| s.as_ptr() as *const u8).collect())
}

/// One page of mail rows for a live handle (T5). `None` for an unknown
/// handle; `Ok(vec![])` without a store, mirroring the progress no-op
/// convention (§3.1). The `limit` cap itself is applied in `abi.rs` (§3.3
/// says "in the bridge", but rule 5 forbids logic there — recorded deviation).
pub fn mail_rows(
    handle: PstHandle,
    folder_id: u64,
    offset: u32,
    limit: u32,
) -> Option<Result<Vec<index::MailRow>, index::IndexError>> {
    let map = registry().lock().ok()?;
    let state = map.get(&handle)?;
    Some(match state.store.as_ref() {
        Some(store) => store.list_mails(&state.pst_key, folder_id, offset, limit),
        None => Ok(Vec::new()),
    })
}

/// How many handles are currently live (AC-04: never two for the same file at
/// once — the shell closes before the next open; tests pin the count).
pub fn live_handle_count() -> usize {
    registry().lock().map(|map| map.len()).unwrap_or(0)
}
