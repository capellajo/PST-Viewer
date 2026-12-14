//! T2 done-when: migration 0001 applies cleanly up and down on a fresh DB,
//! `replace_tree` writes a nested tree that `all_folders` returns parent-first,
//! and rows for a different `pst_key` are never returned.
//!
//! Design: technical-design §3.3, §4; decisions D-002 (store owns the writes),
//! D-003 (no foreign key — `replace_tree` validates parents itself).

use pstcore::index::{FolderStore, IndexError};
use pstcore::open::FolderNode;

/// A temp database that starts empty; every test gets its own file.
fn fresh_db(tag: &str) -> (String, FolderStore) {
    let path = std::env::temp_dir()
        .join(format!("pst-index-{tag}.sqlite"))
        .to_string_lossy()
        .into_owned();
    let _ = std::fs::remove_file(&path);
    let store = FolderStore::open(&path).expect("open index db");
    (path, store)
}

/// The nested fixture's tree, as the walk (T4) will produce it: three nodes,
/// two levels deep, breadth-first — parents before children.
fn nested_tree() -> Vec<FolderNode> {
    vec![
        FolderNode {
            id: 1,
            parent_id: None,
            depth: 0,
            name: "Postfach".into(),
            mail_count: 10,
            count_provisional: true,
        },
        FolderNode {
            id: 2,
            parent_id: Some(1),
            depth: 1,
            name: "Posteingang".into(),
            mail_count: 4,
            count_provisional: true,
        },
        FolderNode {
            id: 3,
            parent_id: Some(2),
            depth: 2,
            name: "Archiv".into(),
            mail_count: 3,
            count_provisional: true,
        },
    ]
}

#[test]
fn migration_0001_applies_up_and_down_on_a_fresh_db() {
    let (path, store) = fresh_db("migration");

    // up: the folders table exists and accepts rows on a fresh database
    assert_eq!(store.folder_count().unwrap(), 0, "fresh db holds no folders");
    let key = pstcore::index::pst_key("tests/fixtures/nested.pst", 1104);
    let written = store.replace_tree(&key, &nested_tree()).expect("insert tree");
    assert_eq!(written, 3, "three rows written");
    assert_eq!(store.folder_count().unwrap(), 3);

    // down: rolling back leaves the database fresh again
    store.rollback().expect("rollback migration 0001");
    let count = store.folder_count();
    match count {
        Ok(n) => assert_eq!(n, 0, "rollback dropped the folder rows"),
        Err(IndexError::Sql(_)) => assert!(
            store.all_folders(&key).is_err(),
            "after rollback the folders table is gone"
        ),
        Err(e) => panic!("unexpected rollback error: {e}"),
    }

    // re-applying on the same connection restores the schema (idempotent up)
    let store2 = FolderStore::open(&path).expect("reopen re-applies migration");
    assert_eq!(store2.folder_count().unwrap(), 0);
    let again = store2
        .replace_tree(&key, &nested_tree())
        .expect("tree inserts after re-migration");
    assert_eq!(again, 3);
}

#[test]
fn replace_tree_returns_the_nested_tree_parent_first() {
    let (_path, store) = fresh_db("nested-tree");
    let key = pstcore::index::pst_key("tests/fixtures/nested.pst", 1104);
    store.replace_tree(&key, &nested_tree()).expect("insert");

    let rows = store.all_folders(&key).expect("read back");
    assert_eq!(rows.len(), 3, "payload order is preserved");

    // breadth-first payload order: every parent precedes its children
    let ids: Vec<u64> = rows.iter().map(|r| r.id).collect();
    assert_eq!(ids, vec![1, 2, 3], "parents precede children");
    for (i, row) in rows.iter().enumerate() {
        if let Some(parent) = row.parent_id {
            assert!(
                ids[..i].contains(&parent),
                "folder {} has parent {parent} appearing after it",
                row.id
            );
        }
    }
    assert_eq!(rows[2].depth, 2, "depth round-trips");
    assert!(rows[0].count_provisional, "provisional flag round-trips");
    assert!(!rows[0].indexed_at.is_empty(), "indexed_at is stamped");
}

#[test]
fn replace_tree_is_scoped_to_its_pst_key() {
    let (_path, store) = fresh_db("key-scope");
    let nested_key = pstcore::index::pst_key("tests/fixtures/nested.pst", 1104);
    let clean_key = pstcore::index::pst_key("tests/fixtures/clean.pst", 848);

    store.replace_tree(&clean_key, &nested_tree()).expect("first key");
    store.replace_tree(&nested_key, &nested_tree()).expect("second key");

    // Replacing the *same* key again must replace, not duplicate: §5.3 calls
    // replace_tree on every successful open and AC-04 opens one file twice.
    store.replace_tree(&nested_key, &nested_tree())
        .expect("re-open of the same pst_key");

    // only the second key's rows survive: replace_tree drops other keys (§3.3)
    assert_eq!(store.folder_count().unwrap(), 3);
    assert!(
        store.all_folders(&clean_key).unwrap().is_empty(),
        "rows for a different pst_key are not returned"
    );
    assert_eq!(store.all_folders(&nested_key).unwrap().len(), 3);
}

#[test]
fn different_paths_and_sizes_yield_different_pst_keys() {
    // §3.3: key = sha256(normalized path) ++ decimal byte count
    let a = pstcore::index::pst_key("tests/fixtures/nested.pst", 1104);
    let b = pstcore::index::pst_key("tests/fixtures/nested.pst", 1105);
    let c = pstcore::index::pst_key("tests/fixtures/clean.pst", 1104);
    assert_ne!(a, b, "size distinguishes keys");
    assert_ne!(a, c, "path distinguishes keys");
    assert!(a.len() > 64, "key is the 64-char digest plus the size digits");
}

#[test]
fn replace_tree_rejects_trees_with_missing_parents() {
    // D-003: no foreign key on parent_id, so the store validates it itself.
    let (_path, store) = fresh_db("parent-check");
    let key = pstcore::index::pst_key("ghost.pst", 1);
    let orphan = vec![FolderNode {
        id: 7,
        parent_id: Some(99),
        depth: 1,
        name: "Waisenkind".into(),
        mail_count: 0,
        count_provisional: true,
    }];
    match store.replace_tree(&key, &orphan) {
        Err(IndexError::ParentMissing { id, parent_id }) => {
            assert_eq!((id, parent_id), (7, 99));
        }
        other => panic!("expected ParentMissing, got {other:?}"),
    }
    assert_eq!(store.folder_count().unwrap(), 0, "no partial write happened");
}

#[test]
fn replace_tree_rejects_duplicate_ids() {
    let (_path, store) = fresh_db("dup-check");
    let key = pstcore::index::pst_key("dup.pst", 1);
    let dup = vec![
        FolderNode {
            id: 1,
            parent_id: None,
            depth: 0,
            name: "Root".into(),
            mail_count: 0,
            count_provisional: true,
        },
        FolderNode {
            id: 1,
            parent_id: None,
            depth: 0,
            name: "Root again".into(),
            mail_count: 0,
            count_provisional: true,
        },
    ];
    match store.replace_tree(&key, &dup) {
        Err(IndexError::DuplicateId { id }) => assert_eq!(id, 1),
        other => panic!("expected DuplicateId, got {other:?}"),
    }
    assert_eq!(store.folder_count().unwrap(), 0, "the transaction rolled back");
}
