//! T2 done-when (FEAT-001): migration 0001 applies cleanly up and down on a
//! fresh DB, `replace_tree` writes a nested tree that `all_folders` returns
//! parent-first, and rows for a different `pst_key` are never returned.
//!
//! T1 done-when (FEAT-002): migration 0002 adds the `damaged` column on top of
//! a database that is already at 0001, applies down as well, and
//! `replace_tree` round-trips the flag.
//!
//! Design: technical-design §3.3, §4; decisions D-002 (store owns the writes),
//! D-003 (no foreign key — `replace_tree` validates parents itself), D-105
//! (damage = a provably unresolved child reference).

use pstcore::index::{FolderStore, IndexError};
use pstcore::open::FolderNode;
use rusqlite::Connection;

/// Split a migration file into its up and down halves, exactly the way the
/// runner in `src/index/mod.rs` does (the `-- down` marker divides them).
fn up_down(sql: &str) -> (&str, &str) {
    const DOWN_MARKER: &str = "-- down";
    match sql.find(DOWN_MARKER) {
        Some(at) => (&sql[..at], &sql[at + DOWN_MARKER.len()..]),
        None => (sql, ""),
    }
}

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
            damaged: false,
        },
        FolderNode {
            id: 2,
            parent_id: Some(1),
            depth: 1,
            name: "Posteingang".into(),
            mail_count: 4,
            count_provisional: true,
            damaged: false,
        },
        FolderNode {
            id: 3,
            parent_id: Some(2),
            depth: 2,
            name: "Archiv".into(),
            mail_count: 3,
            count_provisional: true,
            damaged: false,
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
        damaged: false,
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
            damaged: false,
        },
        FolderNode {
            id: 1,
            parent_id: None,
            depth: 0,
            name: "Root again".into(),
            mail_count: 0,
            count_provisional: true,
            damaged: false,
        },
    ];
    match store.replace_tree(&key, &dup) {
        Err(IndexError::DuplicateId { id }) => assert_eq!(id, 1),
        other => panic!("expected DuplicateId, got {other:?}"),
    }
    assert_eq!(store.folder_count().unwrap(), 0, "the transaction rolled back");
}

// ---------------------------------------------------------------------------
// FEAT-002 T1 — migration 0002_folder_damage
// ---------------------------------------------------------------------------

/// A tree with real damage markers: the root container and one deep folder
/// carry the flag, the middle one does not (§4: "root and folders alike").
fn damaged_tree() -> Vec<FolderNode> {
    vec![
        FolderNode {
            id: 0,
            parent_id: None,
            depth: 0,
            name: String::new(),
            mail_count: 0,
            count_provisional: false,
            damaged: true,
        },
        FolderNode {
            id: 1,
            parent_id: Some(0),
            depth: 1,
            name: "Posteingang".into(),
            mail_count: 12,
            count_provisional: true,
            damaged: false,
        },
        FolderNode {
            id: 2,
            parent_id: Some(1),
            depth: 2,
            name: "Versteckt".into(),
            mail_count: 1,
            count_provisional: true,
            damaged: true,
        },
    ]
}

#[test]
fn migration_0002_applies_on_top_of_a_database_already_at_0001() {
    let path = std::env::temp_dir()
        .join("pst-index-0002-on-0001.sqlite")
        .to_string_lossy()
        .into_owned();
    let _ = std::fs::remove_file(&path);

    // Seed the exact "already at 0001" state: 0001's own up half from the file
    // the runner uses, the runner's bookkeeping row for number 1, and one row
    // written *before* the `damaged` column exists.
    let (up1, _) = up_down(include_str!("../src/index/migrations/0001_folders.sql"));
    {
        let conn = Connection::open(path.clone()).expect("raw database");
        conn.execute_batch(up1).expect("migration 0001 up half");
        conn.execute(
            "CREATE TABLE IF NOT EXISTS schema_migrations (\n             number INTEGER PRIMARY KEY, applied_at TEXT NOT NULL)",
            [],
        )
        .expect("bookkeeping table");
        conn.execute(
            "INSERT INTO schema_migrations (number, applied_at) VALUES (1, '2026-12-16T00:00:00Z')",
            [],
        )
        .expect("record migration 1");
        conn.execute(
            "INSERT INTO folders (pst_key, id, parent_id, name, depth, mail_count, count_provisional, indexed_at)
             VALUES ('legacy-key', 1, NULL, 'Legacy', 0, 7, 1, '2026-12-16T00:00:00Z')",
            [],
        )
        .expect("row written before the damage column");
    }

    // The runner finds 0001 applied and runs 0002 against the 0001 schema.
    let store = FolderStore::open(&path).expect("0002 applies cleanly on top of 0001");

    // up direction, proven by reading: `all_folders` selects the `damaged`
    // column, so a row inserted before the ALTER comes back with DEFAULT 0.
    let legacy = store
        .all_folders("legacy-key")
        .expect("pre-existing row reads through the new column");
    assert_eq!(legacy.len(), 1, "the pre-0002 row is still there");
    assert!(
        !legacy[0].damaged,
        "rows predating 0002 read back as undamaged (DEFAULT 0)"
    );

    let conn = Connection::open(path.clone()).expect("reopen for bookkeeping");
    let applied: Vec<u32> = conn
        .prepare("SELECT number FROM schema_migrations ORDER BY number")
        .expect("bookkeeping readable")
        .query_map([], |row| row.get::<_, u32>(0))
        .expect("applied migration numbers")
        .collect::<rusqlite::Result<Vec<u32>>>()
        .expect("rows");
    assert_eq!(applied, vec![1, 2], "the runner recorded 0002 as applied");

    // round-trip: one node flagged damaged, the flag survives the write
    let key = pstcore::index::pst_key("tests/fixtures/damaged.pst", 1240);
    let written = store
        .replace_tree(&key, &damaged_tree())
        .expect("write a tree with damage flags");
    assert_eq!(written, 3);

    let rows = store.all_folders(&key).expect("read back");
    let flags: Vec<bool> = rows.iter().map(|r| r.damaged).collect();
    assert_eq!(
        flags,
        vec![true, false, true],
        "root and folder damage flags round-trip, parent-first order intact"
    );
    assert_eq!(rows[2].name, "Versteckt", "the damaged row is the right one");

    // rows for a different pst_key still stay out
    assert!(
        store.all_folders("legacy-key").unwrap().is_empty(),
        "replace_tree drops other keys (§3.3) even with the new column"
    );
}

