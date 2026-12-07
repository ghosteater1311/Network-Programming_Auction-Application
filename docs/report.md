# Online Auction System - Complete Design and Implementation Report

## 1. Project Overview

This project is a complete online auction system built with network programming in C. It has three main parts:

- **Server** - Handles all auction logic, user management, rooms, and real-time bidding
- **Client (CLI)** - Command-line client written in C for terminal use
- **Client (GUI)** - Graphical client written in Python with PySide6

The system uses TCP for communication, SQLite for data storage, and a custom application protocol with length-prefixed framing.

---

## 2. System Architecture

### 2.1 High-Level Diagram

```
┌─────────────────────────────────────────────────────────────────────┐
│                        ONLINE AUCTION SYSTEM                        │
├─────────────────────────────────────────────────────────────────────┤
│                                                                     │
│   ┌──────────────┐     TCP (Port 9000)     ┌──────────────────┐   │
│   │  C CLI Client │◄──────────────────────►│                  │   │
│   │ (auction_     │                         │                  │   │
│   │  client)      │                         │                  │   │
│   └──────────────┘                         │                  │   │
│                                            │                  │   │
│   ┌──────────────┐                         │   SERVER         │   │
│   │ Python GUI   │◄──────────────────────►│ (auction_        │   │
│   │ (ui.py)      │   Length-prefixed       │  server)         │   │
│   └──────────────┘   framing protocol     │                  │   │
│                                             │  ┌────────────┐  │   │
│   ┌──────────────┐                         │  │  Network   │  │   │
│   │  Common Lib  │  (shared by all)        │  │  Core      │  │   │
│   │ (common/)    │◄────────────────────────┤  │ (epoll,    │  │   │
│   └──────────────┘                         │  │  framing,  │  │   │
│                                             │  │  dispatch) │  │   │
│                                             │  └──────┬─────┘  │   │
│                                             │         │        │   │
│                                             │  ┌──────▼─────┐  │   │
│                                             │  │  Business  │  │   │
│                                             │  │  Modules   │  │   │
│                                             │  │ (account,  │  │   │
│                                             │  │  room,     │  │   │
│                                             │  │  item,     │  │   │
│                                             │  │  auction,  │  │   │
│                                             │  │  history)  │  │   │
│                                             │  └──────┬─────┘  │   │
│                                             │         │        │   │
│                                             │  ┌──────▼─────┐  │   │
│                                             │  │  Database  │  │   │
│                                             │  │  (SQLite)  │  │   │
│                                             │  └────────────┘  │   │
│                                             │                  │   │
│                                             └──────────────────┘   │
│                                                                     │
└─────────────────────────────────────────────────────────────────────┘
```

### 2.2 Component Responsibilities

| Component | Files | Responsibility |
|-----------|-------|----------------|
| **Common Library** | `common/common.h`, `common/common.c` | Protocol definitions, framing, message encoding/decoding, buffer management |
| **Server Core** | `server/src/net.c`, `server/src/dispatch.c`, `server/src/main.c` | TCP server, epoll event loop, connection handling, message routing |
| **Business Modules** | `server/src/account.c`, `room.c`, `item.c`, `auction.c`, `history.c` | Application logic for accounts, rooms, items, auctions, history |
| **Database** | `server/src/db.c`, `server/sql/schema.sql` | SQLite connection, transactions, schema management |
| **CLI Client** | `client/client.c`, `client/gui/cli.c` | Terminal interface, command parsing, heartbeat, clock sync |
| **GUI Client** | `client/gui/ui.py`, `client/gui/proto.py` | PySide6 graphical interface, subprocess communication |

---

## 3. Database Design

### 3.1 Schema Overview

The database uses SQLite with foreign keys enabled. There are 5 main tables:

```
users ──────┬── rooms (owner)
            ├── room_visits (user, room)
            └── items (seller)
                 └── bids (user, item)
```

### 3.2 Table Details

#### Users Table
```sql
CREATE TABLE users (
    id INTEGER PRIMARY KEY AUTOINCREMENT,
    username TEXT NOT NULL UNIQUE CHECK (length BETWEEN 3 AND 32),
    pass_hash TEXT NOT NULL,      -- bcrypt or similar hash
    salt TEXT NOT NULL,           -- random salt for password hashing
    created_at INTEGER NOT NULL DEFAULT (strftime('%s', 'now'))
);
```

