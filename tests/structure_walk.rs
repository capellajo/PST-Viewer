//! FEAT-001 task 4 — done-when for the bounded folder walk (§3.1, §5.1,
//! D-005/D-006).
//!
//! `nested.pst` yields the expected tree (parents before children, depth,
//! counts, provisional flag); a truncated fixture yields a partial tree with
//! the truncation flag and no panic; the walk reads ≤ 2 MiB (measured); the
//! name-extraction assumption is confirmed against the real fixtures and the
//! one deviation found (class-10 layout) is handled here.

use pstcore::open::{
    close, header, open, read, structure, FolderNode, OpenFlags, PstError,
};
use std::fs;
use std::path::PathBuf;

fn fixture(name: &str) -> PathBuf {
    PathBuf::from(env!("CARGO_MANIFEST_DIR"))
        .join("tests/fixtures")
        .join(name)
}

fn temp_dir(tag: &str) -> PathBuf {
    let dir = std::env::temp_dir().join(format!("pstcore-t4-{tag}"));
    fs::create_dir_all(&dir).expect("temp dir");
    dir
}

/// Copy a fixture into a temp dir with one byte range replaced (surgery).
fn mutated_fixture(name: &str, tag: &str, at: usize, replacement: &[u8]) -> PathBuf {
    let path = temp_dir(tag).join(name);
    let mut bytes = fs::read(fixture(name)).expect("fixture readable");
    bytes[at..at + replacement.len()].copy_from_slice(replacement);
    fs::write(&path, bytes).expect("write mutated fixture");
    path
}

/// Build a deterministic 12 000-folder chain fixture in a temp dir, using
/// exactly the layout `gen/gen.rs` defines (design §8 open item 2).
fn build_chain_fixture(count: usize) -> Vec<u8> {
    let root_node: usize = 544;
    let base: usize = 592;
    let mut out = Vec::new();
    out.extend_from_slice(b"PST");
    out.extend_from_slice(&0x0000_0013u32.to_le_bytes());
    // Pad byte at 7, then the recognized format GUID at header bytes 8..24
    // (FEAT-002 D-101): the synthetic head must pass the same heuristic the
    // generated fixtures are built with, mirroring `gen/gen.rs`.
    out.resize(8, 0);
    out.extend_from_slice(&[0xB8, 0x06]);
    out.resize(512, 0);
    // NAFR
    out.extend_from_slice(&1u64.to_le_bytes());
    out.extend_from_slice(&1u32.to_le_bytes());
    out.extend_from_slice(&0u32.to_le_bytes());
    out.extend_from_slice(&(root_node as u64).to_le_bytes());
    out.extend_from_slice(&0u64.to_le_bytes());
    // root container: one child (folder 0)
    out.extend_from_slice(&0u64.to_le_bytes());
    out.extend_from_slice(&3u32.to_le_bytes());
    out.extend_from_slice(&0u32.to_le_bytes());
    out.extend_from_slice(&0u32.to_le_bytes());
    out.extend_from_slice(&0u32.to_le_bytes());
    out.extend_from_slice(&(base as u64).to_le_bytes());
    out.extend_from_slice(&0u64.to_le_bytes());
    out.extend_from_slice(&0u64.to_le_bytes());
    for i in 0..count {
        // NPTR
        out.extend_from_slice(&(i as u64 + 1).to_le_bytes());
        out.extend_from_slice(&(base + 128 * i + 32).to_le_bytes());
        out.extend_from_slice(&(base + 128 * i + 80).to_le_bytes());
        out.extend_from_slice(&1u32.to_le_bytes());
        out.extend_from_slice(&0u32.to_le_bytes());
        // class-3 node
        out.extend_from_slice(&(i as u64 + 1).to_le_bytes());
        out.extend_from_slice(&3u32.to_le_bytes());
        out.extend_from_slice(&0u32.to_le_bytes());
        out.extend_from_slice(&1u32.to_le_bytes());
        out.extend_from_slice(&0u32.to_le_bytes());
        let child = if i + 1 < count {
            (base + 128 * (i + 1)) as u64
        } else {
            0
        };
        out.extend_from_slice(&child.to_le_bytes());
        out.extend_from_slice(&0u64.to_le_bytes());
        out.extend_from_slice(&0u64.to_le_bytes());
        // class-10 name: "f"
        out.extend_from_slice(&(i as u64 + 1).to_le_bytes());
        out.extend_from_slice(&10u32.to_le_bytes());
        out.extend_from_slice(&0u32.to_le_bytes());
        out.extend_from_slice(&1u32.to_le_bytes());
        out.extend_from_slice(&0u32.to_le_bytes());
        out.extend_from_slice(&0x0066u16.to_le_bytes()); // 'f' in UTF-16LE
        out.resize(out.len() + 22, 0);
    }
    out
}

