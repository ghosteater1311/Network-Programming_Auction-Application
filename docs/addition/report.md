# Online Auction System

**Project status on December 16, 2026**

For the final demo, I can do everything on the client side from the GUI. The server runs separately. The seller and buyer windows passed the tests on Linux and macOS. We still need to try the demo on separate computers and agree on the points for each member.

[Server setup](run_guide.md#1-start-the-linux-server) · [GUI demo](run_guide.md#gui) · [Test results](#7-current-testing-status) · [Work log](#10-work-log) · [Decisions and old data](#11-decisions-and-old-data)

My part is the client side and the full application protocol. I use the [client notes](client.pdf) to prepare for questions. The [reading guide](client.pdf#page=3) links each question to the right section. I can also go straight to the [figures and tables](client.pdf#page=2). The [LaTeX source](client.tex) uses all 14 figures from the [diagram collection](client-diagrams/diagrams.pdf). The [GUI wireframes](client.pdf#page=10) simplify the screens in `client/gui/ui.py`.

After each task, I update the date, features, test results, open issues and work log here. I keep failed and skipped checks separate and use B1 English in the project docs.

---

## 1. Project overview

We built this auction system for the Network Programming course. When I create a room, I enter it as the seller. Only I can add items in that room. Other users can join as buyers and see the price change as they bid.

All clients connect to one server over TCP. The server checks bids, sets deadlines and saves the results. If the seller leaves, buyers can [keep bidding or use Buy Now for up to two minutes](#when-the-seller-leaves).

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

When I click **Connect**, the GUI starts a C client in the background. Each window gets its own connection to the same server. The [client diagram](client.pdf#page=6) shows both programs and the link to the server.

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

Qt uses `QProcess` to start the compiled C client in `--machine` mode. The GUI can also connect as soon as the window opens. The GUI sends commands through one local pipe and reads replies and events through another.

A single UTF-8 character can arrive in two parts. The GUI waits for the full message before it reads the text. It also handles spaces, quotes and escaped characters.

The C client gives each request a number and sends it over TCP. It checks the connection with regular heartbeats. The server decides which bids count, when the item ends and who wins.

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

### Where to find the code

| File | What it does | Status |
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

## 4. What works now

### 4.1 Accounts and login

I can register, log in, change my password and log out. The server checks the username and password, gives me a session token at login and allows only one login per account at a time. It closes inactive connections.

The server uses a random salt when it calculates the SHA-256 hash of each password. It stores the salt and the hash.

### 4.2 Rooms and roles

After I log in, I can see the list of rooms and check the details before I join. A room can be public or have a password. Only members can see the items in a private room.

I can be in one room at a time. If I am a buyer and want to sell something, I leave the room first and create my own. If I try to create a room while I am still in one, the server returns 409.

The server creates the room and adds me as the seller in one step. If it cannot add me, it cancels the room creation. As the owner, I can remove a member. Everyone in the room gets an update when someone joins or leaves.

These rules follow [slide 3](slide-1.pdf#page=3) and [slide 16](slide-1.pdf#page=16). The server checks my account against the owner ID in the database. It ignores any seller ID the client sends.

#### When the seller leaves

**Bids still count and Buy Now still works for up to two minutes.** The room timer starts when the seller leaves, logs out or the server detects a lost connection. The item has its own timer.

| What happens | Result |
|---|---|
| A buyer joins or bids | The usual bid rules apply. A late bid can give the item more time. The seller still has the same deadline. |
| The item ends before the room closes | The highest valid bidder wins. Without a bid, the item stays unsold. |
| A buyer uses Buy Now | The buyer wins at the Buy Now price. Only that item ends. The next item can start when it is ready. |
| The seller rejoins the same room in time | The room timer stops. The current price and bids stay. Logging in alone leaves the timer running. |
| The seller is still away at the deadline | The room closes. The server cancels the active item and all waiting items. They have no winner. Members return to the lobby and stay signed in. |

If Ana bids 110,000 VND while the seller is away and Ben uses Buy Now for 500,000 VND, Ben wins at 500,000 VND. Ana's bid still counts in her statistics. Ben's purchase stays in History even if the room closes later.

### 4.3 Adding and finding items

Only the seller can add an item, and the seller must be in the room. If another member tries, the server returns 403 and leaves the queue as it is.

The seller sets the starting price, Buy Now price, duration and start time. The seller can schedule an item for later or delete it while it is still waiting.

I can view current, upcoming and past items in rooms I have access to. Search works by name, description, time and status.

### 4.4 How an auction ends

While the room is open, the server takes one item at a time from the queue.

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

If the room closes, the server marks all unfinished items as `DELETED`. These items have no winner.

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

The server saves the bid and the new price together. If a valid bid reaches or passes the Buy Now price, the buyer wins at the Buy Now price.

### 4.5 History and statistics

In History, I can check the result and final price of each finished item. I can see all the items I took part in or filter the list by items I bid on, won or sold.

My statistics show how many rooms I joined, how many bids I placed, what I won or sold and how much I spent or earned. Buy Now counts as one accepted bid at the sale price. If the room closes before an item sells, my accepted bids still count. That item adds no win, sale or money to my totals.

### 4.6 Graphical client

| Tab | Available actions |
|---|---|
| Lobby | Register, log in, change password, log out, browse rooms, join, create, leave and remove members |
| Auction | Search and filter items, list or delete queued items as seller, bid or buy as buyer |
| History | Filter completed auctions and view personal statistics |

I can see my room ID and role in the window. Activity shows bids, time warnings, winners and unsold items. It keeps raw commands, passwords and login tokens out of the log. If I lose the connection, the GUI clears my session. I need to reconnect and log in again.

When I join an auction that has already started, I see the current price and time left. The GUI uses the server time and shows a second clock if the seller leaves. The active item comes first in the default list. The buttons I can use depend on my role and the row I select.

## 5. Network programming design

### 5.1 How the server handles many clients

The Linux server uses one thread. It calls `epoll` to find sockets that are ready to send or receive data. The same thread checks the timers.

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

If a read or write stops partway through a message, the server keeps the rest for the next step. It limits how much data can wait for a slow client, detects lost connections and writes a log. On a normal shutdown, it closes all connections.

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

The server allows up to 1,024 connections. Our stress test used 100 clients at the same time.

### 5.3 Application protocol

TCP keeps the bytes in order. One read can still give us part of a message or several messages at once.

To find the end of a message, we read the first four bytes. They tell us how many bytes of UTF-8 text follow.

```text
┌──────────────────────┬──────────────────────────┐
│ 4-byte payload size  │      UTF-8 payload       │
└──────────────────────┴──────────────────────────┘
```

A bid shows the difference between the three message types. The buyer sends a command. The reply goes to the buyer, and the price update goes to the whole room.

**Command from the buyer**

```text
BID 17
item_id=42
amount=150000
```

**Reply to the buyer**

```text
RES 17 200
```

**Event for everyone in the room**

```text
EVT NEW_BID
room_id=1
item_id=42
user_id=2
amount=150000
ends_at=...
server_time=...
```

The number 17 links the reply to the bid. For an accepted bid below Buy Now, the server queues the price update before the reply. This is why I can see the new price before I get confirmation.

When the seller leaves, `USER_LEFT` gives buyers the room deadline (`closes_at_ms`) and the server time (`server_time_ms`). A buyer who joins later gets the same deadline. If time runs out, members get `ROOM_CLOSED` with the reason `seller_timeout`.

### 5.4 Supported commands

The client and server use 19 commands.

| Category | Commands |
|---|---|
| Connection | `PING` |
| Account | `REGISTER`, `LOGIN`, `LOGOUT`, `CHANGE_PASS` |
| Room | `ROOM_CREATE`, `ROOM_LIST`, `ROOM_INFO`, `ROOM_JOIN`, `ROOM_LEAVE`, `ROOM_KICK` |
| Item | `ITEM_CREATE`, `ITEM_DELETE`, `ITEM_LIST`, `ITEM_SEARCH` |
| Auction | `BID`, `BUY_NOW` |
| History | `HISTORY`, `STATS` |

The GUI turns my clicks and form values into commands. The C client adds the request ID and sends the frame. It also sends its own `PING` to check the connection.

I use the [protocol reference](client.pdf#page=22) to check all 19 commands and their replies. The [event table](client.pdf#page=24) lists the ten events the main server sends, including `NEW_BID`. The C client and GUI can also handle `SESSION_ENDED`, though the main server does not send it. The [error tables](client.pdf#page=25) cover seven status codes and 37 error messages.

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

This SQLite index lets each room have only one active item at a time.

```sql
CREATE UNIQUE INDEX IF NOT EXISTS idx_one_active_item
ON items(room_id)
WHERE status = 'ACTIVE';
```

The server saves both the item deadline and the room deadline. Time offline counts toward the seller's two minutes. Restarting the server keeps the original deadline. If both deadlines have passed, the item counts as finished only if it ended before the room deadline.

---

## 7. Current testing status

On December 12, the Linux tests ran in a temporary Ubuntu 24.04 ARM64 container with Python 3.12 and PySide6 Essentials 6.12.1. On macOS, the GUI used PySide6 6.10.3 and a native C client connected to the Linux server. Both GUI tests ran offscreen.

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

All 143,541 core checks and 130 tests for the auction system's main features passed. The room and item tests included automatic entry, canceling room creation when entry fails and checking that only the owner can add items. We did not run Valgrind.

The GUI test opens one window for the seller and one for the buyer. It fills in the forms and clicks Yes to confirm a purchase or deletion. Both Linux runs included this test. The Makefile can skip it if PySide6 is missing.

- In the Lobby, it checks login, private rooms, joining an auction in progress and removing a member.
- In Auction, it checks search, deleting a waiting item, a rejected bid, a valid bid, extra time, Buy Now and an item ending without bids.
- It also checks History, statistics, changing a password, logout and reconnect.

In a separate Linux test, a late bid reset the item timer to 30 seconds. Both clients stayed connected through the heartbeat checks. They saw who won and moved to the next item. The win also appeared in the buyer's statistics.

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

These numbers come from a local Linux container. The delay may be different when we use separate computers.

### 7.3 Concurrent bidding

In this test, 20 buyers sent the same bid at nearly the same time.

| Result | Count |
|---|---:|
| Accepted bids | 1 |
| Rejected bids | 19 |
| Unexpected responses | 0 |

Once the first bid raised the price, the other 19 bids were too low.

### 7.4 Regression tests

All six groups in [regression_test.py](../tests/integration/regression_test.py) passed in the normal and sanitizer runs.

1. A second buyer used Buy Now after the first buyer bid. The test checked the winner, price, next item, seller return and a forced server stop.
2. While the seller was away, bids counted. The room closed at its deadline. The completed sale stayed and unfinished items had no winner.
3. Only the owner could list items in public and private rooms.
4. Private items stayed hidden from users outside the room.
5. Other members received `USER_LEFT` on logout and disconnect.
6. Active auctions continued or ended correctly after a normal server restart.

The normal tests first check that the room timer starts at 120 seconds. They then move the deadline closer in the test database to save time. Both GUI tests checked that the timer appeared when the seller left and disappeared when the seller returned. On Linux, the test also checked that the window went back to the Lobby when the room closed.

**Full two-minute test.** While the seller was away, the first item sold for 110,000 VND. At 115 seconds, the server accepted a bid of 150,000 VND on the next item. The buyer got the room closure message after 120.138 seconds. Both bids counted. Only the first item had a winner. The server refused new bids and Buy Now after the room closed.

**Earlier failed check.** During a break, the test clock counted 115 seconds while the server clock moved ahead by more than 40 minutes. By the time the test sent the bid, the room had closed. All six groups passed when the test ran without a break.

### 7.5 Client and protocol review on December 14

The macOS client built successfully. The core tests and GUI decoder checks passed. I used a simulated server to check the exact bytes of a command and send an event in parts before a reply. When the server closed first, the client reported a lost connection. When the client finished first, it closed normally.

I ran the core tests and GUI decoder checks again with the updated notes. I used an offscreen Qt window, the compiled C client and a simulated server to check Connect, a split PING reply, a lost connection, reconnect and Disconnect. The first test timed out because it blocked Qt. It passed once the test gave Qt time to send the request.

The first PDF check found a missing error message, `missing_room_id`. After the fix, I found all 37 reasons and 14 diagrams in the PDF. The last full Linux test run was on December 12.

---

## 8. Remaining limits

### 8.1 Demo and deployment

- The GUI tests ran offscreen. I still need to check the layout and text size on the presentation display.
- TCP traffic has no encryption. The database stores account and room passwords as salted SHA-256 hashes. Use demo accounts on a trusted network.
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

After a forced stop, the server clears old visits when it restarts. If it saved a room deadline before the stop, it keeps that deadline. If the seller was still connected when the server stopped, the two minutes start when the server restarts and detects the lost visit.

---

## 9. Git repository status

| Property | Current value |
|---|---|
| Working branch | `test` |
| Latest local commit | `96e5ee2` on December 14, 2026, after `ee94251` on December 8, 2026 |
| Local changes | The December 14 commit includes the GUI, server, tests and project report. The December 16 wording changes are local. |
| Tracking reference | The local `origin/test` points to the same commit as `test`. |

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

I use the `test` branch for the demo. It has the client, server and tests together. I checked the local references without fetching updates from GitHub.

Git tracks this report. The current ignore rule leaves the client notes, PDF and diagrams on my computer.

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
| 2026-12-16 | Rewrote my client notes and this report in B1 English. Updated the Git status and made the open decisions easier to find. | Rebuilt the [27-page PDF](client.pdf). Checked its links, 14 diagrams, 27 tables and protocol details. No application code changed. |

## 11. Decisions and old data

- **Points to confirm.** My [proposed share](client.pdf#page=26) is 8.25 of the group's 24 fixed points. I count 3 for the GUI, 1 for stream handling and 4.25 for my part of the shared features. We still need to agree on the split and the points for advanced features.
- **Who can sell.** Any signed-in user outside a room can create one. The creator is the only seller in that room.
- **If the seller leaves.** Buyers have up to two minutes to keep bidding or use Buy Now. If the seller stays away, the server keeps completed sales and cancels all unfinished items.
- **Old data.** In the old version, Alice could create a room and Bob could add a phone as a buyer. An old database may still show Bob as the seller of that phone. The update keeps those names and IDs. Only Alice can add new items in her room.

For a new demo database, there are no old listings to review. If we reuse an old database, we need to check for items that buyers added and decide whether to keep them.

## 12. Next checks

1. Run the [GUI demo](run_guide.md#gui) on separate computers before the defense. Check that the text and both timers are easy to read on the presentation display.
2. If the demo needs more results, add a way to open the next page.
3. Review the local changes before committing or merging them.