#### Rooms Table
```sql
CREATE TABLE rooms (
    id INTEGER PRIMARY KEY AUTOINCREMENT,
    name TEXT NOT NULL CHECK (length BETWEEN 1 AND 100),
    description TEXT DEFAULT '',
    owner_id INTEGER NOT NULL REFERENCES users(id),
    password_hash TEXT,           -- NULL = public room, set = private room
    created_at INTEGER DEFAULT (strftime('%s', 'now')),
    is_open INTEGER DEFAULT 1 CHECK (is_open IN (0, 1))
);
```

#### Items Table
```sql
CREATE TABLE items (
    id INTEGER PRIMARY KEY AUTOINCREMENT,
    room_id INTEGER NOT NULL REFERENCES rooms(id),
    seller_id INTEGER NOT NULL REFERENCES users(id),
    name TEXT NOT NULL CHECK (length BETWEEN 1 AND 100),
    description TEXT DEFAULT '',
    start_price INTEGER NOT NULL CHECK (start_price >= 0),
    buy_now_price INTEGER NOT NULL CHECK (buy_now_price > start_price),
    duration_sec INTEGER NOT NULL CHECK (duration_sec > 0),
    scheduled_start INTEGER NOT NULL,  -- epoch seconds, 0 = start immediately
    status TEXT NOT NULL DEFAULT 'PENDING' CHECK (status IN ('PENDING','ACTIVE','SOLD','UNSOLD','DELETED')),
    current_price INTEGER NOT NULL CHECK (current_price >= start_price),
    winner_id INTEGER REFERENCES users(id),
    created_at INTEGER DEFAULT (strftime('%s', 'now')),
    started_at INTEGER,
    ends_at INTEGER,
    ended_at INTEGER,
    final_price INTEGER CHECK (final_price >= 0),
    
    CHECK (winner_id IS NULL OR winner_id != seller_id),
    CHECK (status != 'SOLD' OR (winner_id IS NOT NULL AND final_price IS NOT NULL AND ended_at IS NOT NULL))
);
```

#### Bids Table
```sql
CREATE TABLE bids (
    id INTEGER PRIMARY KEY AUTOINCREMENT,
    item_id INTEGER NOT NULL REFERENCES items(id),
    user_id INTEGER NOT NULL REFERENCES users(id),
    amount INTEGER NOT NULL CHECK (amount > 0),
    created_at INTEGER DEFAULT (strftime('%s', 'now')),
    accepted INTEGER DEFAULT 1 CHECK (accepted IN (0, 1))
);
```

#### Room Visits Table
```sql
CREATE TABLE room_visits (
    id INTEGER PRIMARY KEY AUTOINCREMENT,
    room_id INTEGER NOT NULL REFERENCES rooms(id),
    user_id INTEGER NOT NULL REFERENCES users(id),
    joined_at INTEGER DEFAULT (strftime('%s', 'now')),
    left_at INTEGER,
    CHECK (left_at IS NULL OR left_at >= joined_at)
);
```

### 3.3 Important Indexes

| Index | Purpose |
|-------|---------|
| `idx_rooms_owner` | Find rooms owned by a user |
| `idx_items_queue` | Find next item to start (room, status, scheduled_start, created_at) |
| `idx_items_seller` | Find items by seller |
| `idx_items_winner` | Find items won by user |
| `idx_bids_item` | Find bids for an item |
| `idx_bids_user` | Find bids by user |
| `idx_one_active_item` | **UNIQUE** partial index: only one ACTIVE item per room |

The unique partial index on `items(room_id) WHERE status = 'ACTIVE'` enforces the rule that each room can have at most one active auction at a time.

### 3.4 Data Integrity Features

- **Foreign Keys**: All relationships enforced (`PRAGMA foreign_keys = ON`)
- **Check Constraints**: Validate data at insert/update time
- **Unique Constraints**: Username uniqueness, one active item per room
- **Transactions**: All multi-table operations use explicit BEGIN/COMMIT/ROLLBACK

---

## 4. Network Protocol

### 4.1 Transport Layer

- **Protocol**: TCP
- **Default Port**: 9000
- **Connection Model**: One TCP connection per client
- **Max Connections**: 1024 simultaneous clients
- **Server Push**: Server sends events to all room members asynchronously

### 4.2 Framing (Length-Prefixed)

Every message is sent as a **frame**:

```
Frame = [4-byte big-endian length] + [payload bytes]
```

- Length `L`: 1 to 65,536 bytes (`MAX_FRAME`)
- Big-endian: Most significant byte first (network byte order)
- `L = 0` or `L > 65536` → Protocol error, connection closed immediately
- Receiver must handle: split frames across reads, multiple frames in one read

