# Online Auction System - Summary

## 1. Project Overview

This is an **online auction system** built with network programming. It lets people bid on items in real time over a network. The system has three main parts:

- **Server** - Handles everything: user accounts, rooms, items, bidding, and timers
- **CLI Client** - A command-line tool written in C for typing bids and commands
- **GUI Client** - A graphical program written in Python with PySide6 for a visual interface

## 2. System Architecture

```
┌─────────────────────────────────────────────────────────────────┐
│                    ONLINE AUCTION SYSTEM                        │
├─────────────────────────────────────────────────────────────────┤
│                                                                 │
│   ┌──────────────┐     TCP (Port 9000)     ┌──────────────────┐ │
│   │  C CLI      │◄──────────────────────►│                  │ │
│   │  Client      │                         │   SERVER       │ │
│   │  (auction_   │                         │ (auction_      │ │
│   │   client)    │                         │   server)      │ │
│   └──────────────┘                         │                  │ │
│                                            │   ┌────────────┐ │ │
│   ┌──────────────┐                         │   │  Network   │ │ │
│   │ Python GUI   │◄──────────────────────►│   │  Core      │ │ │
│   │ (ui.py)      │   Length-prefixed       │  │ (epoll,   │ │ │
│   └──────────────┘   framing protocol     │  │  framing,  │ │ │
│                                             │  │  dispatch) │ │ │
│                                             │  └──────┬─────┘ │ │
│                                             │         │        │ │
│                                             │  ┌──────▼─────┐ │ │
│                                             │  │  Business  │ │ │
│                                             │  │  Modules   │ │ │
│                                             │  │ (account,  │ │ │
│                                             │  │  room,     │ │ │
│                                             │  │  item,     │ │ │
│                                             │  │  auction,  │ │ │
│                                             │  │  history)  │ │ │
│                                             │  └──────┬─────┘ │ │
│                                             │         │        │ │
│                                             │  ┌──────▼─────┐ │ │
│                                             │  │  Database  │ │ │
│                                             │  │  (SQLite)  │ │ │
│                                             │  └────────────┘ │ │
│                                             │                  │ │
│                                             └──────────────────┘ │
│                                                                 │
└─────────────────────────────────────────────────────────────────┘
```

## 3. Technology Stack

| Layer | Technology | Details |
|-------|------------|---------|
| **OS** | Linux | Server uses `epoll` (Linux-only). macOS/Windows use Kiri container. |
| **Language** | C | Server, CLI client. Used for high performance, direct socket control. |
| **GUI** | Python + PySide6 | GUI client. Provides visual windows, tables, real-time updates. |
| **Protocol** | Custom TCP protocol | Length-prefixed framing (4-byte header + payload). Human-readable `key=value` text. |
| **Database** | SQLite | Embedded database. Stores users, rooms, items, bids. ACID transactions. |
| **Build System** | Make | Compiles C code, runs tests, creates binaries. |
| **Container** | Kiri | Lightweight Docker-compatible container runtime. Runs Linux server on macOS/Windows. |

### Protocol Details
- **Transport**: TCP, one connection per client, default port **9000**
- **Framing**: 4-byte big-endian length + payload (max 65,536 bytes)
- **Payload**: Header line + `key=value` lines
- **Messages**:
  - **Command**: Client → Server (e.g., `BID 17 item_id=42 amount=1510000`)
  - **Response**: Server → Client (e.g., `RES 17 200`)
  - **Event**: Server → Clients (e.g., `EVT NEW_BID`)

## 4. Design Highlights

### 4.1 Clean Separation of Concerns
- **Transport**: TCP framing (common library)
- **Business Logic**: Auction rules, room management, accounts (server modules)
- **Data**: SQLite database with transactions
- **UI**: Python PySide6 GUI or C CLI

### 4.2 Key Design Decisions
- **Single-threaded server**: Uses `epoll` for I/O multiplexing. No locks needed, simpler code.
- **Length-prefixed framing**: Solves TCP "byte stream" problem where messages can split across reads.
- **Session tied to TCP connection**: No tokens in later commands. Authentication = the connection itself.
- **Clock sync**: Client tracks `offset = server_time - local_time` for accurate countdown display.
- **Anti-sniping**: Bids within 30 seconds of deadline extend deadline to `now + 30s`.
- **One active item per room**: Enforced by unique partial index in SQLite + in-memory check.

### 4.3 Concurrency & Safety
- **Server**: Single-threaded → no race conditions, no lock complexity.
- **Clients**: CLI uses `poll()`, GUI uses Qt signals/slots.
- **Database**: All multi-step operations in explicit transactions. Foreign keys and check constraints.
- **Buffers**: Hard limits (`MAX_FRAME`, `MAX_FIELDS`) prevent memory issues.

## 5. Implementation Summary

