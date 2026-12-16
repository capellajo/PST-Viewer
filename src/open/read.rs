//! pstcore::open::read — the only IO primitive of the open path (§5.1).
//!
//! Read-only guarantee (FR-FILE-006): this is the *only* place in the crate
//! that opens a PST file, and it opens it with `read(true)` and nothing else.
//! `tests/open_read_only.rs` enforces that mechanically, and the immutability
//! test in `tests/header_check.rs` proves it on real fixtures.

use std::fs::File;
use std::fs::OpenOptions;
use std::io::{Read, Seek};
#[cfg(unix)]
use std::os::unix::io::AsRawFd;

/// `read_at` never reads more than 64 KiB in one call (§5.1).
pub const MAX_READ_LEN: usize = 64 * 1024;

/// Open a file strictly read-only, then probe whether it is locked.
///
/// No write, no truncate, no create (FR-FILE-006). After the open succeeds,
/// stage 2 of §3.1 asks one further question (D-102): can an **exclusive
/// advisory** lock be acquired on this descriptor? `LOCK_NB` makes the probe
/// return immediately instead of waiting, so a file another process holds
/// surfaces as an error the caller can map to `IoLocked` — std's `open()`
/// cannot tell a locked file apart from any other IO failure. The probe is
/// purely advisory and releases its own lock at once: it tests lockability,
/// it never claims the file.
pub fn open_read_only(path: &str) -> std::io::Result<File> {
    let file = OpenOptions::new().read(true).open(path)?;
    probe_advisory_lock(&file)?;
    Ok(file)
}

/// Non-blocking exclusive-lock probe (§3.1 stage 2, D-102).
///
/// `Ok(())` means nobody else holds the file; the error carries the errno of
/// the refused `flock` (`EWOULDBLOCK`/`EBUSY` on Linux), which
/// `map_io_error` turns into `IoLocked`.
#[cfg(unix)]
fn probe_advisory_lock(file: &File) -> std::io::Result<()> {
    let fd = file.as_raw_fd();
    // SAFETY: `fd` is a descriptor of the file this function just opened, and
    // `LOCK_NB` guarantees `flock` returns without blocking (§5.1 bounded IO).
    let rc = unsafe { libc::flock(fd, libc::LOCK_EX | libc::LOCK_NB) };
    if rc != 0 {
        return Err(std::io::Error::last_os_error());
    }
    // Release immediately so the probe never holds the file it merely tested.
    unsafe { libc::flock(fd, libc::LOCK_UN) };
    Ok(())
}

/// `flock` is a unix mechanism. On a platform without it the probe cannot
/// report anything truthful, so it reports nothing: `IoLocked` is simply never
/// produced there rather than produced wrongly. Outlook's Windows
/// share-mode lock remains an open item (§8, DEF-001).
#[cfg(not(unix))]
fn probe_advisory_lock(_file: &File) -> std::io::Result<()> {
    Ok(())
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
/// NotFound and PermissionDenied keep their FEAT-001 mapping. The third
/// FEAT-002 cause does not come from `ErrorKind` — the lock probe's failure is
/// an errno, so it is read from `raw_os_error` before anything falls back to
/// `Internal` (D-102).
pub fn map_io_error(e: &std::io::Error) -> crate::open::PstError {
    match e.kind() {
        std::io::ErrorKind::NotFound => crate::open::PstError::IoMissing,
        std::io::ErrorKind::PermissionDenied => crate::open::PstError::IoPermission,
        _ => {
            #[cfg(unix)]
            if let Some(code) = e.raw_os_error() {
                // `EWOULDBLOCK` (== `EAGAIN` on Linux) is the refusal of a
                // non-blocking exclusive lock; `EBUSY` is the same answer some
                // platforms give. Both name the cause, so `Internal` is not
                // allowed to swallow it.
                if code == libc::EWOULDBLOCK || code == libc::EBUSY {
                    return crate::open::PstError::IoLocked;
                }
            }
            crate::open::PstError::Internal
        }
    }
}
