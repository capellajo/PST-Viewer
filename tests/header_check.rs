//! FEAT-001 task 3 — done-when for the header stage (§3.1, §5.1, AC-06/07/12).
//!
//! Each named bad input returns its mapped `PstError`, and opening/closing a
//! fixture provably does not touch it: SHA-256 and mtime identical before and
//! after `open`/`close` (FR-FILE-006).

use pstcore::open::{close, header, open, read, PstError};
use sha2::{Digest, Sha256};
use std::fs;
use std::path::PathBuf;

#[cfg(unix)]
use std::os::unix::fs::PermissionsExt;
#[cfg(unix)]
use std::os::unix::io::AsRawFd;

fn fixture(name: &str) -> PathBuf {
    PathBuf::from(env!("CARGO_MANIFEST_DIR"))
        .join("tests/fixtures")
        .join(name)
}

/// Open and return just the error variant, if any.
fn open_err(path: &str) -> Option<PstError> {
    open(path).err()
}

const CHARS: &[u8; 16] = b"0123456789abcdef";

fn sha256_of(path: &PathBuf) -> String {
    let bytes = fs::read(path).expect("fixture readable");
    let digest = Sha256::digest(bytes);
    let mut out = String::with_capacity(64);
    for b in digest {
        out.push(CHARS[(b >> 4) as usize] as char);
        out.push(CHARS[(b & 0x0f) as usize] as char);
    }
    out
}

fn temp_dir(tag: &str) -> PathBuf {
    let dir = std::env::temp_dir().join(format!("pstcore-t3-{tag}"));
    fs::create_dir_all(&dir).expect("temp dir");
    dir
}

#[test]
fn garbage_bin_is_not_a_pst() {
    assert_eq!(open_err(fixture("garbage.bin").to_str().unwrap()), Some(PstError::NotAPst));
}

#[test]
fn zero_byte_file_is_not_a_pst() {
    let path = temp_dir("zero").join("empty.pst");
    fs::write(&path, b"").expect("write empty file");
    assert_eq!(open_err(path.to_str().unwrap()), Some(PstError::NotAPst));
}

#[test]
fn truncated_header_is_not_a_pst() {
    // Byte surgery on a real fixture: a head cut off mid-header (AC-07).
    let path = temp_dir("truncated-head").join("head.pst");
    let head_only = fs::read(fixture("clean.pst")).unwrap()[..300].to_vec();
    fs::write(&path, head_only).expect("write truncated head");
    assert_eq!(open_err(path.to_str().unwrap()), Some(PstError::NotAPst));
}

#[test]
fn missing_path_maps_to_io_missing() {
    assert_eq!(
        open_err("/definitely/not/here/pst-viewer-does-not-exist.pst"),
        Some(PstError::IoMissing)
    );
}

#[test]
fn empty_path_is_an_invalid_argument() {
    assert_eq!(open_err(""), Some(PstError::InvalidArgument));
}

#[test]
fn ansi_pst_version_is_unsupported() {
    // Same head as clean.pst, but the ANSI format version 0x09 (§3.1, TBD-002).
    let path = temp_dir("ansi").join("ansi.pst");
    let mut bytes = fs::read(fixture("clean.pst")).unwrap();
    bytes[3] = 0x09;
    fs::write(&path, bytes).expect("write ansi head");
    assert_eq!(open_err(path.to_str().unwrap()), Some(PstError::UnsupportedFormat));
}

// Mode bits are a unix concept; on the Windows runner the mapping is covered
// by the IO-error mapping itself, not by fabricating a denial.
#[cfg(unix)]
#[test]
fn permission_denied_maps_to_io_permission() {
    let path = temp_dir("perm").join("locked-mode.pst");
    fs::write(&path, fs::read(fixture("clean.pst")).unwrap()).unwrap();
    fs::set_permissions(&path, fs::Permissions::from_mode(0o000)).unwrap();
    // Only a genuine permission failure may be claimed; if the OS reports
    // something else, the test fails rather than asserting a weaker result.
    let err = open_err(path.to_str().unwrap());
    fs::set_permissions(&path, fs::Permissions::from_mode(0o644)).unwrap();
    assert_eq!(err, Some(PstError::IoPermission));
}

// FEAT-002 task 3 — the encrypted branch of stage 3 (§3.1, D-101, AC-01/02).
// Order matters: `Encrypted` is only ever the answer once magic and version
// have already passed.