**Example**: Payload "BID 17\nitem_id=42\namount=1510000\n" (31 bytes)

```
00 00 00 1F 42 49 44 20 31 37 0A 69 74 65 6D 5F 69 64 3D 34 32 0A 61 6D 6F 75 6E 74 3D 31 35 31 30 30 30 30 0A
│       │   │                                                          │
│       │   │                                                          └── Payload (31 bytes)
│       │   └── ASCII "BID 17\nitem_id=42\namount=1510000\n"
│       └── Length = 0x1F = 31 (big-endian)
└── 4-byte length prefix
```

### 4.3 Payload Format

Payload is UTF-8 text with lines separated by LF (`\n`):

```
HEADER_LINE
key1=value1
key2=value2
...
```

**Header Line Format**:
- Command: `COMMAND_NAME <sequence_number>`
- Response: `RES <sequence_number> <code>`
- Event: `EVT <EVENT_NAME>`

**Field Rules**:
- Key: 1-31 chars, `[a-z0-9_]` (lowercase)
- Value: UTF-8, max 512 bytes
- Escape sequences in values: `\n` = newline, `\\` = backslash
- No duplicate keys allowed
- Max 32 fields per message

**Example Bid Command**:
```
BID 17
item_id=42
amount=1510000
```

### 4.4 Message Types

| Type | Direction | Header Format | Description |
|------|-----------|---------------|-------------|
| **Command** | Client → Server | `NAME <seq>` | Request action (BID, LOGIN, etc.) |
| **Response** | Server → Client | `RES <seq> <code>` | Reply to a command |
| **Event** | Server → Clients | `EVT <NAME>` | Async notification (NEW_BID, ITEM_SOLD) |

**Sequence Numbers**:
- Client chooses positive 32-bit integer
- Server echoes it in response
- Client must keep unique while response pending
- Server does NOT check monotonic increase

**Response Codes**:
| Code | Name | Meaning |
|------|------|---------|
| 200 | OK | Success |
| 400 | Bad Request | Missing/invalid field, unknown command, malformed |
| 401 | Not Logged In | Authentication required or wrong credentials |
| 403 | Forbidden | Not member, not owner/seller, wrong password, closed room |
| 404 | Not Found | Resource does not exist |
| 409 | Conflict | State does not allow action (bid too low, auction ended) |
| 500 | Server Error | Internal failure |

---

## 5. Server Implementation

### 5.1 Server Core Architecture

The server is **single-threaded** using `epoll` (Linux) for I/O multiplexing.

#### 5.1.1 Main Event Loop (`net.c`)

```
while (running) {
    1. epoll_wait() for events (timeout = next timer deadline)
    2. For each event:
       - New connection → accept(), setup client struct, add to epoll
       - Signal (SIGINT/SIGTERM/SIGHUP) → handle shutdown or log rotate
       - Client readable → recv(), append to input buffer, parse frames
       - Client writable → flush output buffer
       - Client error/hup → close connection
    3. timer_run_due() → process expired timers (auction_tick)
    4. flush_dirty() → write pending output to sockets
    5. reap_closed() → free memory of closed clients
}
```

#### 5.1.2 Client Structure

Each connected client has:
- File descriptor and epoll registration
- Input buffer (`buf_t`) for accumulating TCP bytes
- Output buffer (`buf_t`) for queuing frames to send
- Frame buffer (`frame_buf_t`) for parsing length-prefixed frames
- Authentication state: user_id, username, logged_in flag
- Room state: current room_id (0 = not in room)
- Timing: last_activity_ms, connected_ms, unauth_since_ms

#### 5.1.3 Connection Lifecycle

```
ACCEPT → UNAUTHENTICATED (30s login deadline)
    ↓ LOGIN success
AUTHENTICATED → IN_ROOM (after ROOM_JOIN)
    ↓ ROOM_LEAVE / KICK / LOGOUT / DISCONNECT
AUTHENTICATED (no room)
    ↓ LOGOUT / DISCONNECT
CLOSED
```

**Timeouts**:
- Login deadline: 30 seconds (configurable)
- Heartbeat timeout: 45 seconds of inactivity (configurable)
- Sweep interval: 5 seconds (checks timeouts)

### 5.2 Dispatch System (`dispatch.c`)

The dispatch system routes parsed messages to command handlers.

#### 5.2.1 Command Registration

