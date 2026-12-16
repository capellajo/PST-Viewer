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

/// §3.2: version 2 because FEAT-002 (D-103) added `damaged` to `pst_folder`.
pub const PST_ABI_VERSION: u32 = 2;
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
                // §5.3: OpenController indexes the tree on success. §3.2 has no
                // store export and rule 5 keeps logic in Rust, so the write
                // enters through this Rust seam (PST_INDEX_DB-gated). A store
                // failure is logged to stderr but never fails the open — the
                // shell renders from the payload (ADR-004).
                if let Err(e) = crate::index::index_tree_on_open(text, &outcome.tree) {
                    eprintln!("pstcore: index write failed: {e}");
                }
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
