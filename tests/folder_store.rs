//! T2 done-when (FEAT-001): migration 0001 applies cleanly up and down on a
//! fresh DB, `replace_tree` writes a nested tree that `all_folders` returns
//! parent-first, and rows for a different `pst_key` are never returned.
//!
//! T1 done-when (FEAT-002): migration 0002 adds the `damaged` column on top of
//! a database that is already at 0001, applies down as well, and
//! `replace_tree` round-trips the flag.
//!
//! T1 done-when (FEAT-003): migration 0003 applies on top of a database
//! already at 0002 and down again; a 100-row chunk round-trips in one
//! transaction; the foreign key rejects mails with no folder; `purge` empties
//! one key's folders *and* mails through the cascade while a second key
//! survives; `update_count` never decreases; and the store serves two threads
//! off one connection without `SQLITE_BUSY` (D-117).
//!
//! Design: technical-design §3.3, §4; decisions D-002 (store owns the writes),
//! D-003 (no foreign key on parent_id — `replace_tree` validates parents
//! itself), D-105 (damage = a provably unresolved child reference), D-109
//! (one transaction per 100-record chunk), D-113 (purge only on close),
//! D-117 (the connection is a `Mutex`, not a `RefCell`).

use pstcore::index::{FolderStore, IndexError, NewMailRow};
use pstcore::open::FolderNode;
use rusqlite::Connection;
use std::sync::Arc;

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
    // FEAT-003 registers migration 0003, so the runner applies 3 on top too.
    assert_eq!(applied, vec![1, 2, 3], "the runner recorded 0002 and 0003 as applied");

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

// ---------------------------------------------------------------------------
// FEAT-003 T1 — migration 0003_mail_index, chunk inserts, purge, D-117
// ---------------------------------------------------------------------------

/// One mail as the worker would hand it in: bodies stay in the file, only the
/// offset/length travel (NFR-PERF-003).
fn mail(i: u64, folder_id: u64) -> NewMailRow {
    NewMailRow {
        folder_id,
        subject: format!("Mail {i}"),
        sender: Some(format!("sender{i}@example.invalid")),
        sent_at: Some(format!("2026-12-16T{:02}:00:00Z", i % 24)),
        is_read: i.is_multiple_of(2),
        attachment_count: (i % 3) as u32,
        body_offset: 592 + i * 64,
        body_length: 64,
    }
}

fn chunk(n: u64, folder_id: u64) -> Vec<NewMailRow> {
    (0..n).map(|i| mail(i, folder_id)).collect()
}

