//! pstcore::open — the open path (technical-design §3.1, §5.1).
//!
//! The payload types are the contract §3.1 fixes; the header stage (T3) and
//! the structure walk (T4) land in `header.rs` and `structure.rs` and produce
//! them. Errors are values, never exceptions (§2).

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
}
