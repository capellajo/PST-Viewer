-- 0002_folder_damage — per-folder damage flag (design §3.1, §5)
-- up
ALTER TABLE folders ADD COLUMN damaged INTEGER NOT NULL DEFAULT 0;
-- down
ALTER TABLE folders DROP COLUMN damaged;   -- SQLite >= 3.35 (rusqlite bundled)
