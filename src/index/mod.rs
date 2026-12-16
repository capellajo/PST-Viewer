//! pstcore::index — the folder and mail index (technical-design §3.3, §4;
//! ADR-003; FEAT-003 adds migration 0003, chunk inserts, count updates and
//! purge — design §4).
//!
//! `replace_tree` is the *only* write path for folders in FEAT-001; the shell
//! renders from the payload, not from SQLite (ADR-004), so the store is the
//! durable index behind that payload. The FEAT-003 worker writes mails into
//! this same store from a spawned thread (D-117).

pub mod worker;

use rusqlite::{Connection, params};
use sha2::{Digest, Sha256};
use std::collections::HashSet;
use std::sync::Mutex;

/// One folder row as it comes back out of the index (§3.3).
///
/// `damaged` is the FEAT-002 column added by migration 0002 (§4): a folder
/// whose child reference could not be resolved (D-105).
#[derive(Debug, Clone, PartialEq, Eq)]
pub struct FolderRow {
    pub id: u64,
    pub parent_id: Option<u64>,
    pub name: String,
    pub depth: u32,
    pub mail_count: u32,
    pub count_provisional: bool,
    pub damaged: bool,
    pub indexed_at: String,
}

/// One mail row as it comes back out of the index (§4 migration 0003).
///
/// The body never leaves the file: only `body_offset`/`body_length` are
/// stored, so the index stays within the NFR-PERF-003 memory bound (AC-07).
#[derive(Debug, Clone, PartialEq, Eq)]
pub struct MailRow {
    pub id: i64,
    pub folder_id: u64,
    pub subject: String,
    pub sender: Option<String>,
    pub sent_at: Option<String>,
    pub is_read: bool,
    pub attachment_count: u32,
    pub body_offset: u64,
    pub body_length: u64,
}

/// A mail row on its way in — the id is SQLite's to assign.
#[derive(Debug, Clone, PartialEq, Eq)]
pub struct NewMailRow {
    pub folder_id: u64,
    pub subject: String,
    pub sender: Option<String>,
    pub sent_at: Option<String>,
    pub is_read: bool,
    pub attachment_count: u32,
    pub body_offset: u64,
    pub body_length: u64,
}

/// Store errors are values (§2). SQL failures wrap through to their cause.
#[derive(Debug)]
pub enum IndexError {
    Sql(rusqlite::Error),
    /// Migration SQL was rejected by SQLite.
    Migration {
        number: u32,
        message: String,
    },
    /// D-003: no foreign key on `parent_id`, so `replace_tree` validates that
    /// every parent exists in the tree it is given.
    ParentMissing {
        id: u64,
        parent_id: u64,
    },
    DuplicateId {
        id: u64,
    },
}

impl std::error::Error for IndexError {
    fn source(&self) -> Option<&(dyn std::error::Error + 'static)> {
        match self {
            IndexError::Sql(e) => Some(e),
            _ => None,
        }
    }
}

impl std::fmt::Display for IndexError {
    fn fmt(&self, f: &mut std::fmt::Formatter<'_>) -> std::fmt::Result {
        match self {
            IndexError::Sql(e) => write!(f, "index database error: {e}"),
            IndexError::Migration { number, message } => {
                write!(f, "migration {number} failed: {message}")
            }
            IndexError::ParentMissing { id, parent_id } => {
                write!(f, "folder {id} references missing parent {parent_id}")
            }
            IndexError::DuplicateId { id } => write!(f, "duplicate folder id {id} in tree"),
        }
    }
}

impl From<rusqlite::Error> for IndexError {
    fn from(e: rusqlite::Error) -> IndexError {
        IndexError::Sql(e)
    }
}

/// A migration is a numbered SQL file under `migrations/`, holding its `up`
/// statements and, after the `-- down` marker, its `down` statements (§4).
/// The files on disk are the source of truth; they are embedded at build time
/// so the runner does not depend on the working directory at runtime.
struct Migration {
    number: u32,
    sql: &'static str,
}

const MIGRATIONS: &[Migration] = &[
    Migration {
        number: 1,
        sql: include_str!("migrations/0001_folders.sql"),
    },
    Migration {
        number: 2,
        sql: include_str!("migrations/0002_folder_damage.sql"),
    },
    Migration {
        number: 3,
        sql: include_str!("migrations/0003_mail_index.sql"),
    },
];

const DOWN_MARKER: &str = "-- down";

fn up_and_down(sql: &str) -> (&str, &str) {
    match sql.find(DOWN_MARKER) {
        Some(i) => (&sql[..i], &sql[i + DOWN_MARKER.len()..]),
        None => (sql, ""),
    }
}

