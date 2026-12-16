//! pstcore::open — the open path (technical-design §3.1, §5.1).
//!
//! The payload types are the contract §3.1 fixes. `open()` runs the stages in
//! the order §3.1 fixes: bounded header read → signature/format-version check
//! → root-node resolution → folder walk, and returns before any indexing
//! starts (that is FEAT-003's job). The header stage lives in `header.rs`
//! (task 3); the root resolution and walk live in `structure.rs` (task 4).
//! Errors are values, never exceptions (§2).

pub mod header;
pub mod read;
pub mod records;
pub mod structure;

use std::collections::HashMap;
use std::fs::File;
use std::sync::atomic::{AtomicU64, Ordering};
use std::sync::{Mutex, OnceLock};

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

/// Live read-only handles, keyed by the opaque id (§3.1: "live read-only
/// handle + root id"). `OnceLock` because `Mutex::new(HashMap::new())` is not
/// a `const` static initializer; handle 0 is never issued, so it stays the
/// ABI's "no handle" sentinel (§3.2 rule 4).
static HANDLES: OnceLock<Mutex<HashMap<PstHandle, File>>> = OnceLock::new();
static NEXT_HANDLE: AtomicU64 = AtomicU64::new(1);

fn registry() -> &'static Mutex<HashMap<PstHandle, File>> {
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

    let handle = NEXT_HANDLE.fetch_add(1, Ordering::Relaxed);
    match registry().lock() {
        Ok(mut map) => { map.insert(handle, file); }
        Err(_) => return Err(PstError::Internal),
    }

    // The root container is a node but not a folder: total_folders counts the
    // entries below it. The estimate saturates so a pathological tree cannot
    // wrap (AC-09: caps bound behaviour, not correctness of the sum).
    let tree = walk.tree;
    let total_folders = (tree.len() - 1) as u32;
    let estimate = tree
        .iter()
        .fold(0u32, |acc, node| acc.saturating_add(node.mail_count));

    Ok(OpenOutcome {
        handle,
        tree,
        total_folders,
        total_mail_estimate: estimate,
        flags: walk.flags,
    })
}

/// Release the handle. `close(0)` is a no-op (§3.2 boundary rule 4); an
/// unknown handle closes silently — the file is dropped by the map either way.
pub fn close(handle: PstHandle) {
    if handle == 0 {
        return;
    }
    if let Ok(mut map) = registry().lock() {
        map.remove(&handle);
    }
}
