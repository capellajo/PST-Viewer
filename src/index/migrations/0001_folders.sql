-- 0001_folders — folder index table (technical-design §4, verbatim)
-- up
CREATE TABLE IF NOT EXISTS folders (
    pst_key           TEXT    NOT NULL,
    id                INTEGER NOT NULL,          -- 64-bit PST folder id
    parent_id         INTEGER,                   -- NULL for the root container
    name              TEXT    NOT NULL,
    depth             INTEGER NOT NULL DEFAULT 0,
    mail_count        INTEGER NOT NULL DEFAULT 0,
    count_provisional INTEGER NOT NULL DEFAULT 1,
    indexed_at        TEXT    NOT NULL,
    PRIMARY KEY (pst_key, id)
);

CREATE INDEX IF NOT EXISTS idx_folders_parent  ON folders (pst_key, parent_id);
CREATE INDEX IF NOT EXISTS idx_folders_depth   ON folders (pst_key, depth);

-- down
DROP INDEX IF EXISTS idx_folders_depth;
DROP INDEX IF EXISTS idx_folders_parent;
DROP TABLE IF EXISTS folders;