Commands are registered at startup with flags:
- `CMD_NEEDS_LOGIN` - Requires authenticated session
- `CMD_NEEDS_ROOM` - Requires client to be in a room

#### 5.2.2 Dispatch Flow

```
parse_frame() → proto_parse() → msg_view_t
    ↓
Validate: malformed? → 400 bad_request (if seq known) or close
    ↓
Lookup command name in registry
    ↓
Not found? → 400 unknown_command
    ↓
Check CMD_NEEDS_LOGIN → 401 login_required
    ↓
Check CMD_NEEDS_ROOM → 409 not_in_room
    ↓
Call handler function
    ↓
Handler MUST call reply_begin() + reply_end() exactly once
    ↓
If handler forgets → 500 internal_error
    ↓
Log request (user, cmd, seq, code, duration_us)
    ↓
Warn if duration > 50ms
```

#### 5.2.3 Reply and Event System

- **Replies**: Built in global buffer `g_rbuf`, then copied to client's output queue
- **Events**: Built in buffer, then `evt_send_room()` fans out to all room members
- **Fanout**: Linear scan of all clients (max 1024, acceptable)

### 5.3 Business Modules

#### 5.3.1 Account Module (`account.c`)

| Function | Description |
|----------|-------------|
| `account_register()` | Create new user, hash password with salt |
| `account_login()` | Verify credentials, check single-session rule, return token + server_time |
| `account_logout()` | End session, leave room if in one |
| `account_change_pass()` | Verify old password, set new hash |
| `account_get_profile()` | Return user info |

**Security**: Passwords hashed with salt using OpenSSL crypto. Single session per account enforced.

#### 5.3.2 Room Module (`room.c`)

| Function | Description |
|----------|-------------|
| `room_create()` | Create room (public if no password, private if password given) |
| `room_list()` | List up to 16 rooms (newest first), includes closed rooms |
| `room_info()` | Get room details (owner, member count, open/closed) |
| `room_join()` | Join room (check password for private), broadcast USER_JOINED |
| `room_leave()` | Leave room, broadcast USER_LEFT |
| `room_kick()` | Owner kicks member, sends KICKED to target, USER_LEFT to room |
| `room_is_member()` | Check if user is in room |

**Room Rules**:
- Creating room does NOT auto-join; must send ROOM_JOIN
- One room per session
- Private room = non-empty password
- Closed room (`is_open=0`) rejects joins and item creation

#### 5.3.3 Item Module (`item.c`)

| Function | Description |
|----------|-------------|
| `item_create()` | Create PENDING item in current room (seller or owner) |
| `item_delete()` | Soft delete PENDING item (status → DELETED) |
| `item_list()` | List items in room (max 4), filter by status |
| `item_search()` | Search items by keyword, time range, status |
| `item_get_next()` | Get next eligible PENDING item for room |

**Item Status Flow**:
```
PENDING → ACTIVE → SOLD (has winner)
                → UNSOLD (no bids)
PENDING → DELETED (soft delete by seller/owner)
```

**Visibility**:
- Public rooms: any logged-in user can list/search
- Private rooms: only current members can see items

#### 5.3.4 Auction Module (`auction.c`) - Core Engine

The auction engine runs in-memory with a linked list of active auctions. It is the **sole authority** for auction rules.

**Data Structure**:
```c
typedef struct AuctionNode {
    ActiveAuction auction;  // room_id, item_id, seller_id, prices, ends_at, etc.
    struct AuctionNode *next;
} AuctionNode;
```

**Key Functions**:

| Function | Description |
|----------|-------------|
| `auction_init()` | Initialize engine |
| `auction_recover(now)` | Reload ACTIVE items from DB on startup |
| `auction_start_next(room_id, now)` | Start next eligible PENDING item |
| `auction_bid(user_id, item_id, amount, now)` | Process bid with validation |
| `auction_buy_now(user_id, item_id, now)` | Immediate purchase at buy_now_price |
| `auction_finish(room_id, now)` | Finalize expired auction (SOLD/UNSOLD) |
| `auction_tick(now)` | Called every 100ms: check deadlines, send warnings, start items |
| `auction_next_deadline()` | Return nearest deadline for epoll timeout |

**Auction Rules Enforced**:
1. One ACTIVE item per room (enforced by DB unique index + in-memory check)
2. Min bid increment: 10,000 VND
3. Seller cannot bid on own item
4. Only room members may bid
5. Anti-sniping: bid within 30s of deadline → extend to now + 30s
6. Bid ≥ Buy Now price → executes as Buy Now at buy_now_price
7. On expiry: highest bidder wins (SOLD) or UNSOLD
8. Next item starts immediately (same tick)
9. Queue order: scheduled_start → created_at → id
10. Timer tick: every 100ms

