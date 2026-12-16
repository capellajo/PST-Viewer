//! pstcore::open::header — the bounded header stage (§5.1).
//!
//! Stage one of `open()` (§3.1): a 64-byte read of the file head, the `PST`
//! signature, and the format-version field. Everything else is a `PstError`
//! value — never an exception (§2).

use crate::open::PstError;
use super::read;

const SIGNATURE: &[u8] = b"PST";
/// §5.1: the header read is bounded to 64 bytes.
const HEADER_READ_BYTES: usize = 64;
/// §5.1: anything shorter cannot be a PST at all.
const MIN_PST_FILE_BYTES: u64 = 512;

/// The Unicode-PST format version the parser accepts (0x13). An ANSI-PST head
/// reports 0x09 and is `UnsupportedFormat` (§3.1, TBD-002).
const UNICODE_FORMAT_VERSION: u32 = 0x13;

/// §3.1 stage 3, D-101: the 16-byte format GUID lives at header bytes 8..24.
/// A head with intact magic and the accepted version whose GUID matches none of
/// the recognized prefixes is reported as `Encrypted` (UC-001 3b).
///
/// The Unicode-PST GUID begins `B8 06 …`; the ANSI prefix `47 F0 …` is kept only
/// as a belt-and-braces alias — ANSI heads report version 0x09 and are already
/// caught by the version check one stage earlier.
const UNICODE_GUID_PREFIX: [u8; 2] = [0xB8, 0x06];
const ANSI_GUID_PREFIX: [u8; 2] = [0x47, 0xF0];

/// D-101 heuristic: does the head carry a recognized PST format GUID?
///
/// This is a heuristic, not a proof of encryption (D-101): a corrupt-but-not
/// encrypted head can trip it. The message row wording („verschlüsselt oder
/// passwortgeschützt“, §3.3) covers both readings honestly.
fn header_guid_recognized(head: &[u8; HEADER_READ_BYTES]) -> bool {
    head[8..10] == UNICODE_GUID_PREFIX || head[8..10] == ANSI_GUID_PREFIX
}

#[derive(Debug, Clone, PartialEq, Eq)]
pub struct HeaderInfo {
    pub format_version: u32,
    pub file_size: u64,
}

/// Verify the file head. `file` must already be open read-only (§5.1).
pub fn check_header(file: &mut std::fs::File) -> Result<HeaderInfo, PstError> {
    let file_size = file.metadata().map_err(|e| read::map_io_error(&e))?.len();

    // §5.1: files under 512 bytes are not PST files, truncated head or not.
    if file_size < MIN_PST_FILE_BYTES {
        return Err(PstError::NotAPst);
    }

    let head = read::read_at(file, 0, HEADER_READ_BYTES).map_err(|e| read::map_io_error(&e))?;
    if head.len() < SIGNATURE.len() || &head[..SIGNATURE.len()] != SIGNATURE {
        return Err(PstError::NotAPst);
    }

    // The version field lives at bytes 3..7, inside the guaranteed 512-byte
    // head, so the read is always long enough here.
    let version = u32::from_le_bytes([head[3], head[4], head[5], head[6]]);
    if version != UNICODE_FORMAT_VERSION {
        return Err(PstError::UnsupportedFormat);
    }

    // §3.1 stage 3 / D-101: magic and version are intact but the format GUID
    // says this is not a PST we can read. The head is exactly
    // HEADER_READ_BYTES long here (the file is at least 512 bytes and the read
    // bound is 64), so the 8..24 window is always in range; the conversion is a
    // guard, not an expected path.
    let head: [u8; HEADER_READ_BYTES] = head.as_slice().try_into().map_err(|_| PstError::NotAPst)?;
    if !header_guid_recognized(&head) {
        return Err(PstError::Encrypted);
    }

    Ok(HeaderInfo {
        format_version: version,
        file_size,
    })
}
