-- 0003_mail_index — the mail index the FEAT-003 worker fills in 100-record
-- chunks (design §4, verbatim SQL; D-109; bodies never stored, NFR-PERF-003)
-- up
CREATE TABLE IF NOT EXISTS mails (
    id               INTEGER PRIMARY KEY,
    pst_key          TEXT    NOT NULL,
    folder_id        INTEGER NOT NULL,
    subject          TEXT    NOT NULL DEFAULT '',
    sender           TEXT,
    sent_at          TEXT,
    is_read          INTEGER NOT NULL DEFAULT 0,
    attachment_count INTEGER NOT NULL DEFAULT 0,
    body_offset      INTEGER,
    body_length      INTEGER,
    FOREIGN KEY (pst_key, folder_id) REFERENCES folders(pst_key, id) ON DELETE CASCADE
);

CREATE INDEX IF NOT EXISTS idx_mails_folder ON mails (pst_key, folder_id, id);

-- down
DROP INDEX IF EXISTS idx_mails_folder;
DROP TABLE IF EXISTS mails;
