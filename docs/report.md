# Online Auction System — Project Summary

**Current status as of December 14, 2026**

**The final demo uses the GUI for all client actions.** The server runs separately. The person who creates a room enters it as the seller. Only that seller can add items. If the seller leaves, buyers can still bid and use Buy Now for up to two minutes. [See how the timer works](#when-the-seller-leaves).

[Server setup](run_guide.md#1-start-the-linux-server) · [GUI demo](run_guide.md#gui) · [Test results](#7-current-testing-status) · [Work log](#10-work-log) · [Decisions and old data](#11-decisions-and-old-data)

**Personal study notes.** The [client and protocol notes](client.pdf) start with a linked table of contents. Use the [reading guide](client.pdf#page=3) or the [figure and table lists](client.pdf#page=2). The [LaTeX source](client.tex) includes all 14 figures from the [diagram collection](client-diagrams/diagrams.pdf). The [GUI wireframes](client.pdf#page=10) show a simpler view of the screens in `client/gui/ui.py`. The team still needs to agree on the points and test the demo on separate computers.

Use B1 English in the project docs. After each task, update the date, features, tests, open issues and work log here. Record failed and skipped checks separately.

---

## 1. Project overview

This is an **Online Auction System** for the Network Programming course. Users connect to one server. They can create rooms, sell items, place bids and see live results.

The project shows how to use TCP to connect many clients, send messages, check connections and handle errors. The server controls the auction and saves the results in a database.

### Technology stack

| Component | Technology |
|---|---|
| Server | C11 |
| Background client process | C11 |
| GUI client | Python, PySide6 |
| Network | TCP/IP |
| Server I/O | Linux `epoll` |
| Client I/O | `poll()` |
| Database | SQLite3 |
| Cryptography | OpenSSL |
| Build system | GNU Make |
| Testing | C and Python |
| Development environment | macOS and Linux through Kiri/Docker |

---

## 2. System architecture

Each connected GUI window has its own C client process. All these processes connect to the same server. See the [client diagram](client.pdf#page=6).

```text
┌─────────────────────┐
│     Python GUI      │
│      PySide6        │
└──────────┬──────────┘
           ↕ Local pipes
           │ QProcess
           │
┌─────────────────────┐       ┌─────────────────────┐
│      C Client       │       │    Other Clients    │
│   Parser and TCP    │       │                     │
└──────────┬──────────┘       └──────────┬──────────┘
           │                             │
           └──────────────┬──────────────┘
                          │ TCP
                          │ Port 9000
                          ▼
              ┌───────────────────────┐
              │      Server Core      │
              │───────────────────────│
              │ Network / epoll       │
              │ Protocol / Dispatch   │
              │ Session / Timer       │
              │ Logging               │
              └───────────┬───────────┘
                          │
              ┌───────────▼───────────┐
              │    Business Logic     │
              │───────────────────────│
              │ Account               │
              │ Room                  │
              │ Item                  │
              │ Auction Engine        │
              │ History / Statistics  │
              └───────────┬───────────┘
                          │
              ┌───────────▼───────────┐
              │    SQLite Database    │
              └───────────────────────┘
```

When the user chooses **Connect** or the GUI connects at startup, Qt uses `QProcess` to start the compiled C client in `--machine` mode. The user only needs the GUI. The C client manages TCP, heartbeats and message sequence numbers. The GUI reads replies and live events from the same process. It keeps incomplete messages until the next read and handles UTF-8 text, quotes, spaces and escaped characters.

The server controls auction prices, deadlines, accepted bids and winners.

---

## 3. Project structure

```text
Network-Programming_Auction-Application/
├── client/
│   ├── client.c
│   └── gui/
│       ├── cli.c
│       ├── machine.py
│       ├── ui.py
│       └── requirements.txt
│
├── common/
│   ├── common.c
│   └── common.h
│
├── server/
│   ├── include/
│   ├── src/
│   ├── sql/
│   │   └── schema.sql
│   └── stub/
│
├── tests/
│   ├── unit/
│   ├── integration/
│   └── test_*.c
│
├── tools/
│   └── stress_test.py
│
├── docs/
│   ├── client.tex
│   ├── client.pdf
│   ├── client-diagrams/
│   ├── report.md
│   ├── run_guide.md
│   └── slide-1.pdf
│
├── Makefile
├── README.md
└── LICENSE
```

### Main components

| File | Responsibility | Status |
|---|---|---|
| [common.c](../common/common.c) | Reads and writes network messages | ✅ Working |
| [client.c](../client/client.c) | TCP connection and client session | ✅ Working |
| [cli.c](../client/gui/cli.c) | Parse commands from the GUI | ✅ Working |
| [ui.py](../client/gui/ui.py) | Graphical interface | ✅ Working |
| [machine.py](../client/gui/machine.py) | GUI commands and C client output | ✅ Working |
| [net.c](../server/src/net.c) | Network and event loop | ✅ Working |
| [dispatch.c](../server/src/dispatch.c) | Command routing | ✅ Working |
| [session.c](../server/src/session.c) | Session management | ✅ Working |
| [timer.c](../server/src/timer.c) | Timer management | ✅ Working |
| [modules.c](../server/src/modules.c) | Connects network commands to auction rules | ✅ Working |
| [account.c](../server/src/account.c) | Authentication and accounts | ✅ Working |
| [room.c](../server/src/room.c) | Auction room management | ✅ Working |
| [item.c](../server/src/item.c) | Item management and search | ✅ Working |
| [auction.c](../server/src/auction.c) | Auction engine | ✅ Working |
| [history.c](../server/src/history.c) | History and statistics | ✅ Working |
| [db.c](../server/src/db.c) | Database operations | ✅ Working |

---

## 4. Implemented features

### 4.1 Account management

- Register accounts.
- Login and logout.
- Change passwords.
- Validate usernames and passwords.
- Generate session tokens.
- Allow only one login per account at a time.
- Automatically close inactive connections.

Account passwords are stored using random salts and SHA-256 hashing.

### 4.2 Room management

- Create public rooms.
- Create password-protected rooms.
- List available rooms.
- View room information.
- Join and leave rooms.
- Remove members as the room owner.
- Tell members when someone joins or leaves.
- Show private items only to room members.

A signed-in user can be in one room at a time. A user outside a room can create a public or private room. The server adds the owner to the room at once. If this fails, it cancels the room creation too.

The owner is the seller in that room. A buyer can leave and create a different room as its seller. Creating a room while already in one returns 409.

The role rules follow [slide 3](slide-1.pdf#page=3) and [slide 16](slide-1.pdf#page=16). The server checks the signed-in user against the owner ID in the database. It ignores any seller ID sent by the client.

#### When the seller leaves

The server starts a **two-minute timer** when the seller leaves, logs out or loses the connection. For a lost connection, the timer starts when the server detects it.

| What happens | Result |
|---|---|
| A buyer joins or bids | The bid rules stay the same. A late bid can extend the item timer. The room timer stays the same. |
| The item ends before the room closes | The highest valid bidder wins. Without a bid, the item stays unsold. |
| A buyer uses Buy Now | That buyer wins at the Buy Now price. The item ends at once. The next item can start when it is ready. |
| The seller rejoins the same room in time | The room timer stops. The current price and bids stay. Logging in alone is not enough. |
| The seller is still away at the deadline | The room closes. The server cancels the active item and all waiting items. They have no winner. Members return to the lobby and stay signed in. |

**Example.** While the seller is away, Ana bids 110,000 VND. Ben uses Buy Now for 500,000 VND. Ben wins for 500,000 VND. Ana's bid still counts in her statistics. If the room closes later, Ben's purchase stays in the sale history.

### 4.3 Item management

- Only the owner who is currently in the room can create auction items. Other members get 403 and the queue stays unchanged.
- Set starting prices.
- Set Buy Now prices.
- Set auction duration.
- Schedule future auctions.
- Delete pending items.
- Search by name, description, time and status.
- View current, upcoming and past items.

### 4.4 Auction engine

Each item goes through these steps while the room is open.

```text
                 ITEM_CREATE
                      │
                      ▼
                  PENDING ──────────► DELETED
                      │
              Scheduled start
                      │
                      ▼
                   ACTIVE
                      │
             ┌────────┴────────┐
             │                 │
        Valid winner       No bidder
        or Buy Now             │
             │                 │
             ▼                 ▼
           SOLD              UNSOLD
             │                 │
             └────────┬────────┘
                      ▼
             Start next item
```

If the room closes, the server marks each unfinished item as `DELETED`. This means it was canceled.

| Rule | Current implementation |
|---|---|
| Active auctions per room | 1 |
| Minimum bid increment | 10,000 VND |
| Seller bidding on own item | Forbidden |
| Bidding outside the room | Forbidden |
| Auction warning | 30 seconds remaining |
| Late bid | Reset the item timer to 30 seconds if less than 30 seconds remain |
| Buy Now | The buyer wins the item at once |
| Auction timer interval | 100 ms |
| Automatic next item | Supported |
| Restart recovery | Supported |

The server saves the bid and the new price together. A valid bid that reaches the Buy Now price also ends the item at that price.

### 4.5 History and statistics

History shows each finished item, its final price and the result. Users can filter by items they took part in, bid on, won or sold.

The statistics show rooms joined, bids placed, items won, money spent, items sold and money earned. Buy Now counts as one accepted bid at the sale price. Accepted bids on canceled items still count as bids. Those items add no wins, sales or money.

### 4.6 Graphical client

| Tab | Available actions |
|---|---|
| Lobby | Register, log in, change password, log out, browse rooms, join, create, leave and remove members |
| Auction | Search and filter items, list or delete queued items as seller, bid or buy as buyer |
| History | Filter completed auctions and view personal statistics |

The window shows the room ID and role. Activity shows live bids, time warnings, winners and unsold items. The GUI does not print raw commands, passwords or login tokens to Activity. A disconnect clears the session and lets the user reconnect and sign in again.

A buyer joining an active auction gets the current price and deadline immediately. The GUI uses the server's time. Buyers see a separate countdown when the seller is away. The default item list puts the active item first. The GUI disables actions that do not apply to the selected item or the user's role.

## 5. Network programming design

### 5.1 How the server handles many clients

The server uses one thread and Linux `epoll`. It waits for sockets that are ready to send or receive data. It also checks the timers.

```text
                 epoll_wait()
                      │
        ┌─────────────┼─────────────┐
        ▼             ▼             ▼
     Accept         Receive       Send
     client          data         data
        │             │             │
        │       Parse message       │
        │             │             │
        │       Execute command     │
        │             │             │
        └─────────────┼─────────────┘
                      ▼
               Process timers
                      │
               Flush responses
                      │
               Clean connections
                      │
                      └──► Repeat
```

The server keeps parts of messages until it can read or send the rest. It checks for lost connections, limits how much data can wait for a slow client and writes a log. When it shuts down normally, it closes the connections.

### 5.2 Network configuration

| Parameter | Value |
|---|---:|
| Default port | 9000 |
| Maximum configured connections | 1,024 |
| Maximum message payload | 65,536 bytes |
| Client heartbeat interval | 20 seconds |
| Client PING timeout | 10 seconds |
| Server inactivity timeout | 45 seconds |
| Default login deadline | 30 seconds |
| Session checking interval | 5 seconds |
| Output buffer threshold | 1 MiB |

The server allows up to 1,024 connections. The stress test used 100 clients at the same time.

### 5.3 Application protocol

The project uses its own message format over TCP.

Each message contains a four-byte length header followed by a text payload.

```text
┌──────────────────────┬──────────────────────────┐
│ 4-byte payload size  │      UTF-8 payload       │
└──────────────────────┴──────────────────────────┘
```

There are three message types.

**Command**

```text
BID 17
item_id=42
amount=150000
```

**Response**

```text
RES 17 200
```

**Server event**

```text
EVT NEW_BID
room_id=1
item_id=42
user_id=2
amount=150000
ends_at=...
server_time=...
```

The number 17 links the reply to the bid above. Events let the server send live updates.

When the seller leaves, `USER_LEFT` includes the room deadline (`closes_at_ms`) and the server time (`server_time_ms`). Buyers who join later get the same deadline. When the room closes, members get `ROOM_CLOSED` with the reason `seller_timeout`.

### 5.4 Supported commands

The system provides **19 network commands**.

| Category | Commands |
|---|---|
| Connection | `PING` |
| Account | `REGISTER`, `LOGIN`, `LOGOUT`, `CHANGE_PASS` |
| Room | `ROOM_CREATE`, `ROOM_LIST`, `ROOM_INFO`, `ROOM_JOIN`, `ROOM_LEAVE`, `ROOM_KICK` |
| Item | `ITEM_CREATE`, `ITEM_DELETE`, `ITEM_LIST`, `ITEM_SEARCH` |
| Auction | `BID`, `BUY_NOW` |
| History | `HISTORY`, `STATS` |

The GUI builds these commands from button clicks and form values. The C client adds a request ID and sends each command in a TCP frame. It also sends its own `PING` to check the connection.

The [protocol reference](client.pdf#page=22) covers all 19 commands, their replies and the [event table](client.pdf#page=24). The [error tables](client.pdf#page=25) cover seven status codes and 37 error messages. The main server sends ten event types. The C client and GUI also handle `SESSION_ENDED`, but the main server does not send it. For an accepted bid below Buy Now, the server queues `NEW_BID` before the reply to the bidder.

---

## 6. Database design

The [SQLite database](../server/sql/schema.sql) has six main tables.

| Table | Purpose |
|---|---|
| `users` | Account information and password hashes |
| `rooms` | Room information, ownership and privacy |
| `items` | Auction items, prices, deadlines and results |
| `bids` | Accepted bid records |
| `room_visits` | Room membership and visit history |
| `room_deadlines` | Time when a room will close if the seller stays away |

SQLite allows only one active auction in each room.

```sql
CREATE UNIQUE INDEX IF NOT EXISTS idx_one_active_item
ON items(room_id)
WHERE status = 'ACTIVE';
```

The server saves both deadlines. Time offline counts toward the two minutes. A restart keeps the original deadline. If both deadlines have passed, an item counts as finished only if it ended before the room deadline.

---

## 7. Current testing status

The December 12 tests ran in a temporary Ubuntu 24.04 ARM64 container with Python 3.12 and PySide6 Essentials 6.12.1. The macOS test used PySide6 6.10.3 and a native C client connected to the Linux server. Both GUI tests ran without a visible screen.

### 7.1 Test results

| Test suite | Result |
|---|---:|
| Buffer unit tests | ✅ 6,654 checks passed |
| Frame unit tests | ✅ 35 checks passed |
| Protocol unit tests | ✅ 92,518 checks passed |
| Timer unit tests | ✅ 44,334 checks passed |
| Account tests | ✅ 15/15 |
| Database tests | ✅ 8/8 |
| Room tests | ✅ 20/20 |
| Item tests | ✅ 27/27 |
| Auction tests | ✅ 29/29 |
| History tests | ✅ 31/31 |
| Server core integration | ✅ 30/30 |
| Real server integration | ✅ 20/20 |
| C client integration | ✅ Passed |
| Regression tests | ✅ 6/6 |
| Stress tests | ✅ 11/11 |
| [GUI transport](../tests/integration/ui_integration_test.py) | ✅ Passed with the compiled C client |
| [Two GUI windows](../tests/integration/qt_gui_test.py) | ✅ Passed on Linux and macOS |
| Full two-minute test | ✅ The buyer received the room closure message after 120.138 seconds |
| Linux `make test` | ✅ Passed, including Qt |
| Linux `make SAN=1 test` | ✅ Passed with AddressSanitizer and UndefinedBehaviorSanitizer |
| macOS `make BUILD=build-macos client unit` | ✅ Passed |

The four core test programs completed **143,541 checks**. All **130 business test cases** passed. The room and item cases now include checks for automatic entry, rollback and owner-only listing. Valgrind was not run in this update.

The two-window test covers login, private-room access, queued item deletion, search, a late join, a rejected bid, a valid bid, deadline extension, Buy Now, expiry without bids, history, statistics, removal, password change, logout and reconnect. It fills in the real forms and supplies the Yes answers for deletion and purchase. Both Linux runs included the Qt test. On machines without PySide6 the Makefile can report a skip.

A separate timed Linux check let a late bid reset the countdown to 30 seconds. Both clients stayed connected through the heartbeat, received the winner and switched to the next queued item. The buyer's statistics recorded the win.

### 7.2 Stress test results

I ran `make stress100` against the real server.

| Metric | Measured result |
|---|---:|
| Concurrent test clients | 100 |
| Total room members including seller | 101 |
| Concurrent bidders | 20 |
| PING requests | 1,000 |
| Failed PING requests | 0 |
| Average PING latency | 0.435 ms |
| Maximum PING latency | 3.334 ms |
| PING throughput | 27,301 requests/s |
| Total test duration | 4.362 seconds |
| Test stages passed | 11/11 |

These results were measured inside a local Linux container. Performance across a real network may differ.

### 7.3 Concurrent bidding

One particularly important test sent 20 identical bids at nearly the same time.

| Result | Count |
|---|---:|
| Accepted bids | 1 |
| Rejected bids | 19 |
| Unexpected responses | 0 |

This confirms that the server handled this concurrent bidding scenario correctly.

### 7.4 Regression tests

All six groups in [regression_test.py](../tests/integration/regression_test.py) passed in the normal and sanitizer runs.

1. A second buyer used Buy Now after the first buyer bid. The test checked the winner, price, next item, seller return and a forced server stop.
2. While the seller was away, bids counted. The room closed at its deadline. The completed sale stayed and unfinished items had no winner.
3. Only the owner could list items in public and private rooms.
4. Private items stayed hidden from users outside the room.
5. Other members received `USER_LEFT` on logout and disconnect.
6. Active auctions continued or ended correctly after a normal server restart.

The normal tests check for 120 seconds on the room timer, then move the deadline in a test database to save time. Both GUI tests checked that the countdown appeared when the seller left and disappeared when the seller returned. The Linux GUI test also checked the return to the lobby when the room closed.

**Full two-minute test.** The first item sold for 110,000 VND while the seller was away. The server accepted a bid of 150,000 VND on the next item at 115 seconds. The buyer received the room closure message at 120.138 seconds. Both bids counted. Only the first item had a winner. The server refused later bids and Buy Now.

**Earlier failed check.** During a break, the test clock counted 115 seconds while the server clock advanced by more than 40 minutes. The room had already closed when the test sent the bid. All six groups passed when the test ran without a break.

---

### 7.5 Client and protocol review on December 14

The macOS client build, core unit tests and GUI decoder checks passed. A local test with a simulated server checked the exact bytes of a command and a split event followed by a reply. The first run closed the server side first, so the client reported a lost connection. The second run let the client finish first and confirmed a clean exit.

For the GUI report, I ran the core tests and GUI decoder checks again. I also checked Connect, a split PING reply, a lost connection, reconnect and Disconnect with an offscreen Qt window, the compiled C client and a simulated server. The first test timed out because it blocked Qt while waiting for data. It passed after I let Qt send the request before reading it.

The PDF check found one missing error message, `missing_room_id`. After the fix, the final check found all 37 reasons and all 14 diagrams in the PDF. The full Linux tests were last run on December 12.

---

## 8. Remaining limits

### 8.1 Demo and deployment

- The GUI tests used offscreen windows. A manual check on the presentation display is still useful for text size and layout.
- TCP traffic is unencrypted. The database stores account and room passwords as salted SHA-256 hashes. Use demo credentials on a trusted network.
- The system records auction results. It does not transfer money.
- The [GUI steps](run_guide.md#gui) cover setup and the demo. The root README still contains only the project title.

### 8.2 Lists and recovery

The server currently limits the number of returned records.

| Operation | Maximum results |
|---|---:|
| Room list | 16 |
| Item list | 4 |
| Item search | 4 |
| Auction history | 20 |

Users cannot open a second page of results yet.

After a forced stop, the server clears old visits when it starts again. If it had already saved a room deadline, it keeps that deadline. If the seller was connected when the server crashed, the server detects the lost visit at restart and starts the two minutes then.

---

## 9. Git repository status

| Property | Current value |
|---|---|
| Working branch | `test` |
| Base commit | `ee94251` from December 8, 2026 |
| Local changes | GUI, server, tests and documentation are uncommitted |
| Tracking reference | Base commit matches the local `origin/test` reference |

### Branch overview

| Branch | Current purpose |
|---|---|
| `main` | Initial repository with README and license |
| `client` | Client development |
| `local/auction-server` | Earlier local server implementation |
| `origin/feature/database` | Database and business logic development |
| `origin/feature/server-core` | Network server development |
| `origin/integration/server` | Integrated server implementation |
| `test` | Combined server, client, common modules, tests and documentation |

These are the locally available Git references. I did not refresh them from GitHub.

**The `test` branch contains the most complete integrated implementation currently available in the workspace.**

---

## 10. Work log

| Date | Work completed | Evidence |
|---|---|---|
| 2026-12-12 | Reviewed the initial version. The GUI stopped at startup and the transport test was missing. | Original C client and server checks passed. The original full test failed. |
| 2026-12-12 | Connected the GUI to the C client, restored the three tabs, added live updates and fixed reconnect handling. | Two-window tests passed on Linux and macOS. |
| 2026-12-12 | Made room creation and owner entry one operation. Restricted item creation to the owner in the room. | Unit and TCP tests covered public and private rooms, duplicate entry, rollback, owner re-entry and rejected listings. |
| 2026-12-12 | Updated the C client help, demo guide, test targets, stress test and regression tests. | Normal and sanitizer suites passed. All 11 stress stages passed. |
| 2026-12-12 | Added a two-minute limit for the seller to return. Kept bidding and Buy Now open. Added room notices and a countdown to the GUI. | All six test groups passed on Linux. The tests covered two buyers, seller return, room closure and restart. |
| 2026-12-12 | Checked the full two minutes and the new countdown on Linux and macOS. | The server accepted a bid at 115 seconds. Both GUI tests passed. |
| 2026-12-12 | Updated the [demo guide](run_guide.md) and this report in B1 English. | Added steps for checking both timers and the Buy Now result. |
| 2026-12-14 | Reviewed the old slides and wrote the [client and protocol design](client.pdf) in B1 English. Added GUI layouts, design diagrams and the full message tables. | The 16-page PDF built successfully. All 14 diagrams were checked. The message names and error reasons match the code. |
| 2026-12-14 | Rewrote the notes as a 28-page design report using the Group 07 document as a guide. Added screen specifications, code and test references, and two appendices. | LaTeX built without warnings. Checked the page links for 49 headings, 14 figures and 27 tables. Checked the message lists against the code. |
| 2026-12-14 | Made the [client notes](client.pdf) personal. Removed the cover and group details. Used the default LaTeX font for the text and diagram labels. Added review questions. | The 27-page PDF starts with the contents. Checked all 90 entries in the contents and lists. Compared the drawings with all three Qt tabs offscreen. |
| 2026-12-14 | Updated the [client report](client.pdf) and architecture diagram to show the GUI as the only user interface for the demo. Explained how Qt starts the C client and reconnects. | Checked the 27-page PDF, 14 diagrams and protocol tables. Tested the GUI connection with a simulated server. |

## 11. Decisions and old data

- **Task allocation.** The [proposed split](client.pdf#page=26) gives the client and protocol role 8.25 of the group's 24 fixed points. It counts the full GUI and stream points and one quarter of shared features. The team needs to confirm the split and agree on advanced features.
- **Seller role.** Keep one seller per room. Any signed-in user outside a room can create one.
- **Seller away.** Keep bids and Buy Now open for up to two minutes. Keep completed sales. Cancel unfinished and waiting items if the seller stays away.
- **Older databases.** In the old version, Alice could create a room and Bob could add a phone there as a buyer. An old database may still list Bob as the seller of that phone. This update leaves old seller names and IDs in place. Only Alice can add new items in her room.

A new demo database has no old listings. No decision is needed for that demo. Before using an old database, check if it has waiting items from buyers and decide whether to keep those items.

## 12. Next checks

1. Test the [GUI demo](run_guide.md#gui) on separate physical computers before the defense. Check the text size and both timers on the presentation display.
2. Add pages to the lists if the demo needs more results.
3. Review the local changes before committing or merging them.