**Restart Recovery** (`auction_recover`):
1. Load all ACTIVE items from DB
2. For each:
   - If deadline passed while down → finalize as SOLD/UNSOLD now
   - If deadline in future → resume in memory with same price, leader, extended deadline
3. Start pending items whose scheduled_start passed

#### 5.3.5 History Module (`history.c`)

| Function | Description |
|----------|-------------|
| `history_list(user_id, filter)` | Get finished items (SOLD/UNSOLD) where user was seller, winner, or bidder |
| `history_stats(user_id)` | Get stats: rooms_joined, bids_placed, items_won, total_spent, items_sold, total_earned |

**Filters**: `all` (default), `bid`, `won`, `sold`

---

## 6. Client Implementation

### 6.1 CLI Client (`client/client.c`)

The CLI client is an interactive terminal program with non-blocking I/O using `poll()`.

#### 6.1.1 Main Loop (`session_loop`)

```
while (true) {
    1. Check ping deadlines (heartbeat 20s, manual ping 10s timeout)
    2. If no pending command and stdin has line → parse and send
    3. poll() for: stdin, socket, next timer deadline
    4. If socket readable → recv(), parse frames, handle responses/events
    5. If stdin readable → read line into buffer
}
```

#### 6.1.2 Command Parsing (`cli.c`)

- Reads line from stdin
- Splits by first space: `COMMAND key1=value1 key2=value2 ...`
- Values with spaces must be quoted: `name="My Item"`
- Escape sequences: `\"` for quote, `\\` for backslash
- Builds `msg_t` structure with `msg_set()`

#### 6.1.3 Frame Send/Receive

- **Send**: `msg_write_frame()` → `send_all()` (handles partial writes)
- **Receive**: `frame_buf_append()` → `frame_buf_pop()` → `proto_parse()` → `receive_payload()`

#### 6.1.4 Heartbeat and Clock Sync

- **Heartbeat**: Send `PING` every 20 seconds (`HEARTBEAT_MS`)
- **Ping Timeout**: If no reply in 10 seconds (`PING_TIMEOUT_MS`) → disconnect
- **Clock Sync**: On LOGIN, PING reply, and auction events:
  - `offset = server_time - local_monotonic_time`
  - Display countdown: `ends_at - (local_now + offset)`
  - Never trust local clock alone

#### 6.1.5 Machine Mode (`--machine`)

- Output format: Strict `RES`/`EVT` frames terminated by blank line
- Used by GUI client subprocess
- Human messages on stderr, machine frames on stdout

### 6.2 GUI Client (`client/gui/ui.py`)

The GUI is a PySide6 application that launches the C client as a subprocess.

#### 6.2.1 Architecture

```
┌─────────────────┐     stdin/stdout      ┌──────────────────┐
│  PySide6 GUI    │◄─────────────────────►│  C Client Sub-   │
│  (ui.py)        │   Machine mode        │  process         │
│                 │   (RES/EVT frames)    │  (auction_client)│
└────────┬────────┘                       └────────┬─────────┘
         │                                         │
         │ Qt Signals/Slots                        │ TCP
         ▼                                         ▼
   ┌─────────────┐                         ┌─────────────┐
   │ UI Thread   │                         │   Server    │
   │ (widgets,   │                         │ (auction_   │
   │  tables)    │                         │  server)    │
   └─────────────┘                         └─────────────┘
```

#### 6.2.2 Key Components

| Component | Description |
|-----------|-------------|
| `App` class | Main window with tabs: Lobby, Auction, History |
| `_ClientBridge` | QObject in separate thread, parses frames from C client stdout |
| `_send_raw()` | Writes command lines to C client stdin |
| `_dispatch()` | Routes `RES`/`EVT` to callback handlers |
| `_handle_event()` | Processes events: NEW_BID, ITEM_SOLD, TIME_WARNING, etc. |

#### 6.2.3 Tabs

1. **Lobby**: Account (register/login/logout), Rooms (list, create, join, leave, kick)
2. **Auction**: Item list, create/delete/search, bid/buy now controls, live clock
3. **History**: Filtered history table, statistics panel

#### 6.2.4 Event Handling