#[test]
fn nested_fixture_walks_to_the_expected_tree() {
    let outcome = open(fixture("nested.pst").to_str().unwrap()).expect("nested.pst opens");
    close(outcome.handle);

    let expected = [
        FolderNode {
            id: 0,
            parent_id: None,
            depth: 0,
            name: String::new(),
            mail_count: 0,
            count_provisional: false,
            damaged: false,
        },
        FolderNode {
            id: 1,
            parent_id: Some(0),
            depth: 1,
            name: "Postfach".into(),
            mail_count: 10,
            count_provisional: true,
            damaged: false,
        },
        FolderNode {
            id: 2,
            parent_id: Some(1),
            depth: 2,
            name: "Inbox".into(),
            mail_count: 4,
            count_provisional: true,
            damaged: false,
        },
        FolderNode {
            id: 4,
            parent_id: Some(1),
            depth: 2,
            name: "Sent".into(),
            mail_count: 2,
            count_provisional: true,
            damaged: false,
        },
        FolderNode {
            id: 3,
            parent_id: Some(2),
            depth: 3,
            name: "Archive".into(),
            mail_count: 3,
            count_provisional: true,
            damaged: false,
        },
    ];
    assert_eq!(outcome.tree, expected, "breadth-first tree with depths");
    assert!(
        outcome.tree.windows(2).all(|w| w[0].depth <= w[1].depth),
        "parents appear before children"
    );
    assert!(!outcome.flags.contains(OpenFlags::TRUNCATED));
    assert_eq!(outcome.total_folders, 4);
    assert_eq!(outcome.total_mail_estimate, 19);
    assert!(outcome.tree[1..].iter().all(|n| n.count_provisional));
}

#[test]
fn short_read_fixture_is_damaged_not_truncated() {
    // FEAT-002 T5 / D-103: `truncated.pst` was born in FEAT-001 as the
    // "truncation" fixture, but its cause is a short read, not a cap hit. The
    // assertion is not dropped, it is narrowed to the two-bit semantics.
    let outcome = open(fixture("truncated.pst").to_str().unwrap()).expect("truncated.pst opens");
    close(outcome.handle);

    // Postfach and Inbox resolve; Archive's and Sent's NPTRs fall past EOF.
    let names: Vec<&str> = outcome.tree.iter().map(|n| n.name.as_str()).collect();
    assert_eq!(names, ["", "Postfach", "Inbox"]);
    assert!(outcome.flags.contains(OpenFlags::DAMAGED), "AC-03 cause is damage");
    assert!(
        !outcome.flags.contains(OpenFlags::TRUNCATED),
        "a short read is not a cap hit (D-103 narrowing of bit 0)"
    );
    let flagged: Vec<u64> = outcome.tree.iter().filter(|n| n.damaged).map(|n| n.id).collect();
    assert_eq!(
        flagged,
        [1, 2],
        "Postfach lost Sent's reference, Inbox lost Archive's (D-105)"
    );
    assert_eq!(outcome.total_folders, 2);
}

#[test]
fn damaged_fixture_yields_a_partial_tree_and_flags_the_parent() {
    // AC-03: damaged.pst opens OK with a partial tree, bit 1 set, bit 0 clear,
    // and the folder whose child reference is cut by EOF flagged.
    let outcome = open(fixture("damaged.pst").to_str().unwrap()).expect("damaged.pst opens");
    close(outcome.handle);

    let ids: Vec<u64> = outcome.tree.iter().map(|n| n.id).collect();
    assert_eq!(ids, [0, 1, 2, 3], "Sent never resolves: its NPTR is cut by EOF");
    assert!(outcome.flags.contains(OpenFlags::DAMAGED), "AC-03 bit 1");
    assert!(
        !outcome.flags.contains(OpenFlags::TRUNCATED),
        "the walk ended because a reference failed, not because a cap was hit"
    );
    let flagged: Vec<u64> = outcome.tree.iter().filter(|n| n.damaged).map(|n| n.id).collect();
    assert_eq!(flagged, [1], "only Postfach lost a child reference (D-105)");
    assert_eq!(outcome.total_folders, 3);
}

#[test]
fn no_folders_fixture_keeps_only_the_root_container() {
    let outcome = open(fixture("no-folders.pst").to_str().unwrap()).expect("no-folders opens");
    close(outcome.handle);
    assert_eq!(outcome.tree.len(), 1);
    assert_eq!(outcome.total_folders, 0, "empty-state signal for the UI (§4)");
    assert!(!outcome.flags.contains(OpenFlags::TRUNCATED));
    assert!(
        !outcome.flags.contains(OpenFlags::DAMAGED),
        "FR-BROW-007 / D-106: a zero-folder tree is a valid PST_OK, not an error state"
    );
}

