//! pstcore::abi — the exported C-ABI surface (technical-design §3.2, §5.2).
//!
//! Design-consistent placement (recorded in tasks.md T5): §3.2 rule 2 says
//! every exported call is wrapped in `catch_unwind`. `catch_unwind` is a Rust
//! construct, and rule 5 forbids logic in the bridge — so the unwind guard
//! lives on the Rust export itself and `binding/pst_bridge.cpp` is the
//! assert-only mirror TU (enum values and struct layout pinned by
//! `static_assert`, no branching).
//!
//! Ownership (rule 3): the `folders` array and its `name` strings are heap
//! allocations owned by the result and released by `pst_result_free`, which
//! zeroes the fields so a second call is a no-op. `detail` is NULL in
//! FEAT-001 — the German message table (§3.2) is rendered by the shell in
//! T6, not by the parser core.

use crate::open::{close, open, OpenFlags, PstError, PstHandle};
use std::ffi::{CStr, CString};
use std::panic::{AssertUnwindSafe, catch_unwind};

/// §3.3: version 3 because FEAT-003 (D-107..D-110) adds the index-progress,
/// cancel, snapshot and mail-list exports.
pub const PST_ABI_VERSION: u32 = 3;
/// Number of error variants in `PstError` — must equal the C enum's
/// highest code (`PST_ERR_INTERNAL == 9`) and the header's
/// `PST_ABI_ERROR_VARIANT_COUNT`.
pub const PST_ABI_ERROR_VARIANT_COUNT: u32 = 9;

// §3.2 enum values, mirrored exactly.
const PST_OK: i32 = 0;
const PST_ERR_NOT_A_PST: i32 = 1;
const PST_ERR_IO_MISSING: i32 = 2;
const PST_ERR_IO_PERM: i32 = 3;
const PST_ERR_IO_LOCKED: i32 = 4;
const PST_ERR_UNSUPPORTED: i32 = 5;
const PST_ERR_ENCRYPTED: i32 = 6;
const PST_ERR_BAD_STRUCT: i32 = 7;
const PST_ERR_ARG: i32 = 8;
const PST_ERR_INTERNAL: i32 = 9;

/// `pst_folder` (§3.2), field-for-field.
#[repr(C)]
pub struct PstFolderAbi {
    pub id: u64,
    pub parent_id: u64,
    pub depth: u32,
    pub name: *const u8,
    pub mail_count: u32,
    pub provisional: u8,
    /// FEAT-002 (D-105): 1 when a child reference of this folder failed to
    /// resolve, so its subtree is provably incomplete.
    pub damaged: u8,
}

/// `pst_progress` (§3.3, FEAT-003), field-for-field. On LP64 this measures
/// 12 bytes — the §3.3 prose said 16; amendment D-118 pins the measured
/// value, which the bridge `static_assert`s.
#[repr(C)]
pub struct PstProgressAbi {
    pub mails_indexed: u32,
    pub mail_estimate: u32,
    pub done: u8,
    pub aborted: u8,
    pub failed: u8,
}

/// `pst_mail` (§3.3, FEAT-003), field-for-field. `subject`/`sender`/`sent_at`
/// are heap strings leaked per row and reclaimed by `pst_mail_free`
/// (§3.2 rule 3, applied row-wise); interior NULs are stripped when
/// marshalling so the C strings are well-formed. Measured 64 bytes on LP64
/// (D-118: the §3.3 prose said 56).
#[repr(C)]
pub struct PstMailAbi {
    pub id: u64,
    pub folder_id: u64,
    pub subject: *const u8,
    pub sender: *const u8,
    pub sent_at: *const u8,
    pub is_read: u8,
    pub attachment_count: u32,
    pub body_offset: u64,
    pub body_length: u64,
}

/// `pst_open_result` (§3.2), field-for-field.
#[repr(C)]
pub struct PstOpenResultAbi {
    pub code: i32,
    pub handle: u64,
    pub folders: *const PstFolderAbi,
    pub folder_count: u32,
    pub mail_estimate: u32,
    pub flags: u8,
    pub detail: *const u8,
}

const EMPTY_RESULT: PstOpenResultAbi = PstOpenResultAbi {
    code: PST_OK,
    handle: 0,
    folders: std::ptr::null(),
    folder_count: 0,
    mail_estimate: 0,
    flags: 0,
    detail: std::ptr::null(),
};

const EMPTY_PROGRESS: PstProgressAbi = PstProgressAbi {
    mails_indexed: 0,
    mail_estimate: 0,
    done: 0,
    aborted: 0,
    failed: 0,
};