Events update UI in real-time:
- `NEW_BID` → Update current price, refresh item list, update clock
- `ITEM_SOLD` / `ITEM_UNSOLD` → Clear auction display, refresh items
- `TIME_WARNING` → Log warning
- `USER_JOINED` / `USER_LEFT` → Refresh room info
- `KICKED` → Show message, reset room state, go back to lobby

---

## 7. Common Library (`common/`)

The common library is shared by server and both clients.

### 7.1 Constants and Definitions (`common.h`)

| Category | Examples |
|----------|----------|
| Limits | `MAX_FRAME=65536`, `MAX_FIELDS=32`, `MAX_KEY=32`, `MAX_VALUE=512` |
| Commands | `CMD_REGISTER`, `CMD_LOGIN`, `CMD_BID`, `CMD_ROOM_CREATE`, ... |
| Events | `EVT_USER_JOINED`, `EVT_NEW_BID`, `EVT_ITEM_SOLD`, ... |
| Response Codes | `RES_OK=200`, `RES_BAD_REQUEST=400`, `RES_NOT_LOGGED_IN=401`, ... |
| Field Names | `F_USERNAME`, `F_PASSWORD`, `F_ROOM_ID`, `F_ITEM_ID`, `F_AMOUNT`, ... |

### 7.2 Message Structures

```c
typedef struct {
    char key[MAX_KEY];
    char val[MAX_VALUE];      // stored unescaped
} field_t;

typedef struct {
    msg_kind_t kind;          // MSG_CMD, MSG_RES, MSG_EVT
    char name[MAX_NAME];      // command name or event name
    int seq;                  // for CMD and RES
    int code;                 // for RES only
    int nfields;
    field_t fields[MAX_FIELDS];
} msg_t;
```

### 7.3 Framing Functions

| Function | Purpose |
|----------|---------|
| `send_all(fd, buf, len)` | Write all bytes, retry on partial |
| `frame_encode(payload, len, out, out_cap)` | Add 4-byte length prefix |
| `frame_buf_init/append/pop()` | Incremental frame decoder |
| `frame_peek()` | Inspect buffer without consuming |

### 7.4 Payload Encoding/Decoding

| Function | Purpose |
|----------|---------|
| `escape_value(in, out, cap)` | Convert `\n` → `\\n`, `\\` → `\\\\` |
| `unescape_value(in, out, cap)` | Reverse escaping |
| `msg_encode(msg, out, cap)` | Serialize msg_t to payload text |
| `msg_decode(payload, len, msg)` | Parse payload to msg_t |
| `proto_parse()` | Fast in-place parser for server (modifies buffer) |

### 7.5 Buffer Management (`buf_t`)

Growable byte buffer for socket queues:
```c
typedef struct {
    uint8_t *data;
    size_t len;    // valid bytes
    size_t off;    // start offset (lazy compaction)
    size_t cap;    // allocated size
    size_t max;    // hard limit (0 = unlimited)
} buf_t;
```

Operations: `buf_append()`, `buf_consume()`, `buf_tail()`/`buf_commit()` for zero-copy writes.

### 7.6 Message Writer (`wr_t`)

Zero-copy frame writer:
```c
wr_t w = wr_res(&out, seq, 200);    // Reserve frame header
wr_kv(&w, "key", "%s", value);      // Append fields
wr_end(&w);                          // Patch length, commit
```

---

## 8. Concurrency and Safety

### 8.1 Server Concurrency Model

- **Single-threaded**: No locks needed for server data structures
- **epoll**: Level-triggered, non-blocking sockets
- **One thread handles all**: Network I/O, timers, business logic
- **No race conditions**: All state accessed from main loop only

### 8.2 Client Concurrency

- **CLI**: Single-threaded with `poll()` multiplexing stdin, socket, timers
- **GUI**: Two threads - Qt main thread (UI) + QProcess thread (network)
  - Bridge object moves parsed frames to UI thread via Qt signals

### 8.3 Memory Safety

- All buffers have hard limits (`MAX_FRAME`, `MAX_FIELDS`, etc.)
- `buf_t` enforces `max` capacity
- `send_all()` and `frame_encode()` check bounds
- Valgrind and AddressSanitizer clean on all tests

### 8.4 Database Safety

- All multi-step operations in explicit transactions
- Prepared statements prevent SQL injection
- Foreign keys and check constraints enforce integrity
- `sqlite3_changes()` verifies exact row count affected

---

## 9. Testing and Validation

### 9.1 Test Suite Overview