#[test]
fn migration_0003_applies_on_top_of_a_database_already_at_0002() {
    let path = std::env::temp_dir()
        .join("pst-index-0003-on-0002.sqlite")
        .to_string_lossy()
        .into_owned();
    let _ = std::fs::remove_file(&path);

    // Seed the exact "already at 0002" state: both earlier up halves straight
    // from the files the runner uses, bookkeeping rows for 1 and 2, and one
    // folder row written before any mail table exists.
    let (up1, _) = up_down(include_str!("../src/index/migrations/0001_folders.sql"));
    let (up2, _) = up_down(include_str!("../src/index/migrations/0002_folder_damage.sql"));
    {
        let conn = Connection::open(path.clone()).expect("raw database");
        conn.execute_batch(up1).expect("migration 0001 up half");
        conn.execute_batch(up2).expect("migration 0002 up half");
        conn.execute(
            "CREATE TABLE IF NOT EXISTS schema_migrations (\n             number INTEGER PRIMARY KEY, applied_at TEXT NOT NULL)",
            [],
        )
        .expect("bookkeeping table");
        conn.execute(
            "INSERT INTO schema_migrations (number, applied_at) VALUES (1, '2026-12-16T00:00:00Z'), (2, '2026-12-16T00:00:00Z')",
            [],
        )
        .expect("record migrations 1 and 2");
        conn.execute(
            "INSERT INTO folders (pst_key, id, parent_id, name, depth, mail_count, count_provisional, damaged, indexed_at)
             VALUES ('legacy-key', 1, NULL, 'Legacy', 0, 9, 1, 0, '2026-12-16T00:00:00Z')",
            [],
        )
        .expect("folder row predating the mail table");
    }

    // The runner finds 0001 and 0002 applied and runs 0003 against that schema.
    let store = FolderStore::open(&path).expect("0003 applies cleanly on top of 0002");

    let conn = Connection::open(path.clone()).expect("reopen for bookkeeping");
    let applied: Vec<u32> = conn
        .prepare("SELECT number FROM schema_migrations ORDER BY number")
        .expect("bookkeeping readable")
        .query_map([], |row| row.get::<_, u32>(0))
        .expect("applied migration numbers")
        .collect::<rusqlite::Result<Vec<u32>>>()
        .expect("rows");
    assert_eq!(applied, vec![1, 2, 3], "the runner recorded 0003 as applied");

    // up direction proven by reading: mails attach to the pre-existing folder.
    let written = store
        .insert_mail_chunk("legacy-key", &chunk(5, 1))
        .expect("mails insert against the seeded folder");
    assert_eq!(written, 5, "the mails table accepts rows");
    assert_eq!(store.mail_count("legacy-key").unwrap(), 5);

    // down: the runner walks 0003, 0002, 0001 in reverse, so `mails` is
    // dropped while its referenced table still exists.
    store
        .rollback()
        .expect("all three down halves run, 0003 first");
    let tables: Vec<String> = conn
        .prepare("SELECT name FROM sqlite_master WHERE type = 'table'")
        .expect("schema readable")
        .query_map([], |row| row.get::<_, String>(0))
        .expect("table list")
        .collect::<rusqlite::Result<Vec<String>>>()
        .expect("rows");
    assert!(
        !tables.iter().any(|t| t == "mails"),
        "the down halves dropped the mails table: {tables:?}"
    );
    match store.mail_count("legacy-key") {
        Err(IndexError::Sql(_)) => {}
        other => panic!("expected the mails table to be gone, got {other:?}"),
    }

    // up once more on the same connection: the index is live again.
    let store2 = FolderStore::open(&path).expect("reopening re-applies all migrations");
    assert_eq!(store2.folder_count().unwrap(), 0);
}

#[test]
fn a_hundred_row_chunk_round_trips_and_orphans_are_rejected() {
    let (_path, store) = fresh_db("chunk-roundtrip");
    let key = pstcore::index::pst_key("tests/fixtures/mails.pst", 26000);
    store.replace_tree(&key, &nested_tree()).expect("folders first");

    // D-109: one call, one transaction, a hundred records.
    let written = store
        .insert_mail_chunk(&key, &chunk(100, 3))
        .expect("the 100-record chunk commits");
    assert_eq!(written, 100);
    assert_eq!(store.mail_count(&key).unwrap(), 100);

    // The FK from §4 binds every mail to a folder of the same key: an unknown
    // folder_id is rejected, and the transaction leaves nothing behind.
    match store.insert_mail_chunk(&key, &chunk(1, 999)) {
        Err(IndexError::Sql(_)) => {}
        other => panic!("expected a foreign-key rejection, got {other:?}"),
    }
    assert_eq!(
        store.mail_count(&key).unwrap(),
        100,
        "the rejected chunk wrote nothing (one transaction per chunk)"
    );
}

#[test]
fn update_count_only_grows_and_round_trips_the_provisional_flag() {
    let (_path, store) = fresh_db("count-monotonic");
    let key = pstcore::index::pst_key("tests/fixtures/nested.pst", 1104);
    store.replace_tree(&key, &nested_tree()).expect("folders first");

    // FR-BROW-004: counts climb while indexing; a stale re-walk must not undo
    // what the user already saw.
    store
        .update_count(&key, 2, 5, true)
        .expect("count set to 5");
    store
        .update_count(&key, 2, 3, true)
        .expect("a smaller count is offered");
    store
        .update_count(&key, 2, 7, false)
        .expect("a larger count arrives");

    let rows = store.all_folders(&key).expect("read back");
    let postfach = rows.iter().find(|r| r.id == 2).expect("folder 2 exists");
    assert_eq!(postfach.mail_count, 7, "the count never decreased");
    assert!(
        !postfach.count_provisional,
        "the provisional flag round-trips with the final update"
    );
}