/// The store owns the connection; opening it applies every pending migration
/// (§4: "applied at first DB open", `PRAGMA foreign_keys = ON`).
///
/// §3.3 fixes the write signatures as `…(&self, …)`, so the connection is
/// held behind a `Mutex`: transactions need mutable access without changing
/// the contract's `&self`. D-117: from FEAT-003 on the worker thread and the
/// shell-side snapshot share one store, and rusqlite's default busy timeout
/// is 0 — a `RefCell` here would either panic on overlapping borrows or, with
/// a second connection, hit `SQLITE_BUSY`. The `Mutex` serializes access on
/// the single connection instead.
pub struct FolderStore {
    conn: Mutex<Connection>,
}

impl FolderStore {
    pub fn open(path: &str) -> Result<FolderStore, IndexError> {
        let conn = Connection::open(path)?;
        conn.pragma_update(None, "foreign_keys", "ON")?;
        let store = FolderStore {
            conn: Mutex::new(conn),
        };
        store.apply_migrations()?;
        Ok(store)
    }

    /// Serializes every store call onto the one connection (D-117).
    fn conn(&self) -> std::sync::MutexGuard<'_, Connection> {
        self.conn.lock().unwrap_or_else(|poisoned| poisoned.into_inner())
    }

    fn apply_migrations(&self) -> Result<(), IndexError> {
        self.conn()
            .execute(
                "CREATE TABLE IF NOT EXISTS schema_migrations (
                    number     INTEGER PRIMARY KEY,
                    applied_at TEXT    NOT NULL
                )",
                [],
            )?;

        let mut applied: HashSet<u32> = HashSet::new();
        {
            let conn = self.conn();
            let mut stmt = conn.prepare("SELECT number FROM schema_migrations")?;
            let mut rows = stmt.query([])?;
            while let Some(row) = rows.next()? {
                applied.insert(row.get::<_, u32>(0)?);
            }
        }

        for m in MIGRATIONS {
            if applied.contains(&m.number) {
                continue;
            }
            let (up, _) = up_and_down(m.sql);
            let mut conn = self.conn();
            let tx = conn.transaction()?;
            tx.execute_batch(up).map_err(|e| IndexError::Migration {
                number: m.number,
                message: e.to_string(),
            })?;
            tx.execute(
                "INSERT INTO schema_migrations (number, applied_at) VALUES (?1, strftime('%Y-%m-%dT%H:%M:%SZ','now'))",
                params![m.number],
            )?;
            tx.commit()?;
        }
        Ok(())
    }

    /// Rolls every applied migration back, down to a fresh database — the
    /// `down` half of §4, exercised by the migration test.
    pub fn rollback(&self) -> Result<(), IndexError> {
        for m in MIGRATIONS.iter().rev() {
            let (_, down) = up_and_down(m.sql);
            if down.trim().is_empty() {
                continue;
            }
            let mut conn = self.conn();
            let tx = conn.transaction()?;
            tx.execute_batch(down).map_err(|e| IndexError::Migration {
                number: m.number,
                message: e.to_string(),
            })?;
            tx.execute("DELETE FROM schema_migrations WHERE number = ?1", params![m.number])?;
            tx.commit()?;
        }
        // Nothing left: the database is fresh again.
        self.conn()
            .execute("DROP TABLE IF EXISTS schema_migrations", [])?;
        Ok(())
    }

    /// The only write path for folders (§3.3): drop rows belonging to other
    /// `pst_key` values, then insert `tree` in payload order. Returns the
    /// number of rows written.
    pub fn replace_tree(
        &self,
        pst_key: &str,
        tree: &[crate::open::FolderNode],
    ) -> Result<u32, IndexError> {
        let ids: HashSet<u64> = tree.iter().map(|n| n.id).collect();
        for n in tree {
            if let Some(parent) = n.parent_id {
                if !ids.contains(&parent) {
                    return Err(IndexError::ParentMissing {
                        id: n.id,
                        parent_id: parent,
                    });
                }
            }
        }
        if ids.len() != tree.len() {
            return Err(IndexError::DuplicateId {
                id: tree.iter().map(|n| n.id).max().unwrap_or(0),
            });
        }

        let mut conn = self.conn();
        let tx = conn.transaction()?;
        // "Replace" has to clear this key's own rows too: §5.3 makes
        // openPst call replace_tree on every successful open, and AC-04 opens
        // the same file twice (dialog then drop). Without this the PRIMARY KEY
        // (pst_key, id) rejects the second payload (see design §3.3 amendment).
        tx.execute("DELETE FROM folders WHERE pst_key != ?1", params![pst_key])?;
        tx.execute("DELETE FROM folders WHERE pst_key = ?1", params![pst_key])?;
        for n in tree {
            tx.execute(
                "INSERT INTO folders (pst_key, id, parent_id, name, depth, mail_count, count_provisional, damaged, indexed_at)
                 VALUES (?1, ?2, ?3, ?4, ?5, ?6, ?7, ?8, strftime('%Y-%m-%dT%H:%M:%SZ','now'))",
                params![
                    pst_key,
                    n.id as i64,
                    n.parent_id.map(|p| p as i64),
                    &n.name,
                    n.depth as i64,
                    n.mail_count as i64,
                    i64::from(n.count_provisional),
                    // §4: the damage flag travels with the node (D-105); the
                    // root container carries it too, so root damage is visible.
                    i64::from(n.damaged),
                ],
            )?;
        }
        tx.commit()?;
        Ok(tree.len() as u32)
    }

    /// All folders for one `pst_key`, in payload order (rowid follows the
    /// breadth-first insert order, so parents precede children).
    pub fn all_folders(&self, pst_key: &str) -> Result<Vec<FolderRow>, IndexError> {
        let conn = self.conn();
        let mut stmt = conn.prepare(
            "SELECT id, parent_id, name, depth, mail_count, count_provisional, damaged, indexed_at
             FROM folders WHERE pst_key = ?1
             ORDER BY rowid",
        )?;
        let rows = stmt.query_map(params![pst_key], |row| {
            Ok(FolderRow {
                id: row.get::<_, i64>(0)? as u64,
                parent_id: row.get::<_, Option<i64>>(1)?.map(|p| p as u64),
                name: row.get::<_, String>(2)?,
                depth: row.get::<_, i64>(3)? as u32,
                mail_count: row.get::<_, i64>(4)? as u32,
                count_provisional: row.get::<_, i64>(5)? != 0,
                damaged: row.get::<_, i64>(6)? != 0,
                indexed_at: row.get::<_, String>(7)?,
            })
        })?;
        rows.collect::<Result<Vec<_>, _>>().map_err(IndexError::Sql)
    }

    /// Number of folder rows currently in the index (any key) — used by tests
    /// and by the status line.
    pub fn folder_count(&self) -> Result<u32, IndexError> {
        let n: u32 = self
            .conn()
            .query_row("SELECT COUNT(*) FROM folders", [], |row| row.get(0))?;
        Ok(n)
    }

    /// Inserts one 100-record chunk in a single transaction (D-109: the
    /// worker commits per chunk, never per record, and never mid-record).
    /// Returns the number of rows written. A row whose `(pst_key, folder_id)`
    /// has no folder row is rejected by the migration-0003 foreign key.
    pub fn insert_mail_chunk(&self, pst_key: &str, chunk: &[NewMailRow]) -> Result<u32, IndexError> {
        let mut conn = self.conn();
        let tx = conn.transaction()?;
        for m in chunk {
            tx.execute(
                "INSERT INTO mails (pst_key, folder_id, subject, sender, sent_at, is_read, attachment_count, body_offset, body_length)
                 VALUES (?1, ?2, ?3, ?4, ?5, ?6, ?7, ?8, ?9)",
                params![
                    pst_key,
                    m.folder_id as i64,
                    &m.subject,
                    m.sender,
                    m.sent_at,
                    i64::from(m.is_read),
                    m.attachment_count as i64,
                    m.body_offset as i64,
                    m.body_length as i64,
                ],
            )?;
        }
        tx.commit()?;
        Ok(chunk.len() as u32)
    }

    /// Bumps a folder's `mail_count` to `count` — but never down (FR-BROW-004:
    /// counts only grow while indexing; a re-walk of the same folder must not
    /// undo what the user already saw).
    pub fn update_count(
        &self,
        pst_key: &str,
        folder_id: u64,
        count: u32,
        provisional: bool,
    ) -> Result<(), IndexError> {
        self.conn().execute(
            "UPDATE folders
             SET mail_count = MAX(mail_count, ?2), count_provisional = ?3
             WHERE pst_key = ?1 AND id = ?4",
            params![pst_key, count as i64, i64::from(provisional), folder_id as i64],
        )?;
        Ok(())
    }

    /// Removes everything a handle's file owns: the key's folder rows, and —
    /// through the 0003 foreign key's `ON DELETE CASCADE` — its mail rows
    /// (D-113: purge only on close or replace, never mid-index). Returns the
    /// number of mail rows the cascade cleared.
    pub fn purge(&self, pst_key: &str) -> Result<u32, IndexError> {
        let conn = self.conn();
        let mails: u32 = conn.query_row(
            "SELECT COUNT(*) FROM mails WHERE pst_key = ?1",
            params![pst_key],
            |row| row.get(0),
        )?;
        conn.execute("DELETE FROM folders WHERE pst_key = ?1", params![pst_key])?;
        Ok(mails)
    }

    /// One page of indexed mails for one folder (FR-BROW-008): ordered by
    /// insertion id, capped by `limit`. `pst_mail_list` caps `limit` at 100
    /// before it gets here; the store itself does not second-guess the caller.
    pub fn list_mails(
        &self,
        pst_key: &str,
        folder_id: u64,
        offset: u32,
        limit: u32,
    ) -> Result<Vec<MailRow>, IndexError> {
        let conn = self.conn();
        let mut stmt = conn.prepare(
            "SELECT id, folder_id, subject, sender, sent_at, is_read, attachment_count, body_offset, body_length
             FROM mails WHERE pst_key = ?1 AND folder_id = ?2
             ORDER BY id
             LIMIT ?3 OFFSET ?4",
        )?;
        let rows = stmt.query_map(
            params![pst_key, folder_id as i64, limit as i64, offset as i64],
            |row| {
                Ok(MailRow {
                    id: row.get::<_, i64>(0)?,
                    folder_id: row.get::<_, i64>(1)? as u64,
                    subject: row.get::<_, String>(2)?,
                    sender: row.get::<_, Option<String>>(3)?,
                    sent_at: row.get::<_, Option<String>>(4)?,
                    is_read: row.get::<_, i64>(5)? != 0,
                    attachment_count: row.get::<_, i64>(6)? as u32,
                    body_offset: row.get::<_, i64>(7)? as u64,
                    body_length: row.get::<_, i64>(8)? as u64,
                })
            },
        )?;
        rows.collect::<Result<Vec<_>, _>>().map_err(IndexError::Sql)
    }

    /// Number of indexed mails for one key — the worker's progress counter
    /// mirror and the purge-cascade witness.
    pub fn mail_count(&self, pst_key: &str) -> Result<u32, IndexError> {
        let n: u32 = self.conn().query_row(
            "SELECT COUNT(*) FROM mails WHERE pst_key = ?1",
            params![pst_key],
            |row| row.get(0),
        )?;
        Ok(n)
    }
}