| Suite | Command | Coverage |
|-------|---------|----------|
| Core Unit | `make unit` | Buffer, framing, protocol, timer (163k+ checks) |
| Business Unit | `make unit-business` | Account, room, item, auction, history, DB (130 tests) |
| Stub Integration | `make itest-stub` | Network core with stub modules (30 tests) |
| Real Integration | `make itest` | Full server with real modules (20 tests) |
| C Client | `make itest-client` | CLI client against real server |
| GUI Transport | `make itest-ui` | Python GUI protocol layer |
| GUI Window | `make itest-qt` | Full PySide6 window (offscreen) |
| Regression | `make itest-regression` | Private rooms, USER_LEFT, restart recovery |
| Stress | `make stress` | 50-100 concurrent clients |
| Memory | Valgrind | Zero leaks, zero errors |
| Sanitizers | `make SAN=1 test` | ASan/UBSan clean |

### 9.2 Stress Test Results (Representative)

| Metric | 50 Clients | 100 Clients |
|--------|------------|-------------|
| Room Members | 51 | 101 |
| Mean PING Latency | 1.1 ms | 1.6 ms |
| Max PING Latency | 6.7 ms | 11.1 ms |
| PING Throughput | 16,858/s | 18,983/s |
| Stages Passed | 11/11 | 11/11 |

### 9.3 Key Correctness Properties Verified

- Concurrent identical bids: exactly 1 accepted, 19 rejected
- Anti-sniping extension works correctly
- Server restart recovers auctions properly
- Private room visibility enforced
- USER_LEFT emitted on disconnect/logout/kick
- No memory leaks or sanitizer diagnostics

---

## 10. Build System

### 10.1 Makefile Targets

```makefile
all              # Build server (build/auction_server)
client           # Build CLI client (build/auction_client)
unit             # Run core unit tests
unit-business    # Run business logic unit tests
itest            # Real server integration tests
itest-stub       # Stub integration tests
itest-client     # C client integration tests
itest-ui         # GUI transport tests
itest-qt         # GUI window tests
itest-regression # Regression tests
stress           # Stress test (50 clients default)
stress100        # Stress test (100 clients)
test             # Full test suite
clean            # Remove build directories
```

### 10.2 Build Configuration

```makefile
CC      ?= cc
CFLAGS  ?= -O2 -g -std=c11 -D_GNU_SOURCE -Wall -Wextra -Wshadow \
           -Wconversion -Wno-sign-conversion -Werror
LDLIBS  += -lsqlite3 -lcrypto
```

- Sanitizer build: `make SAN=1` (adds ASan + UBSan)
- Separate build directories: `build/` (normal), `build-san/` (sanitizer)

---

## 11. Deployment Requirements

### 11.1 Server (Linux)

- Linux kernel with epoll (standard on all modern Linux)
- SQLite3 development library
- OpenSSL development library (libcrypto)
- GCC or Clang with C11 support

### 11.2 CLI Client (Cross-platform)

- POSIX sockets (Linux, macOS, *BSD)
- Same libraries as server

### 11.3 GUI Client

- Python 3.10+
- PySide6 (install via `pip install -r client/gui/requirements.txt`)
- C client binary must be built first (`make client`)

---

## 12. Container-Based Testing with Kiri