#[test]
fn node_cap_truncates_at_10_000_nodes_within_the_read_bound() {
    let path = temp_dir("chain").join("chain.pst");
    fs::write(&path, build_chain_fixture(12_000)).expect("write chain fixture");

    let mut file = read::open_read_only(path.to_str().unwrap()).unwrap();
    let head = header::check_header(&mut file).expect("chain head valid");
    let walk = structure::walk(&mut file, &head).expect("chain walk completes without failing");

    assert!(walk.flags.contains(OpenFlags::TRUNCATED), "cap must flag, not fail");
    assert!(
        !walk.flags.contains(OpenFlags::DAMAGED),
        "AC-04: every reference that was tried resolved; only the cap stopped the walk"
    );
    // root + 9 999 folders popped before the cap breaks the loop.
    assert_eq!(walk.tree.len(), structure::NODE_CAP);
    assert!(
        walk.bytes_read <= structure::READ_CAP_BYTES,
        "measured read {} must stay within the 2 MiB bound (§5.1)",
        walk.bytes_read
    );
}

#[test]
fn unknown_subnode_class_is_skipped_not_fatal() {
    // Inbox's class-3 node sits at 752; corrupt its class field (752 + 8).
    let path = mutated_fixture("nested.pst", "unknown-class", 760, &[5]);
    let outcome = open(path.to_str().unwrap()).expect("walk survives unknown class");
    close(outcome.handle);

    let ids: Vec<u64> = outcome.tree.iter().map(|n| n.id).collect();
    assert_eq!(ids, [0, 1, 4], "Inbox (2) and its subtree skipped, Sent kept");
    assert!(
        !outcome.flags.contains(OpenFlags::TRUNCATED),
        "skipping is not truncation"
    );
    assert!(
        outcome.flags.contains(OpenFlags::DAMAGED),
        "an unresolvable subnode is a failed reference (§3.1)"
    );
    assert!(
        outcome.tree.iter().any(|n| n.id == 1 && n.damaged),
        "Postfach's Inbox reference never resolved (D-105)"
    );
}

#[test]
fn name_record_deviation_yields_empty_name_not_failure() {
    // Sent's class-10 record sits at 1056; claim it is class 11.
    let path = mutated_fixture("nested.pst", "name-class", 1064, &[11]);
    let outcome = open(path.to_str().unwrap()).expect("walk survives name deviation");
    close(outcome.handle);

    let sent = outcome.tree.iter().find(|n| n.id == 4).expect("Sent still in tree");
    assert_eq!(sent.name, "", "unusable name record -> empty name, node kept");
    assert_eq!(sent.mail_count, 2);
    assert!(
        !outcome.flags.contains(OpenFlags::TRUNCATED),
        "the walk finished; no cap was hit"
    );
    assert!(
        outcome.flags.contains(OpenFlags::DAMAGED),
        "the unusable name record is a failed reference (§5)"
    );
    assert!(
        outcome.tree.iter().any(|n| n.id == 1 && n.damaged),
        "the parent of the unusable record is the damaged one (D-105)"
    );
    assert!(
        !sent.damaged,
        "Sent itself has no child references, so its subtree is not incomplete"
    );
}

#[test]
fn every_fixture_surfaces_as_a_value_never_a_panic() {
    // AC-07: no fixture may panic the open path — each one ends in a value.
    // Expected outcomes: (fixture, opens OK?).
    let corpus = [
        ("garbage.bin", false),
        ("encrypted.pst", false),
        ("damaged.pst", true),
        ("truncated.pst", true),
        ("no-folders.pst", true),
    ];
    for (name, opens_ok) in corpus {
        let path = fixture(name);
        let outcome = open(path.to_str().unwrap());
        match outcome {
            Ok(o) => {
                assert!(opens_ok, "{name} opened but was expected to fail");
                close(o.handle);
            }
            Err(e) => {
                assert!(!opens_ok, "{name} failed with {e:?} but was expected to open");
            }
        }
    }
}

#[test]
fn missing_root_reference_is_bad_structure() {
    // NAFR root_btree_ref lives at 528; zero it (valid header, broken body).
    let path = mutated_fixture("nested.pst", "no-root", 528, &[0, 0, 0, 0, 0, 0, 0, 0]);
    assert_eq!(open(path.to_str().unwrap()).err(), Some(PstError::BadStructure));
}