#[test]
fn purge_cascades_to_mails_and_spares_the_other_key() {
    let (path, store) = fresh_db("purge-cascade");
    let key_a = pstcore::index::pst_key("tests/fixtures/mails.pst", 26000);
    let key_b = pstcore::index::pst_key("tests/fixtures/nested.pst", 1104);

    store.replace_tree(&key_a, &damaged_tree()).expect("key A folders");
    // Key B's folder rows are seeded raw rather than through `replace_tree`:
    // §3.3 makes replace_tree delete every *other* key's folder rows, and since
    // foreign keys are enforced that delete already cascades to mails. Seeding
    // B that way would silently empty B before the purge is even measured.
    {
        let conn = Connection::open(&path).expect("second connection for seeding");
        conn.execute(
            "INSERT INTO folders (pst_key, id, parent_id, name, depth, mail_count, count_provisional, damaged, indexed_at)
             VALUES (?1, 1, NULL, 'Postfach', 0, 0, 0, 0, strftime('%Y-%m-%dT%H:%M:%SZ','now'))",
            rusqlite::params![key_b],
        )
        .expect("key B folder row");
    }
    store
        .insert_mail_chunk(&key_a, &chunk(100, 0))
        .expect("key A mails");
    store
        .insert_mail_chunk(&key_b, &chunk(10, 1))
        .expect("key B mails");

    // D-113: purging a closing handle clears its folders, and the 0003
    // cascade clears the mails that hang off them.
    let cleared = store.purge(&key_a).expect("purge key A");
    assert_eq!(cleared, 100, "the foreign-key cascade cleared 100 mails");
    assert!(store.all_folders(&key_a).unwrap().is_empty(), "key A folders gone");
    assert_eq!(store.mail_count(&key_a).unwrap(), 0, "key A mails gone");

    // The other key is untouched: the purge is scoped to one pst_key.
    assert_eq!(
        store.all_folders(&key_b).unwrap().len(),
        1,
        "key B's folder row survives a purge of key A"
    );
    assert_eq!(store.mail_count(&key_b).unwrap(), 10, "key B mails survive");
}

#[test]
fn one_connection_serves_the_worker_and_the_shell_at_once() {
    // D-117: the FEAT-003 worker inserts chunks while the shell-side snapshot
    // reads — with a `RefCell` the second borrow would panic; the `Mutex`
    // serializes both onto one connection, so no SQLITE_BUSY and no crash.
    let (_path, store) = fresh_db("two-threads");
    let key = pstcore::index::pst_key("tests/fixtures/mails.pst", 26000);
    store.replace_tree(&key, &nested_tree()).expect("folders first");

    let store = Arc::new(store);
    let worker_key = key.clone();
    let worker_store = Arc::clone(&store);
    let worker = std::thread::spawn(move || {
        // five 100-record chunks: five transactions, like the real worker
        for c in 0..5u64 {
            let n = worker_store
                .insert_mail_chunk(&worker_key, &chunk(100, (c % 3) + 1))
                .expect("worker chunk commits");
            assert_eq!(n, 100);
        }
    });

    // The "shell" side polls while the worker writes: every poll is a legal,
    // non-overlapping read, and the counts only ever climb.
    let mut last_seen = 0u32;
    let mut polls = 0;
    while !worker.is_finished() || polls < 30 {
        let seen = store.all_folders(&key).expect("snapshot read while worker writes").len();
        let mails = store.mail_count(&key).expect("mail count while worker writes");
        assert!(
            mails >= last_seen,
            "progress is monotonic: {mails} after {last_seen}"
        );
        last_seen = mails;
        let _ = seen;
        polls += 1;
        std::thread::sleep(std::time::Duration::from_millis(5));
    }

    worker.join().expect("worker thread finished without panic");
    assert_eq!(store.mail_count(&key).unwrap(), 500, "all chunks committed");
    assert_eq!(store.folder_count().unwrap(), 3, "the folder rows survived the interleaving");
}

