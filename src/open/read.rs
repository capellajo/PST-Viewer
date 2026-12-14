//! pstcore::open::read — the only IO primitive of the open path (§5.1).
//!
//! Read-only guarantee (FR-FILE-006): this is the *only* place in the crate
//! that opens a PST file, and it opens it with `read(true)` and nothing else.
//! `tests/open_read_only.rs` enforces that mechanically, and the immutability
//! test in `tests/header_check.rs` proves it on real fixtures.

use std::fs::File;
use std::fs::OpenOptions;
use std::io::{Read, Seek};

/// `read_at` never reads more than 64 KiB in one call (§5.1).
pub const MAX_READ_LEN: usize = 64 * 1024;

/// Open a file strictly read-only. No write, no truncate, no create.
pub fn open_read_only(path: &str) -> std::io::Result<File> {
    OpenOptions::new().read(true).open(path)
}

/// Read `len` bytes at `offset`, capped at `MAX_READ_LEN`.
///
/// The design names the primitive as `read_at(&file, offset, len)`; seeking
/// needs mutable access to the handle, so it takes `&mut File` — the same
/// file, still opened read-only (§5.1). A short read means the file ends
/// before `offset + len`; the returned vector holds what was actually read.
pub fn read_at(file: &mut File, offset: u64, len: usize) -> std::io::Result<Vec<u8>> {
    let len = len.min(MAX_READ_LEN);
    file.seek(std::io::SeekFrom::Start(offset))?;
    let mut buf = vec![0u8; len];
    let n = file.read(&mut buf)?;
    buf.truncate(n);
    Ok(buf)
}

/// Map an IO error of the file-open stage onto the contract enum (§3.1).
///
/// `IoLocked` is deliberately unreachable here: detecting a file locked by
/// another process is OS-specific and its behaviour is deferred to FEAT-002
/// (§6 gold-plating check), so an unclassifiable IO error is `Internal`.
pub fn map_io_error(e: &std::io::Error) -> crate::open::PstError {
    match e.kind() {
        std::io::ErrorKind::NotFound => crate::open::PstError::IoMissing,
        std::io::ErrorKind::PermissionDenied => crate::open::PstError::IoPermission,
        _ => crate::open::PstError::Internal,
    }
}