#[test]
fn rollback_removes_the_damage_column_and_reopening_restores_it() {
    let (path, store) = fresh_db("0002-down");
    let key = pstcore::index::pst_key("0002-down.pst", 1240);
    store.replace_tree(&key, &damaged_tree()).expect("insert");

    // The runner walks the migrations in reverse, so 0002's DROP COLUMN runs
    // while `folders` still exists. Applied in the other order it would fail
    // with "no such table: folders" — a clean rollback therefore pins the order.
    store
        .rollback()
        .expect("both down halves run, 0002 before 0001");

    let conn = Connection::open(path.clone()).expect("reopen after rollback");
    let tables: Vec<String> = conn
        .prepare("SELECT name FROM sqlite_master WHERE type = 'table'")
        .expect("schema readable")
        .query_map([], |row| row.get::<_, String>(0))
        .expect("table list")
        .collect::<rusqlite::Result<Vec<String>>>()
        .expect("rows");
    assert!(
        !tables.iter().any(|t| t == "folders"),
        "the down halves dropped the folders table: {tables:?}"
    );

    // up again: 0001 and 0002 re-apply, and the damage flag works once more
    let store2 = FolderStore::open(&path).expect("reopening re-applies both migrations");
    store2
        .replace_tree(&key, &damaged_tree())
        .expect("insert after re-migration");
    let flags: Vec<bool> = store2
        .all_folders(&key)
        .expect("read back")
        .iter()
        .map(|r| r.damaged)
        .collect();
    assert_eq!(flags, vec![true, false, true], "the column is live again");
}

#[test]
fn the_0002_down_half_drops_only_the_damage_column() {
    let (path, store) = fresh_db("0002-down-half");
    let key = pstcore::index::pst_key("0002-down-half.pst", 1240);
    store.replace_tree(&key, &damaged_tree()).expect("insert");

    let (_, down2) = up_down(include_str!("../src/index/migrations/0002_folder_damage.sql"));
    let conn = Connection::open(path.clone()).expect("raw connection");
    conn.execute_batch(down2)
        .expect("0002's down half runs against the migrated schema");

    // The store's own connection still holds the old query: `all_folders` names
    // `damaged`, so its failure proves the column really vanished.
    match store.all_folders(&key) {
        Err(IndexError::Sql(_)) => {}
        other => panic!("expected the damage column to be gone, got {other:?}"),
    }

    // The rows and every other column survived the DROP COLUMN.
    let survivors: Vec<String> = conn
        .prepare(
            "SELECT name || ' | ' || depth || ' | ' || mail_count || ' | '
                    || count_provisional || ' | ' || indexed_at
             FROM folders ORDER BY id",
        )
        .expect("the surviving columns are readable")
        .query_map([], |row| row.get::<_, String>(0))
        .expect("rows")
        .collect::<rusqlite::Result<Vec<String>>>()
        .expect("surviving rows");
    assert_eq!(survivors.len(), 3, "all three folder rows survived the down half");
    assert!(
        survivors[2].starts_with("Versteckt | 2 | 1 | 1 |"),
        "the damaged folder keeps its other columns: {}",
        survivors[2]
    );
}