/// §3.2 rule 2: no Rust panic may cross the boundary.
fn guarded<F: FnOnce() -> i32>(f: F) -> i32 {
    match catch_unwind(AssertUnwindSafe(f)) {
        Ok(code) => code,
        Err(_) => PST_ERR_INTERNAL,
    }
}

/// Mapping from `PstError` to the §3.2 codes. Public so the enum-sync test
/// (`tests/abi_layout.rs`) can walk every variant against its code.
pub fn map_error(error: &PstError) -> i32 {
    match error {
        PstError::NotAPst => PST_ERR_NOT_A_PST,
        PstError::IoMissing => PST_ERR_IO_MISSING,
        PstError::IoPermission => PST_ERR_IO_PERM,
        PstError::IoLocked => PST_ERR_IO_LOCKED,
        PstError::UnsupportedFormat => PST_ERR_UNSUPPORTED,
        PstError::Encrypted => PST_ERR_ENCRYPTED,
        PstError::BadStructure => PST_ERR_BAD_STRUCT,
        PstError::InvalidArgument => PST_ERR_ARG,
        PstError::Internal => PST_ERR_INTERNAL,
    }
}

/// Marshalling only — ordering, count semantics and error mapping are
/// already decided in Rust (§3.2 rule 5).
fn marshal(out: &mut PstOpenResultAbi, handle: PstHandle, tree: &[crate::open::FolderNode], flags: OpenFlags) {
    // The root container is a node but not a folder (§4: folders are the
    // entries below it), so the array starts at depth 1. Its id is 0, which
    // is exactly what §3.2's "parent_id 0 = root container" means.
    let folders: Vec<PstFolderAbi> = tree
        .iter()
        .skip(1)
        .map(|node| PstFolderAbi {
            id: node.id,
            // Every walkable folder has a parent (the root container or
            // another folder); a missing parent cannot happen in the BFS
            // tree, but 0 is the ABI's root marker, so fall back to it.
            parent_id: node.parent_id.unwrap_or(0),
            depth: node.depth,
            // Leaked per folder; reclaimed by pst_result_free (rule 3).
            name: CString::new(node.name.clone())
                .unwrap_or_else(|_| CString::new("").expect("empty CString"))
                .into_raw() as *const u8,
            mail_count: node.mail_count,
            provisional: node.count_provisional as u8,
            damaged: node.damaged as u8,
        })
        .collect();
    let count = folders.len();
    let estimate = folders
        .iter()
        .fold(0u32, |acc, f| acc.saturating_add(f.mail_count));

    out.handle = handle;
    out.folder_count = count as u32;
    out.mail_estimate = estimate;
    // §3.2 flags byte: bit 0 = the walk stopped at a cap, bit 1 = a reference
    // failed to resolve somewhere in the walk (FEAT-002, D-103).
    out.flags = (flags.contains(OpenFlags::TRUNCATED) as u8)
        | (flags.contains(OpenFlags::DAMAGED) as u8) << 1;
    // An empty array must be NULL, not Vec::as_ptr's dangling non-null
    // pointer: rule 3 makes the caller's pst_result_free the owner, and a
    // dangling pointer there is not a valid allocation to reclaim.
    if count == 0 {
        out.folders = std::ptr::null();
    } else {
        out.folders = folders.as_ptr();
        // Hand ownership of the buffer (collect() leaves capacity == len) to
        // the C caller; pst_result_free reabsorbs it (§3.2 rule 3).
        std::mem::forget(folders);
    }
}

#[no_mangle]
extern "C" fn pst_open(path: *const u8, out: *mut PstOpenResultAbi) -> i32 {
    guarded(|| {
        // Rule 1: a null result pointer cannot be written — return the code.
        if out.is_null() {
            return PST_ERR_ARG;
        }
        // Rule 1: `out` is always initialised before returning.
        unsafe { *out = EMPTY_RESULT };
        if path.is_null() {
            unsafe { (*out).code = PST_ERR_ARG };
            return PST_ERR_ARG;
        }
        let text = match unsafe { CStr::from_ptr(path as *const std::ffi::c_char) }.to_str() {
            Ok(s) => s,
            Err(_) => {
                unsafe { (*out).code = PST_ERR_ARG };
                return PST_ERR_ARG;
            }
        };
        match open(text) {
            Ok(outcome) => {
                // FEAT-003 (D-107): indexing is no longer a seam here. `open()`
                // writes the tree (PST_INDEX_DB-gated) and spawns the worker
                // itself, so no second `replace_tree` can clobber the rows the
                // worker is about to fill. A store failure still never fails
                // the open — the shell renders from the payload (ADR-004).
                marshal(unsafe { &mut *out }, outcome.handle, &outcome.tree, outcome.flags);
                unsafe { (*out).code = PST_OK };
                PST_OK
            }
            Err(error) => {
                let code = map_error(&error);
                unsafe { (*out).code = code };
                code
            }
        }
    })
}