#[test]
fn encrypted_fixture_is_classified_encrypted() {
    assert_eq!(
        open_err(fixture("encrypted.pst").to_str().unwrap()),
        Some(PstError::Encrypted),
        "valid magic, version 0x13, foreign GUID -> Encrypted (UC-001 3b)"
    );
}

#[test]
fn a_head_with_no_format_guid_at_all_reads_as_encrypted() {
    // The zero-filled head that every fixture had before FEAT-002 T2 (§2
    // divergence): D-101 deliberately classifies it as encrypted.
    let path = temp_dir("zero-guid").join("zero-guid.pst");
    let mut bytes = fs::read(fixture("clean.pst")).unwrap();
    bytes[8..24].fill(0);
    fs::write(&path, bytes).expect("write zero-guid head");
    assert_eq!(open_err(path.to_str().unwrap()), Some(PstError::Encrypted));
}

#[test]
fn the_guid_check_only_runs_after_magic_and_version_pass() {
    // Garbage with a foreign GUID painted into the GUID window: the signature
    // check still answers NotAPst, never Encrypted (§3.1 stage order).
    let path = temp_dir("guid-order").join("garbage-guid.bin");
    let mut bytes = fs::read(fixture("garbage.bin")).unwrap();
    bytes[8..24].copy_from_slice(&[
        0xD0, 0x41, 0x03, 0x2A, 0x7E, 0x33, 0x55, 0x01, 0x12, 0x34, 0x56, 0x78, 0x9A, 0xBC, 0xDE, 0xF0,
    ]);
    fs::write(&path, bytes).expect("write foreign-guid garbage");
    assert_eq!(open_err(path.to_str().unwrap()), Some(PstError::NotAPst));

    // Same foreign GUID on an ANSI version head: the version stage answers first.
    let ansi = temp_dir("guid-order-ansi").join("ansi-foreign.pst");
    let mut ansi_bytes = fs::read(fixture("clean.pst")).unwrap();
    ansi_bytes[3] = 0x09;
    ansi_bytes[8..24].copy_from_slice(&[
        0xD0, 0x41, 0x03, 0x2A, 0x7E, 0x33, 0x55, 0x01, 0x12, 0x34, 0x56, 0x78, 0x9A, 0xBC, 0xDE, 0xF0,
    ]);
    fs::write(&ansi, ansi_bytes).expect("write ansi foreign-guid head");
    assert_eq!(open_err(ansi.to_str().unwrap()), Some(PstError::UnsupportedFormat));
}

#[test]
fn the_ansi_guid_alias_is_not_flagged_encrypted() {
    // D-101 belt-and-braces alias: a 0x13 head carrying the ANSI GUID prefix is
    // still readable-as-a-PST, not encrypted.
    let path = temp_dir("ansi-alias").join("ansi-alias.pst");
    let mut bytes = fs::read(fixture("clean.pst")).unwrap();
    bytes[8] = 0x47;
    bytes[9] = 0xF0;
    fs::write(&path, bytes).expect("write ansi-alias head");
    let outcome = open(path.to_str().unwrap()).expect("ANSI-prefixed GUID is recognized");
    close(outcome.handle);
}

#[test]
fn no_clean_fixture_is_false_positive_encrypted() {
    // AC-02: the heuristic rejects nothing clean. Every GUID-bearing fixture
    // passes the header stage — the guard is the test, not a footnote.
    for name in ["clean.pst", "nested.pst", "no-folders.pst", "damaged.pst", "truncated.pst"] {
        let path = fixture(name);
        let mut file = read::open_read_only(path.to_str().unwrap()).expect("fixture readable");
        let info = header::check_header(&mut file)
            .unwrap_or_else(|e| panic!("{name} header check said {e:?}, expected a valid head"));
        assert_eq!(info.format_version, 0x13, "{name} version");
        assert_ne!(open_err(path.to_str().unwrap()), Some(PstError::Encrypted), "{name}");
    }
}

// FEAT-002 task 4 — the three IO causes of stage 2 (§3.1, D-102, AC-05).
// `missing_path_maps_to_io_missing` and `permission_denied_maps_to_io_permission`
// already pin the first two; the third needs a real lock, taken here with the
// same libc call the probe uses.