// ---------------------------------------------------------------------------
// FEAT-003 T8 — the store's error values and the mail-list page, exercised
// directly. NFR-MNT-001's 80 % coverage gate is measured by cargo llvm-cov,
// which only sees the Rust suite: the FFI half of the store is driven by the
// C contract harness and cannot count here, so the paths below are covered
// with unit tests rather than left to the ABI layer.
// ---------------------------------------------------------------------------

#[test]
fn store_errors_are_values_with_readable_messages_and_a_cause() {
    let duplicate = IndexError::DuplicateId { id: 7 };
    assert_eq!(format!("{duplicate}"), "duplicate folder id 7 in tree");
    assert!(std::error::Error::source(&duplicate).is_none());

    let missing = IndexError::ParentMissing { id: 3, parent_id: 9 };
    assert_eq!(format!("{missing}"), "folder 3 references missing parent 9");
    assert!(std::error::Error::source(&missing).is_none());

    let migration = IndexError::Migration {
        number: 3,
        message: "no such table".into(),
    };
    assert_eq!(format!("{migration}"), "migration 3 failed: no such table");

    // A real SQL failure arrives through From<rusqlite::Error> and keeps its cause.
    let (_path, store) = fresh_db("error-cause");
    let err = store
        .insert_mail_chunk("key-err", &chunk(1, 999))
        .unwrap_err();
    assert!(matches!(err, IndexError::Sql(_)));
    assert!(format!("{err}").starts_with("index database error:"));
    assert!(std::error::Error::source(&err).is_some());
}

#[test]
fn list_mails_pages_in_insertion_order_and_round_trips_every_field() {
    let (_path, store) = fresh_db("mail-list");
    store.replace_tree("key-list", &nested_tree()).expect("seed the folders");
    store.insert_mail_chunk("key-list", &chunk(100, 2)).expect("page 1");
    store.insert_mail_chunk("key-list", &chunk(100, 2)).expect("page 2");
    store.insert_mail_chunk("key-list", &chunk(50, 3)).expect("page 3");

    let first = store.list_mails("key-list", 2, 0, 100).expect("first page");
    assert_eq!(first.len(), 100, "the page is capped by limit");
    assert_eq!(first[0].subject, "Mail 0");
    assert_eq!(first[99].subject, "Mail 99", "rows come back in insertion order");
    assert_eq!(first[1].folder_id, 2);
    assert_eq!(first[1].sender, Some("sender1@example.invalid".into()));
    assert_eq!(first[1].sent_at, Some("2026-12-16T01:00:00Z".into()));
    assert!(!first[1].is_read, "odd ids are unread in the fixture helper");
    assert_eq!(first[3].attachment_count, 0);
    assert_eq!(first[1].body_offset, 656, "only offsets travel, never bodies");
    assert_eq!(first[1].body_length, 64);

    assert_eq!(store.list_mails("key-list", 2, 100, 100).expect("second page").len(), 100);
    assert_eq!(
        store.list_mails("key-list", 2, 200, 100).expect("beyond the end").len(),
        0,
        "an offset past the last row is an empty page, not an error"
    );
    assert_eq!(store.list_mails("key-list", 3, 0, 100).expect("other folder").len(), 50);
    assert_eq!(store.list_mails("key-list", 999, 0, 100).expect("unknown folder").len(), 0);
    assert_eq!(
        store.list_mails("other-key", 2, 0, 100).expect("other key").len(),
        0,
        "another key's rows are never served"
    );
}