#[no_mangle]
extern "C" fn pst_close(handle: u64) -> i32 {
    guarded(|| {
        // Rule 4: handle 0 is the ABI's "no handle" sentinel and a no-op;
        // `open::close` already ignores unknown handles.
        close(handle as PstHandle);
        PST_OK
    })
}

#[no_mangle]
extern "C" fn pst_result_free(out: *mut PstOpenResultAbi) {
    guarded(|| {
        if !out.is_null() {
            unsafe {
                let result = &mut *out;
                if !result.folders.is_null() {
                    // marshal's collect() leaves capacity == count, so the
                    // reabsorbed Vec releases exactly the handed-over buffer.
                    // Each leaked name CString is dropped individually first.
                    let count = result.folder_count as usize;
                    let folders = Vec::from_raw_parts(result.folders as *mut PstFolderAbi, count, count);
                    for folder in folders {
                        if !folder.name.is_null() {
                            drop(CString::from_raw(folder.name as *mut std::ffi::c_char));
                        }
                    }
                }
                if !result.detail.is_null() {
                    drop(CString::from_raw(result.detail as *mut std::ffi::c_char));
                }
                // Zeroing makes a second pst_result_free a no-op (rule 3).
                *result = EMPTY_RESULT;
            }
        }
        0
    });
}

#[no_mangle]
extern "C" fn pst_abi_version() -> u32 {
    guarded(|| PST_ABI_VERSION as i32) as u32
}

/// Contract-test support for §5.2's enum-sync check: the C header pins
/// `PST_ABI_ERROR_VARIANT_COUNT` and the suite asserts the two agree.
/// `std::mem::variant_count` is still unstable on this toolchain, so the
/// count is the Rust-side constant — kept honest by `tests/abi_layout.rs`,
/// which matches every `PstError` variant against its §3.2 code (the
/// exhaustive `map_error` match makes an unmapped new variant a compile
/// error).
#[no_mangle]
extern "C" fn pst_abi_variant_count() -> u32 {
    PST_ABI_ERROR_VARIANT_COUNT
}

/// Leak a NUL-sanitised C string (interior NULs dropped so the C side can
/// `strlen` it); ownership is handed to the caller (§3.2 rule 3).
fn leak_cstring(text: &str) -> *const u8 {
    CString::new(text.replace('\0', ""))
        .unwrap_or_else(|_| CString::new("").expect("empty CString"))
        .into_raw() as *const u8
}

/// §3.3: live progress of the worker attached to `handle`. Unknown or zero
/// handle → `PST_ERR_ARG` with `out` zero-initialised first, so the caller
/// never reads uninitialised memory (§3.2 rule 1). Without an index
/// configured the worker never starts and the state is `done=1,
/// mails_indexed=0` (§3.1).
#[no_mangle]
extern "C" fn pst_index_progress(handle: u64, out: *mut PstProgressAbi) -> i32 {
    guarded(|| {
        if out.is_null() {
            return PST_ERR_ARG;
        }
        unsafe { *out = EMPTY_PROGRESS };
        let snap = match crate::open::progress(handle) {
            Some(snap) => snap,
            None => return PST_ERR_ARG,
        };
        unsafe {
            *out = PstProgressAbi {
                mails_indexed: snap.mails_indexed,
                mail_estimate: snap.mail_estimate,
                done: snap.done as u8,
                aborted: snap.aborted as u8,
                failed: snap.failed as u8,
            };
        }
        PST_OK
    })
}

/// §3.3: request abort of the worker for `handle`. Between-chunk semantics
/// (D-110): the flag is checked at the top of the next chunk, so the current
/// 100-record chunk always commits. Cancelling an already-finished worker is
/// a no-op returning `PST_OK`; only an unknown handle errors.
#[no_mangle]
extern "C" fn pst_index_cancel(handle: u64) -> i32 {
    guarded(|| {
        if crate::open::cancel(handle) {
            PST_OK
        } else {
            PST_ERR_ARG
        }
    })
}