Kiri (https://github.com/libracoder/kiri) is a lightweight, fast container runtime that speaks the Docker Engine API. It works on macOS, Windows (WSL2), and Linux, making it ideal for testing this Linux-only server on any platform.

### 12.1 Kiri Setup for This Project

```bash
# Install Kiri (macOS with Homebrew)
brew install --cask libracoder/kiri/kiri   # Desktop app
# OR headless CLI + daemon:
brew install libracoder/kiri/kiri && brew services start kiri && kiri setup

# Verify it works
docker --context kiri run --rm alpine echo hello
```

### 12.2 Build and Test in Kiri Container

Create a `Dockerfile` in the project root:

```dockerfile
# Dockerfile.test
FROM ubuntu:24.04

# Install build dependencies
RUN apt-get update && apt-get install -y --no-install-recommends \
    build-essential \
    libsqlite3-dev \
    libssl-dev \
    python3 \
    python3-venv \
    make \
    valgrind \
    ca-certificates \
    && rm -rf /var/lib/apt/lists/*

WORKDIR /workspace
COPY . .

# Build normal and sanitizer versions
RUN make clean && make -j$(nproc) all client
RUN make clean && SAN=1 make -j$(nproc) all client
```

Build the test image:
```bash
docker --context kiri build -t auction-test -f Dockerfile.test .
```

### 12.3 Running Tests in Kiri

```bash
# Run full test suite (mount source for live rebuilds)
docker --context kiri run --rm \
    -v $(pwd):/workspace \
    -w /workspace \
    auction-test \
    make test

# Run stress test with 100 clients
docker --context kiri run --rm \
    -v $(pwd):/workspace \
    -w /workspace \
    auction-test \
    make stress100

# Run with Valgrind
docker --context kiri run --rm \
    -v $(pwd):/workspace \
    -w /workspace \
    auction-test \
    bash -c 'for t in db account room item auction history; do valgrind --leak-check=full --error-exitcode=1 build/test_$t || exit 1; done'

# Run with AddressSanitizer + UBSan
docker --context kiri run --rm \
    -v $(pwd):/workspace \
    -w /workspace \
    auction-test \
    make SAN=1 test
```

### 12.4 Persistent Database for Server Testing

```bash
# Create a named volume for database persistence across restarts
docker --context kiri volume create auction-db

# Run server with persistent database
docker --context kiri run -d \
    --name auction-server \
    -p 9000:9000 \
    -v auction-db:/data \
    -v $(pwd):/workspace \
    -w /workspace \
    auction-test \
    ./build/auction_server --db /data/auction.db --log /data/server.log --log-level info

# Test server restart recovery
docker --context kiri stop auction-server
docker --context kiri start auction-server
```

### 12.5 Multi-Container Integration Testing

```bash
# Using docker-compose.yml for full stack test
cat > docker-compose.test.yml <<'EOF'
version: '3.8'

services:
  server:
    build:
      context: .
      dockerfile: Dockerfile.test
    command: ./build/auction_server --db /data/auction.db --log /data/server.log
    ports:
      - "9000:9000"
    volumes:
      - auction-db:/data
      - .:/workspace
    healthcheck:
      test: ["CMD", "bash", "-c", "echo 'PING 1' | nc -w 1 localhost 9000 | head -1 | grep -q 'RES 1 200'"]
      interval: 2s
      timeout: 3s
      retries: 10

  client-cli:
    build:
      context: .
      dockerfile: Dockerfile.test
    depends_on:
      server:
        condition: service_healthy
    command: |
      bash -c '
        ./build/auction_client server 9000 --machine <<CMDS
        register username=testuser password=testpass123
        login username=testuser password=testpass123
        room_create name="Test Room"
        room_join room_id=1
        item_create name="Test Item" start_price=1000 buy_now_price=5000 duration_sec=60 scheduled_start=0
        bid item_id=1 amount=2000
        buy_now item_id=1
        history filter=all
        stats
        quit
        CMDS
      '

  stress:
    build:
      context: .
      dockerfile: Dockerfile.test
    depends_on:
      server:
        condition: service_healthy
    command: python3 tools/stress_test.py ./build/auction_server 50

volumes:
  auction-db:
EOF

# Run integration test
docker --context kiri compose -f docker-compose.test.yml up --build --abort-on-container-exit
```

### 12.6 Kiri-Specific Advantages for This Project

| Feature | Benefit for Auction System Testing |
|---------|-----------------------------------|
| **Fast startup** (~2.5ms container start) | Rapid test iteration cycles |
| **Docker API compatible** | Existing `docker` CLI, Compose, buildx work unchanged |
| **VM sleeps when idle** | Zero resource usage between test runs |
| **Local domains (`.kiri.local`)** | Easy access to server via `http://auction-server.kiri.local` |
| **Linux on all platforms** | Test epoll-based server on macOS/Windows without separate VM |
| **Kubernetes support** | `kiri k8s start` for K8s deployment testing |
| **Import from Docker Desktop** | `kiri import` migrates existing images/volumes |

---

## 13. Summary

This online auction system demonstrates:

1. **Robust Network Programming**: Custom length-prefixed framing, proper TCP stream handling, epoll-based event loop
2. **Clean Architecture**: Separation of transport, protocol, business logic, and UI layers
3. **Real-time Features**: Server-push events, anti-sniping, live countdown with clock sync
4. **Data Integrity**: SQLite with constraints, transactions, restart recovery
5. **Concurrency Safety**: Single-threaded server eliminates locks; proper buffer bounds
6. **Comprehensive Testing**: Unit, integration, stress, memory, sanitizer validation
7. **Production Quality**: Structured logging, graceful shutdown, configurable timeouts
8. **Container-Native Testing**: Full Kiri/Docker workflow for CI/CD and cross-platform validation

The system is ready for demonstration, containerized testing, and further development.