#[cfg(unix)]
#[test]
fn a_fixture_held_under_an_exclusive_flock_maps_to_io_locked() {
    let path = temp_dir("flock").join("held.pst");
    fs::write(&path, fs::read(fixture("nested.pst")).unwrap()).unwrap();

    // The external holder: a separate file description of the same file,
    // locked exactly the way the probe tests for it.
    let holder = fs::OpenOptions::new().read(true).open(&path).unwrap();
    let rc = unsafe { libc::flock(holder.as_raw_fd(), libc::LOCK_EX | libc::LOCK_NB) };
    assert_eq!(rc, 0, "the test holder must genuinely acquire the lock first");

    let err = open_err(path.to_str().unwrap());

    unsafe { libc::flock(holder.as_raw_fd(), libc::LOCK_UN) };
    drop(holder);

    assert_eq!(
        err,
        Some(PstError::IoLocked),
        "a held exclusive lock must name the cause, not fall through to Internal"
    );

    // After the lock is released the same path opens normally: the probe is
    // non-blocking and does not latch the failure.
    let outcome = open(path.to_str().unwrap()).expect("the same fixture opens once unlocked");
    close(outcome.handle);
}

#[cfg(unix)]
#[test]
fn the_probe_never_claims_the_lock_it_tests() {
    // If the probe kept its LOCK_EX, the second open of the same file from a
    // different descriptor would be refused and this test would fail.
    let path = fixture("nested.pst");
    let first = read::open_read_only(path.to_str().unwrap()).expect("first probe");
    let second = read::open_read_only(path.to_str().unwrap()).expect("second probe, same file");
    let outcome = open(path.to_str().unwrap()).expect("open() after two probes");
    close(outcome.handle);
    drop(first);
    drop(second);
}

#[cfg(unix)]
#[test]
fn the_lock_probe_leaves_the_file_byte_identical_and_untouched() {
    // FEAT-001 AC-07 / FR-FILE-006: the probe adds syscall side-effects, not
    // writes. Hash and mtime must survive it.
    for name in ["clean.pst", "nested.pst", "encrypted.pst", "damaged.pst"] {
        let path = fixture(name);
        let before_hash = sha256_of(&path);
        let before_mtime = path.metadata().expect("metadata").modified().expect("mtime");

        drop(read::open_read_only(path.to_str().unwrap()).expect("read-only open with probe"));

        let after_hash = sha256_of(&path);
        let after_mtime = path.metadata().expect("metadata").modified().expect("mtime");
        assert_eq!(before_hash, after_hash, "{name} content changed during the probe");
        assert_eq!(before_mtime, after_mtime, "{name} mtime changed during the probe");
    }
}

#[test]
fn valid_fixture_open_succeeds_and_close_is_safe() {
    let outcome = open(fixture("clean.pst").to_str().unwrap()).expect("clean.pst opens");
    assert_ne!(outcome.handle, 0);
    // close(0) is a no-op (§3.2 rule 4); double-close of a real handle is safe.
    close(0);
    close(outcome.handle);
    close(outcome.handle);
}

#[test]
fn opening_and_closing_a_fixture_leaves_it_byte_identical() {
    for name in ["clean.pst", "nested.pst", "no-folders.pst", "truncated.pst"] {
        let path = fixture(name);
        let before_hash = sha256_of(&path);
        let before_mtime = path.metadata().expect("metadata").modified().expect("mtime");

        let outcome = open(path.to_str().unwrap()).expect("fixture opens");
        close(outcome.handle);

        let after_hash = sha256_of(&path);
        let after_mtime = path.metadata().expect("metadata").modified().expect("mtime");
        assert_eq!(before_hash, after_hash, "{name} content changed during open/close");
        assert_eq!(before_mtime, after_mtime, "{name} mtime changed during open/close");
    }
}

#[test]
fn read_at_caps_at_64_kib() {
    let path = temp_dir("cap").join("big.bin");
    fs::write(&path, vec![0u8; 100 * 1024]).unwrap();
    let mut file = read::open_read_only(path.to_str().unwrap()).unwrap();
    let got = read::read_at(&mut file, 0, 100 * 1024).unwrap();
    assert_eq!(got.len(), read::MAX_READ_LEN);
}

#[test]
fn read_at_past_eof_returns_empty_and_short_reads_truncate() {
    let mut file = read::open_read_only(fixture("clean.pst").to_str().unwrap()).unwrap();
    let at_eof = read::read_at(&mut file, 10_000, 64).unwrap();
    assert!(at_eof.is_empty());
    let short = read::read_at(&mut file, 800, 64).unwrap();
    assert_eq!(short.len(), 48); // clean.pst is 848 bytes
}

#[test]
fn header_check_reports_version_and_size_on_good_input() {
    let mut file = read::open_read_only(fixture("nested.pst").to_str().unwrap()).unwrap();
    let info = header::check_header(&mut file).expect("nested.pst has a valid head");
    assert_eq!(info.format_version, 0x13);
    assert_eq!(info.file_size, 1104);
}