/// §3.3: re-marshals the live `folders` rows (verified counts, provisional
/// flags) in rowid order — the same payload order as `pst_open`, root
/// container excluded. Returns the number of rows written (>= 0) on success
/// and an error code on failure. `max` bounds the write; the name pointers
/// borrow the handle's cached strings, so a 250 ms poll (D-114) allocates
/// nothing. No index configured → zero rows, `PST_OK` (§3.1 no-op).
#[no_mangle]
extern "C" fn pst_folder_snapshot(handle: u64, out: *mut PstFolderAbi, max: u32) -> i32 {
    guarded(|| {
        if out.is_null() {
            return PST_ERR_ARG;
        }
        let rows = match crate::open::folder_snapshot_rows(handle) {
            Some(Ok(rows)) => rows,
            Some(Err(_)) => return PST_ERR_INTERNAL,
            None => return PST_ERR_ARG,
        };
        let names = crate::open::snapshot_names(handle).unwrap_or_default();
        // rowid order == insert order == payload order; row[0] is the root
        // container, which is not a folder (§4), and `names` starts after it.
        let written: Vec<PstFolderAbi> = rows
            .iter()
            .skip(1)
            .take(max as usize)
            .enumerate()
            .map(|(i, row)| PstFolderAbi {
                id: row.id,
                parent_id: row.parent_id.unwrap_or(0),
                depth: row.depth,
                name: names.get(i).copied().unwrap_or(std::ptr::null()),
                mail_count: row.mail_count,
                provisional: row.count_provisional as u8,
                damaged: row.damaged as u8,
            })
            .collect();
        if !written.is_empty() {
            unsafe {
                std::ptr::copy_nonoverlapping(written.as_ptr(), out, written.len());
            }
        }
        written.len() as i32
    })
}

/// §3.3: one page of indexed mails for `folder_id`, ordered by id. Returns
/// `PST_OK` and writes `*out_count` (rows written); the strings are leaked
/// per row and must be released with `pst_mail_free`. §3.3 caps `limit` at
/// 100 "in the bridge" — rule 5 forbids logic there, so the cap lives here
/// (deviation recorded in tasks.md T5). Unknown handle → `PST_ERR_ARG`.
#[no_mangle]
extern "C" fn pst_mail_list(
    handle: u64,
    folder_id: u64,
    offset: u32,
    limit: u32,
    out: *mut PstMailAbi,
    out_count: *mut u32,
) -> i32 {
    guarded(|| {
        if out.is_null() || out_count.is_null() {
            if !out_count.is_null() {
                unsafe { *out_count = 0 };
            }
            return PST_ERR_ARG;
        }
        unsafe { *out_count = 0 };
        let limit = limit.min(100);
        let rows = match crate::open::mail_rows(handle, folder_id, offset, limit) {
            Some(Ok(rows)) => rows,
            Some(Err(_)) => return PST_ERR_INTERNAL,
            None => return PST_ERR_ARG,
        };
        let mails: Vec<PstMailAbi> = rows
            .iter()
            .map(|row| PstMailAbi {
                // Mail ids are SQLite rowids (i64); the ABI sees them as
                // unsigned (§3.3) — the cast is lossless for rowids.
                id: row.id as u64,
                folder_id: row.folder_id,
                subject: leak_cstring(&row.subject),
                sender: row
                    .sender
                    .as_ref()
                    .map(|s| leak_cstring(s))
                    .unwrap_or(std::ptr::null()),
                sent_at: row
                    .sent_at
                    .as_ref()
                    .map(|s| leak_cstring(s))
                    .unwrap_or(std::ptr::null()),
                is_read: row.is_read as u8,
                attachment_count: row.attachment_count,
                body_offset: row.body_offset,
                body_length: row.body_length,
            })
            .collect();
        if !mails.is_empty() {
            unsafe {
                std::ptr::copy_nonoverlapping(mails.as_ptr(), out, mails.len());
            }
        }
        unsafe { *out_count = mails.len() as u32 };
        PST_OK
    })
}

/// §3.3: release the strings of `count` mail rows and zero the pointers, so
/// a second `pst_mail_free` on the same buffer is a no-op (§3.2 rule 3).
#[no_mangle]
extern "C" fn pst_mail_free(mails: *mut PstMailAbi, count: u32) {
    guarded(|| {
        if !mails.is_null() && count > 0 {
            unsafe {
                let items = std::slice::from_raw_parts_mut(mails, count as usize);
                for mail in items {
                    for ptr in [&mut mail.subject, &mut mail.sender, &mut mail.sent_at] {
                        if !ptr.is_null() {
                            drop(CString::from_raw(*ptr as *mut std::ffi::c_char));
                            *ptr = std::ptr::null();
                        }
                    }
                }
            }
        }
        0
    });
}

/// Deliberately panicking path, built only for the contract run
/// (`--features panic-probe`), proving §3.2 rule 2: a Rust panic surfaces
/// as PST_ERR_INTERNAL, never as an unwind across the boundary.
#[cfg(feature = "panic-probe")]
#[no_mangle]
extern "C" fn pst_probe_panic() -> i32 {
    guarded(|| {
        panic!("probe: deliberate panic inside the ABI guard");
    })
}