### 5.1 Server (`server/src/`)
| Module | Files | Key Functions |
|--------|-------|--------------|
| **Core** | `main.c`, `net.c`, `dispatch.c` | Epoll loop, connection handling, message routing |
| **Account** | `account.c` | Register, login, logout, password change. Single session per account. |
| **Room** | `room.c` | Create, list, join, leave, kick. Public vs private rooms. |
| **Item** | `item.c` | Create, list, search, delete items. Visibility rules for private rooms. |
| **Auction** | `auction.c` | Core engine: bidding, buy-now, anti-sniping, timed expiration, restart recovery. |
| **History** | `history.c` | Bid history, statistics (rooms joined, bids placed, items won, total spent/earned). |
| **Database** | `db.c` | SQLite wrapper, transactions, prepared statements. |

### 5.2 Client (`client/`)
| Client | Technology | Key Features |
|--------|------------|--------------|
| **CLI** | C (`client/client.c`) | Interactive terminal, `poll()` for stdin/socket/timers, heartbeat every 20s, `--machine` mode for GUI |
| **GUI** | Python (`client/gui/ui.py`) | PySide6 widgets, tabs (Lobby/Auction/History), launches C client as subprocess, machine-readable frames |

### 5.3 Common Library (`common/`)
Shared by server and both clients:
- **Framing**: `frame_encode`, `frame_buf_*` functions
- **Message structures**: `msg_t`, `field_t` structs
- **Encoding/decoding**: `escape_value`, `unescape_value` (\n → \\n, \\ → \\\)
- **Buffers**: `buf_t` growable byte buffer
- **Writer**: `wr_t` zero-copy frame writer

### 5.4 Database Schema (`server/sql/schema.sql`)
- **users**: id, username (unique), password hash, salt, created_at
- **rooms**: id, name, description, owner_id, is_open, created_at
- **items**: id, room_id, seller_id, name, description, start_price, buy_now_price, duration_sec, scheduled_start, status, current_price, winner_id, ended_at, final_price. **Unique partial index**: only one ACTIVE item per room.
- **bids**: id, item_id, user_id, amount, created_at, accepted
- **room_visits**: id, room_id, user_id, joined_at, left_at

## 6. Testing

| Test Suite | Coverage |
|------------|----------|
| **Core unit** | Buffer (6,654 checks), Frame (35), Protocol (92,518), Timer (44,334). All 0 failed. |
| **Business unit** | Account (15), Auction (29), Database (8), History (31), Item (27), Room (20). All passed. |
| **Integration** | Real server (20/20), Stub (30/30), C client, GUI transport, Regression (3/3). |
| **Stress** | 50-100 concurrent clients, 11 stages, all passed. |
| **Memory** | Valgrind: zero leaks, zero errors. |
| **Sanitizers** | ASan/UBSan: all test suites passed. |

## 7. How to Run

### Linux Native
```bash
make clean && make all client    # Build
./build/auction_server            # Start server
./build/auction_client 127.0.0.1 9000  # Start CLI client
```

### macOS/Windows (with Kiri)
```bash
# Install Kiri
brew install libracoder/kiri/kiri     # macOS
# OR download from https://runkiri.com/

# Build in container
docker --context kiri build -t auction-test -f Dockerfile.test .

# Start server
docker --context kiri run -d --name server -p 9000:9000 auction-test \
    ./build/auction_server --db /data/auction.db

# Run CLI client
docker --context kiri run --rm -it auction-test \
    ./build/auction_client host.kiri.internal 9000

# Run tests
docker --context kiri run --rm auction-test make test
```

## 8. Key Features

1. **Real-time bidding**: Server pushes `NEW_BID` events to all room members instantly.
2. **Anti-sniping**: Automatic 30-second deadline extension.
3. **Buy Now**: Bid at or above Buy Now price sells immediately at that price.
4. **Private rooms**: Password-protected, items hidden from non-members.
5. **Clock sync**: Client displays accurate countdown using server time offset.
6. **Restart recovery**: Server reloads ACTIVE items from SQLite on startup.
7. **One active item per room**: Strict enforcement.
8. **Comprehensive testing**: 163k+ unit checks, 130 business tests, 20/20 integration, stress with 100 clients.

## 9. Build Targets (`make`)

| Target | Purpose |
|--------|---------|
| `make` | Build server binary |
| `make client` | Build CLI client |
| `make unit` | Core unit tests (buffer, frame, proto, timer) |
| `make unit-business` | Business logic tests (account, room, item, auction, history, db) |
| `make test` | Full test suite |
| `make stress` | Stress test (50 clients) |
| `make stress100` | Stress test (100 clients) |
| `make itest` | Real server integration tests |
| `make SAN=1 test` | Run with AddressSanitizer + UBSan |

---

*This summary provides a clear, high-level overview of the online auction system's structure, technologies, design principles, and implementation details.*