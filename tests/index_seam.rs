//! T6 done-when, §5.3 half: the index seam that `pst_open`'s Ok arm calls.
//!
//! Design: technical-design §5.3 ("on success it calls `FolderStore::replace_tree`"),
//! §3.2 rule 5 (the bridge carries no logic, so the write cannot live in C++),
//! D-002 (the store owns index writes). The seam is `index_tree_on_open`, gated
//! on `PST_INDEX_DB` because the design fixes no database location.
//!
//! Demonstrated here, in one test so the process-global env var cannot race
//! with a parallel test in this binary:
//! 1. no `PST_INDEX_DB` → the write is an explicit no-op, nothing is created;
//! 2. a configured db → the opened tree's rows are readable back under the
//!    §3.3 `pst_key`, parent-first;
//! 3. an unusable db path → the seam returns `Err` (which `pst_open` swallows;
//!    the shell-level test `indexWriteNeverFailsTheOpen` shows the open itself
//!    still returns PST_OK).

use pstcore::index::{index_tree_on_open, pst_key, FolderStore};
use pstcore::open::open;

fn fixture(name: &str) -> String {
    format!("tests/fixtures/{name}")
}

#[test]
fn the_index_seam_writes_on_open_and_no_ops_without_a_db() {
    let db = std::env::temp_dir()
        .join(format!(
            "pst-seam-{}-{}.sqlite",
            std::process::id(),
            "index"
        ))
        .to_string_lossy()
        .into_owned();
    let _ = std::fs::remove_file(&db);

    let path = fixture("clean.pst");
    let size = std::fs::metadata(&path).expect("fixture exists").len();
    // The tree `pst_open` marshals is exactly the tree the seam receives.
    let outcome = open(&path).expect("clean.pst opens");

    // 1. unset env: explicit no-op, and no database is even created.
    std::env::remove_var("PST_INDEX_DB");
    assert_eq!(
        index_tree_on_open(&path, &outcome.tree).expect("no-op must not fail"),
        0,
        "without PST_INDEX_DB the seam writes nothing"
    );
    assert!(!std::path::Path::new(&db).exists(), "no index db was created");

    // 2. configured db: every node of the opened tree lands in `folders`.
    std::env::set_var("PST_INDEX_DB", &db);
    let written = index_tree_on_open(&path, &outcome.tree).expect("index write");
    assert_eq!(
        written,
        outcome.tree.len() as u32,
        "the whole tree, root container included, is stored"
    );

    let store = FolderStore::open(&db).expect("reopen the index db");
    let rows = store.all_folders(&pst_key(&path, size)).expect("read back");
    assert_eq!(rows.len(), written as usize, "rows round-trip");
    assert_eq!(store.folder_count().expect("count"), written);

    // §5.3's flow (`res → store`) keeps payload order. The root container is
    // stored as a node (id 0, unnamed — structure.rs §3.1 names no root label)
    // even though the ABI payload excludes it, and the fixture's folders follow.
    let names: Vec<String> = rows.iter().map(|r| r.name.clone()).collect();
    assert_eq!(rows[0].id, 0, "the root container is the first row");
    assert!(names[1..].iter().any(|n| n == "Postfach"), "top-level folder stored");
    assert!(names.iter().any(|n| n == "Gelöschte"), "nested folder stored");

    // Re-opening the same pst replaces rather than duplicates the rows.
    let again = index_tree_on_open(&path, &outcome.tree).expect("second write");
    assert_eq!(again, written);
    assert_eq!(store.folder_count().expect("count after replace"), written);

    // 3. an unusable database path surfaces as a store error to the caller —
    // pst_open's Ok arm logs it and keeps PST_OK (see the shell test).
    std::env::set_var("PST_INDEX_DB", std::env::temp_dir().to_string_lossy().into_owned());
    match index_tree_on_open(&path, &outcome.tree) {
        Err(pstcore::index::IndexError::Sql(_)) => {}
        other => panic!("expected a Sql error for a directory path, got {other:?}"),
    }

    std::env::remove_var("PST_INDEX_DB");
    let _ = std::fs::remove_file(&db);
}