/// The seam §5.3 needs: `OpenController` calls `replace_tree` on every
/// successful open. §3.2 exports no store function and §2 rule 3 keeps every
/// index write in the store module, so the write happens here, in Rust,
/// reached from `pst_open`'s Ok arm — the bridge stays logic-free (§3.2 rule 5).
///
/// The database path is the env var `PST_INDEX_DB` (the design fixes none;
/// the shell sets it at startup — see `shell/src/main.cpp`). Unset means
/// "no index configured" and the write is an explicit no-op. A failing write
/// never fails the open: §5.3 renders from the payload, not SQLite (ADR-004),
/// so an index hiccup must not change the visible outcome.
pub fn index_tree_on_open(path: &str, tree: &[crate::open::FolderNode]) -> Result<u32, IndexError> {
    let Some(db) = index_db_path() else {
        return Ok(0);
    };
    let size = std::fs::metadata(path).map(|m| m.len()).unwrap_or(0);
    let store = FolderStore::open(&db)?;
    store.replace_tree(&pst_key(path, size), tree)
}

/// The configured index database path, or `None` when none is configured.
/// `PST_INDEX_DB` unset or blank means "no index" (design §4, D-107).
pub fn index_db_path() -> Option<String> {
    match std::env::var("PST_INDEX_DB") {
        Ok(v) if !v.trim().is_empty() => Some(v),
        _ => None,
    }
}

/// `pst_key = sha256(normalized_path) ++ file_size_bytes` (§3.3): the hex
/// digest followed by the decimal byte count.
pub fn pst_key(path: &str, size_bytes: u64) -> String {
    let normalized = normalize_path(path);
    let mut hasher = Sha256::new();
    hasher.update(normalized.as_bytes());
    let digest = hasher.finalize();
    const HEX: &[u8; 16] = b"0123456789abcdef";
    let mut out = String::with_capacity(64 + 20);
    for b in digest {
        out.push(HEX[(b >> 4) as usize] as char);
        out.push(HEX[(b & 0x0f) as usize] as char);
    }
    out.push_str(&size_bytes.to_string());
    out
}

/// Canonical absolute path when the file can be resolved; otherwise the path
/// as given, with redundant separators folded.
fn normalize_path(path: &str) -> String {
    match std::fs::canonicalize(path) {
        Ok(canonical) => canonical.to_string_lossy().into_owned(),
        Err(_) => path.trim().to_string(),
    }
}
