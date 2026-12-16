//! Rust-side mirror of binding/pst_bridge.cpp's static_asserts: the ABI
//! structs and the enum sync are pinned from both sides so a change on
//! either side of the boundary fails a test, not just a build.

use pstcore::abi::{
    PstFolderAbi, PstMailAbi, PstOpenResultAbi, PstProgressAbi, PST_ABI_VERSION,
    PST_ABI_ERROR_VARIANT_COUNT,
};
use pstcore::open::PstError;

#[test]
fn pst_folder_layout_matches_the_header() {
    // LP64 layout pinned by §3.2 / pst_bridge.cpp.
    assert_eq!(std::mem::size_of::<PstFolderAbi>(), 40);
    assert_eq!(std::mem::offset_of!(PstFolderAbi, parent_id), 8);
    assert_eq!(std::mem::offset_of!(PstFolderAbi, depth), 16);
    assert_eq!(std::mem::offset_of!(PstFolderAbi, name), 24);
    assert_eq!(std::mem::offset_of!(PstFolderAbi, mail_count), 32);
    assert_eq!(std::mem::offset_of!(PstFolderAbi, provisional), 36);
    // FEAT-002 D-103: `damaged` slots into the trailing padding, so the
    // struct gains a field without growing (§3.2).
    assert_eq!(std::mem::offset_of!(PstFolderAbi, damaged), 37);
}

#[test]
fn pst_open_result_layout_matches_the_header() {
    assert_eq!(std::mem::size_of::<PstOpenResultAbi>(), 48);
    assert_eq!(std::mem::offset_of!(PstOpenResultAbi, handle), 8);
    assert_eq!(std::mem::offset_of!(PstOpenResultAbi, folders), 16);
    assert_eq!(std::mem::offset_of!(PstOpenResultAbi, folder_count), 24);
    assert_eq!(std::mem::offset_of!(PstOpenResultAbi, mail_estimate), 28);
    assert_eq!(std::mem::offset_of!(PstOpenResultAbi, flags), 32);
    assert_eq!(std::mem::offset_of!(PstOpenResultAbi, detail), 40);
}

#[test]
fn every_error_variant_maps_to_its_header_code() {
    // §5.2 enum-sync check, Rust side. `std::mem::variant_count` is unstable
    // on this toolchain, so sync is proven by walking all nine `PstError`
    // variants through `map_error`: the match is exhaustive, so a new
    // variant without a mapping is a compile error, and the codes must
    // cover exactly the header's range.
    let variants = [
        (PstError::NotAPst, 1),
        (PstError::IoMissing, 2),
        (PstError::IoPermission, 3),
        (PstError::IoLocked, 4),
        (PstError::UnsupportedFormat, 5),
        (PstError::Encrypted, 6),
        (PstError::BadStructure, 7),
        (PstError::InvalidArgument, 8),
        (PstError::Internal, 9),
    ];
    assert_eq!(variants.len(), PST_ABI_ERROR_VARIANT_COUNT as usize);
    for (error, expected_code) in variants {
        assert_eq!(pstcore::abi::map_error(&error), expected_code);
    }
    // FEAT-003 §3.3: the version moves 2 -> 3 with the index exports.
    assert_eq!(PST_ABI_VERSION, 3);
}

#[test]
fn pst_progress_layout_matches_the_header() {
    // D-118: §3.3's prose said 16 bytes; the LP64 layout of the pinned field
    // list measures 12. Measured values are the contract — the bridge
    // static_asserts mirror exactly these numbers.
    assert_eq!(std::mem::size_of::<PstProgressAbi>(), 12);
    assert_eq!(std::mem::offset_of!(PstProgressAbi, mail_estimate), 4);
    assert_eq!(std::mem::offset_of!(PstProgressAbi, done), 8);
    assert_eq!(std::mem::offset_of!(PstProgressAbi, aborted), 9);
    assert_eq!(std::mem::offset_of!(PstProgressAbi, failed), 10);
}

#[test]
fn pst_mail_layout_matches_the_header() {
    // D-118: §3.3's prose said 56 bytes with body_length at 48; measurement
    // gives 64 with body_offset at 48 and body_length at 56. Field list and
    // order are exactly as written in §3.3 — only the size claims move.
    assert_eq!(std::mem::size_of::<PstMailAbi>(), 64);
    assert_eq!(std::mem::offset_of!(PstMailAbi, folder_id), 8);
    assert_eq!(std::mem::offset_of!(PstMailAbi, subject), 16);
    assert_eq!(std::mem::offset_of!(PstMailAbi, sender), 24);
    assert_eq!(std::mem::offset_of!(PstMailAbi, sent_at), 32);
    assert_eq!(std::mem::offset_of!(PstMailAbi, is_read), 40);
    assert_eq!(std::mem::offset_of!(PstMailAbi, attachment_count), 44);
    assert_eq!(std::mem::offset_of!(PstMailAbi, body_offset), 48);
    assert_eq!(std::mem::offset_of!(PstMailAbi, body_length), 56);
}
