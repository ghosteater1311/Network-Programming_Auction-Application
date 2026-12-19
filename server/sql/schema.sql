
PRAGMA foreign_keys = ON;

BEGIN TRANSACTION;

-- =============================================
-- 1. USERS TABLE
-- =============================================

CREATE TABLE IF NOT EXISTS users (
    id INTEGER PRIMARY KEY AUTOINCREMENT,

    username TEXT NOT NULL UNIQUE
        CHECK (length(username) BETWEEN 3 AND 32),

    pass_hash TEXT NOT NULL,

    salt TEXT NOT NULL,

    created_at INTEGER NOT NULL
        DEFAULT (strftime('%s', 'now'))
);

-- =============================================
-- 2. ROOMS TABLE
-- =============================================

CREATE TABLE IF NOT EXISTS rooms (
    id INTEGER PRIMARY KEY AUTOINCREMENT,

    name TEXT NOT NULL
        CHECK (length(name) BETWEEN 1 AND 100),

    description TEXT NOT NULL DEFAULT '',

    owner_id INTEGER NOT NULL,

    password_hash TEXT,

    created_at INTEGER NOT NULL
        DEFAULT (strftime('%s', 'now')),

    is_open INTEGER NOT NULL DEFAULT 1
        CHECK (is_open IN (0, 1)),

    FOREIGN KEY (owner_id)
        REFERENCES users(id)
);

-- =============================================
-- 3. ITEMS TABLE
-- =============================================

CREATE TABLE IF NOT EXISTS items (
    id INTEGER PRIMARY KEY AUTOINCREMENT,

    room_id INTEGER NOT NULL,

    seller_id INTEGER NOT NULL,

    name TEXT NOT NULL
        CHECK (length(name) BETWEEN 1 AND 100),

    description TEXT NOT NULL DEFAULT '',

    start_price INTEGER NOT NULL
        CHECK (start_price >= 0),

    buy_now_price INTEGER NOT NULL
        CHECK (buy_now_price > start_price),

    duration_sec INTEGER NOT NULL
        CHECK (duration_sec > 0),

    scheduled_start INTEGER NOT NULL,

    status TEXT NOT NULL DEFAULT 'PENDING'
        CHECK (
            status IN (
                'PENDING',
                'ACTIVE',
                'SOLD',
                'UNSOLD',
                'DELETED'
            )
        ),

    current_price INTEGER NOT NULL
        CHECK (current_price >= start_price),

    winner_id INTEGER,

    created_at INTEGER NOT NULL
        DEFAULT (strftime('%s', 'now')),

    started_at INTEGER,

    ends_at INTEGER,

    ended_at INTEGER,

    final_price INTEGER
        CHECK (final_price >= 0),

    FOREIGN KEY (room_id)
        REFERENCES rooms(id),

    FOREIGN KEY (seller_id)
        REFERENCES users(id),

    FOREIGN KEY (winner_id)
        REFERENCES users(id),

    CHECK (
        winner_id IS NULL
        OR winner_id != seller_id
    ),

    CHECK (
        status != 'SOLD'
        OR (
            winner_id IS NOT NULL
            AND final_price IS NOT NULL
            AND ended_at IS NOT NULL
        )
    )
);

-- =============================================
-- 4. BIDS TABLE
-- =============================================

CREATE TABLE IF NOT EXISTS bids (
    id INTEGER PRIMARY KEY AUTOINCREMENT,

    item_id INTEGER NOT NULL,

    user_id INTEGER NOT NULL,

    amount INTEGER NOT NULL
        CHECK (amount > 0),

    created_at INTEGER NOT NULL
        DEFAULT (strftime('%s', 'now')),

    accepted INTEGER NOT NULL DEFAULT 1
        CHECK (accepted IN (0, 1)),

    FOREIGN KEY (item_id)
        REFERENCES items(id),

    FOREIGN KEY (user_id)
        REFERENCES users(id)
);

-- =============================================
-- 5. ROOM VISITS TABLE
-- =============================================

CREATE TABLE IF NOT EXISTS room_visits (
    id INTEGER PRIMARY KEY AUTOINCREMENT,

    room_id INTEGER NOT NULL,

    user_id INTEGER NOT NULL,

    joined_at INTEGER NOT NULL
        DEFAULT (strftime('%s', 'now')),

    left_at INTEGER,

    FOREIGN KEY (room_id)
        REFERENCES rooms(id),

    FOREIGN KEY (user_id)
        REFERENCES users(id),

    CHECK (
        left_at IS NULL
        OR left_at >= joined_at
    )
);

-- =============================================
-- 6. INDEXES
-- =============================================

CREATE INDEX IF NOT EXISTS idx_rooms_owner
ON rooms(owner_id);

CREATE INDEX IF NOT EXISTS idx_items_queue
ON items(room_id, status, scheduled_start, created_at);

CREATE INDEX IF NOT EXISTS idx_items_seller
ON items(seller_id);

CREATE INDEX IF NOT EXISTS idx_items_winner
ON items(winner_id);

CREATE INDEX IF NOT EXISTS idx_bids_item
ON bids(item_id, created_at);

CREATE INDEX IF NOT EXISTS idx_bids_user
ON bids(user_id);

CREATE INDEX IF NOT EXISTS idx_visits_user
ON room_visits(user_id);

CREATE INDEX IF NOT EXISTS idx_visits_room
ON room_visits(room_id);

-- Only one active auction item per room.

CREATE UNIQUE INDEX IF NOT EXISTS idx_one_active_item
ON items(room_id)
WHERE status = 'ACTIVE';

-- Only rooms with an absent owner need a deadline. Store it across restarts.
CREATE TABLE IF NOT EXISTS room_deadlines (
    room_id INTEGER PRIMARY KEY REFERENCES rooms(id),
    closes_at_ms INTEGER NOT NULL
);

CREATE INDEX IF NOT EXISTS idx_room_deadlines ON room_deadlines(closes_at_ms);

-- Use the same clock for the two-minute timer and admission at the deadline.
CREATE VIEW IF NOT EXISTS open_rooms AS
SELECT r.*, d.closes_at_ms FROM rooms r
LEFT JOIN room_deadlines d ON d.room_id = r.id
WHERE r.is_open = 1 AND (d.closes_at_ms IS NULL OR
    d.closes_at_ms > CAST(ROUND((julianday('now') - 2440587.5) * 86400000) AS INTEGER));

-- Record the timeout in the same statement as the owner leaving.
CREATE TRIGGER IF NOT EXISTS owner_leaves
AFTER UPDATE OF left_at ON room_visits
WHEN OLD.left_at IS NULL AND NEW.left_at IS NOT NULL
AND EXISTS (SELECT 1 FROM rooms
            WHERE id = NEW.room_id AND owner_id = NEW.user_id AND is_open = 1)
BEGIN
    INSERT OR IGNORE INTO room_deadlines(room_id, closes_at_ms)
    VALUES (NEW.room_id, CAST(ROUND((julianday('now') - 2440587.5) * 86400000) AS INTEGER) + 120000);
END;

CREATE TRIGGER IF NOT EXISTS owner_returns
AFTER INSERT ON room_visits
WHEN NEW.left_at IS NULL
AND EXISTS (SELECT 1 FROM rooms WHERE id = NEW.room_id AND owner_id = NEW.user_id)
BEGIN
    DELETE FROM room_deadlines WHERE room_id = NEW.room_id;
END;

COMMIT;
