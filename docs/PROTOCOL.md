# Online Auction System: Application Protocol

This document describes the protocol **as implemented** by `server/src` and `common/`.
It replaces the earlier "v2" design note: where that text and this one disagree, the code is
authoritative. `server/stub/modules_stub.c` implements only a small subset for core tests and is
not described here.

## 1. Transport and framing

- TCP; default server port **9000** (`auction_server --port N`).
- **One TCP connection per client.** Clients never talk to each other; the server pushes events to
  every member of a room.
- Frame = **4-byte big-endian unsigned length L**, then **L bytes of UTF-8 payload**.
- `1 <= L <= 65536` (`MAX_FRAME`). `L = 0` or `L > MAX_FRAME` is a protocol error: the server closes
  the connection immediately, **without a reply** (logged as `empty_frame` / `frame_too_big`).
- A receiver must cope with a frame split across reads and with several frames in one read.
- The server accepts at most **1024** simultaneous connections; a connection accepted while full is
  closed at once.

## 2. Payload format

- The first line is the **header**; it is followed by zero or more `key=value` lines. Lines are
  separated by LF (`\n`). One trailing LF after the last line is tolerated; an empty line inside the
  payload is an error.
- Header limit: 64 bytes (`PROTO_MAX_HEADER`). Header tokens are separated by exactly one space; a
  leading, trailing or double space is invalid.
- Command/event name: 1-31 characters from `[A-Z0-9_]`.
- Field key: 1-31 characters from `[a-z0-9_]`. **Duplicate keys are rejected.**
- Values: UTF-8 only (invalid UTF-8 and NUL bytes are rejected). Inside a value, newline is written
  `\n` and backslash is written `\\`; any other `\x` sequence is an error. An empty value (`key=`) is
  legal.
- At most 32 fields per message on the server side.
- If the header is valid and a sequence number is readable, a malformed rest of the payload gets
  `RES <seq> 400` with `msg=bad_request` and the connection stays open. If no sequence number is
  readable, the connection is closed.
- A client that sends a `RES` or `EVT` line is disconnected.

Example payload of a bid (before framing):

```
BID 17
item_id=42
amount=1510000
```

## 3. Message kinds

| Kind | Header | Direction |
|---|---|---|
| Command | `<NAME> <seq>` | client -> server |
| Response | `RES <seq> <code>` | server -> the client that sent the command |
| Event | `EVT <NAME>` | server -> clients (asynchronous) |

- `seq` is a positive unsigned 32-bit integer chosen by the client; the server copies it into the
  response. The server does **not** check that it increases; the client must keep it unique while a
  response is pending.
- `code` is exactly three digits, `100..599`.
- Every command gets **exactly one** response. Error responses (code != 200) carry `msg=<reason>`.
- Events can arrive at any time. Their position relative to a response is **not uniform**:
  - `ROOM_JOIN`, `ROOM_LEAVE`, `ROOM_KICK`, `ITEM_CREATE`, `ITEM_DELETE`: the response is queued
    first, then the events.
  - `BID`, `BUY_NOW`: the events caused by the command (`NEW_BID`, `ITEM_SOLD`, and a possible
    `ITEM_STARTED`) are queued **before** the response, so the initiating client may see the event
    first. Clients must not assume that the response comes first.
- Unknown command: `400 unknown_command`. Missing login: `401 login_required`. Required room missing:
  `409 not_in_room`. A handler that fails to answer produces `500 internal_error`.

## 4. Response codes

| Code | Meaning |
|---|---|
| 200 | OK |
| 400 | Bad request (missing/invalid field, unknown command, malformed payload) |
| 401 | Not logged in, or wrong credentials |
| 403 | Forbidden (not a member, not the owner/seller, wrong room password, closed room) |
| 404 | Not found |
| 409 | Conflict (state does not allow it) |
| 500 | Server error |

Internal failures return 500 with the module's message: `internal_error` (accounts, rooms,
items), `auction_internal_error` (auction), or the fixed history message (section 6.5).

## 5. Conventions

- **All protocol timestamps are epoch seconds** (UTC): `server_time`, `ends_at`,
  `scheduled_start`, `from`, `to`, `created_at`. Durations are seconds (`duration_sec`).
  Sub-second precision is not used.
- Money is an integer number of VND.
- Identifiers are positive int64 values; booleans are `0`/`1`.
- Lists use `count=N` plus keys of the form `<prefix>_<i>_<field>`, for example
  `count=2`, `room_0_id=1`, `room_1_id=2`. There are no comma-joined lists.
- Item status is one of `PENDING`, `ACTIVE`, `SOLD`, `UNSOLD`, `DELETED`.
- Every command requires a logged-in session **except** `REGISTER`, `LOGIN` and `PING`.
  `ROOM_LEAVE`, `ROOM_KICK`, `ITEM_CREATE`, `BID`, `BUY_NOW` also require a current room.
- One session per account (a second `LOGIN` is refused). One room per session.
- Disconnecting is a room leave plus a logout.
- `LOGIN` returns a `token` (32 hex characters), but later commands do not carry it: authentication
  is tied to the TCP connection.
- Creating a room makes you its owner but **does not join you**; send `ROOM_JOIN` to become a
  member.

## 6. Commands

### 6.1 Accounts

| Command | Request fields | Success (200) fields | Errors (`code msg`) |
|---|---|---|---|
| `REGISTER` | `username` (3-32, `[A-Za-z0-9_]`), `password` (8-128) | `user_id`, `username` | 400 `missing_fields`, 400 `invalid_fields`, 409 `username_exists`, 409 `session_exists` |
| `LOGIN` | `username`, `password` | `user_id`, `username`, `token`, `server_time` | 400 `missing_fields`, 400 `invalid_fields`, 401 `bad_credentials`, 409 `already_logged_in`, 409 `session_exists`, 500 `internal_error` |
| `LOGOUT` | none | none | none |
| `CHANGE_PASS` | `old_password`, `new_password` (8-128) | none | 400 `missing_fields`, 400 `invalid_fields`, 401 `bad_credentials`, 404 `user_not_found` |
| `PING` | none | `server_time` | none |

`PING` works before login as well. `REGISTER` does not log the account in.

### 6.2 Rooms

| Command | Request fields | Success (200) fields | Errors |
|---|---|---|---|
| `ROOM_LIST` | none | `count` (at most 16), then `room_<i>_id`, `room_<i>_name`, `room_<i>_owner_id`, `room_<i>_is_private`, `room_<i>_member_count` | 401 |
| `ROOM_CREATE` | `name` (1-100), optional `description` (<=1024), optional `password` (<=128) | `room_id` | 400 `missing_name`, 400 `invalid_fields`, 401 |
| `ROOM_INFO` | `room_id` | `room_id`, `name`, `description`, `owner_id`, `is_private`, `is_open`, `member_count`, `created_at` | 400 `invalid_room_id`, 404 `room_or_member_not_found` |
| `ROOM_JOIN` | `room_id`, optional `password` | `room_id` | 400 `invalid_room_id`, 403 `room_access_denied`, 404 `room_or_member_not_found`, 409 `already_in_room`, 409 `room_conflict` |
| `ROOM_LEAVE` | none | none | 409 `not_in_room` |
| `ROOM_KICK` | `target_user_id` | none | 400 `invalid_target_user_id`, 400 `invalid_fields` (kicking yourself), 403 `room_access_denied` (not the owner), 404 `room_or_member_not_found`, 409 `not_in_room` |

- `ROOM_CREATE` does not read `visibility`: a room is private **iff** a non-empty `password` was
  given. `is_open` defaults to `1`; no command changes it, but a closed room (`is_open=0`) refuses
  joins (`403 room_access_denied`) and item creation (`409 item_conflict`).
- `ROOM_LIST` includes closed rooms, orders by `created_at DESC, id DESC` and returns at most 16.
  `member_count` counts memberships that have not left.
- `ROOM_JOIN` returns only the id. It also broadcasts `USER_JOINED` (see section 7).
- `ROOM_KICK` sends `KICKED` to the target and `USER_LEFT` to the room; the target's session stays
  open and it can join another room.

### 6.3 Items

| Command | Request fields | Success (200) fields | Errors |
|---|---|---|---|
| `ITEM_CREATE` | `name` (1-100), optional `description` (<=1024), `start_price` (>=0), `buy_now_price` (> `start_price`), `duration_sec` (>0), `scheduled_start` (>=0) | `item_id`, `room_id`, `status=PENDING` | 400 `missing_or_invalid_fields`, 400 `invalid_duration`, 400 `invalid_item_fields`, 403 `item_access_denied`, 404 `item_or_room_not_found`, 409 `item_conflict`, 409 `not_in_room` |
| `ITEM_DELETE` | `item_id` | none | 400 `invalid_item_id`, 403 `item_access_denied`, 404 `item_or_room_not_found`, 409 `item_conflict` |
| `ITEM_LIST` | optional `room_id` (default: your room), optional `status` | `room_id`, `count` (at most 4), then item rows | 400 `invalid_room_id`, 400 `missing_room_id`, 400 `invalid_item_fields`, 403 `item_access_denied`, 404 `item_or_room_not_found` |
| `ITEM_SEARCH` | optional `q`, optional `from`, `to` (epoch seconds), optional `status` | `count` (at most 4), then item rows | 400 `invalid_from_time`, 400 `invalid_to_time`, 400 `invalid_item_fields` |

- `ITEM_CREATE` requires all numeric fields to be present. `buy_now_price` must be **greater than**
  `start_price`; there is no "0 = no Buy Now". Every item therefore has a Buy Now price.
- `scheduled_start = 0` means "eligible immediately". The server starts the item on its own
  (roughly within one timer tick, 100 ms); the seller does not have to stay connected.
- `ITEM_LIST` `status`: `all` (default; everything except `DELETED`), `past` (`SOLD`/`UNSOLD`),
  `current` (`ACTIVE`), `upcoming` (`PENDING`). Public rooms can be listed by any logged-in user.
  A private room's items are only returned to a user currently in that room; otherwise the server
  replies `403 item_access_denied`.
- `ITEM_SEARCH` `status`: empty or `all` (default), `PENDING`, `ACTIVE`, `SOLD`, `UNSOLD`. It matches
  `q` as a case-insensitive substring of the **name or description**, filters `scheduled_start`
  against `from`/`to` (inclusive; `0` means unbounded) and excludes `DELETED`. It searches items in
  public rooms plus the caller's current private room; items in other private rooms are never
  returned.
- `ITEM_DELETE` is allowed for the seller **or the room owner**, and only while the item is
  `PENDING` (soft delete: status becomes `DELETED`).

**Item row** (`ITEM_LIST`, `ITEM_SEARCH`): `item_<i>_id`, `item_<i>_room_id`,
`item_<i>_seller_id`, `item_<i>_name`, `item_<i>_description`, `item_<i>_start_price`,
`item_<i>_current_price`, `item_<i>_buy_now_price`, `item_<i>_duration_sec`,
`item_<i>_scheduled_start`, `item_<i>_status`.

### 6.4 Bidding

| Command | Request fields | Success (200) fields | Errors |
|---|---|---|---|
| `BID` | `item_id`, `amount` | none | 400 `missing_or_invalid_fields`, 403 `auction_access_denied`, 409 `item_not_active_in_room`, 409 `auction_conflict`, 404 `auction_not_found` |
| `BUY_NOW` | `item_id` | none | 400 `invalid_item_id`, 403 `auction_access_denied`, 409 `item_not_active_in_room`, 409 `auction_conflict`, 404 `auction_not_found` |

- The item must be the one currently `ACTIVE` in the caller's room, otherwise
  `409 item_not_active_in_room`.
- The seller cannot bid on or buy their own item (`403 auction_access_denied`), and only room
  members may bid.
- `BID` requires `amount >= current_price + 10000`; bids after `ends_at` are refused. Both cases
  return `409 auction_conflict` (no `min` field is sent).
- A `BID` with `amount >= buy_now_price` is executed as a Buy Now: the item sells at
  **`buy_now_price`**, not at `amount`.

### 6.5 History and statistics

| Command | Request fields | Success (200) fields | Errors |
|---|---|---|---|
| `HISTORY` | optional `filter`: `all` (default), `bid`, `won`, `sold` | `count` (at most 20), then `history_<i>_is_seller`, `history_<i>_is_winner`, `history_<i>_has_bid`, `history_<i>_bid_count`, `history_<i>_highest_bid` | any failure is `400/401/404/500` with `msg=history_list_failed` |
| `STATS` | none | `rooms_joined`, `bids_placed`, `items_won`, `total_spent`, `items_sold`, `total_earned` | any failure is `400/401/404/500` with `msg=history_stats_failed` |

- History covers finished items (`SOLD`/`UNSOLD`) in which the caller was the seller, the winner, or
  an accepted bidder. `bid` = has an accepted bid, `won` = won a sold item, `sold` = sold an item.
  Ordered by `ended_at DESC, id DESC`.
- An entry reports **no item id or name** in this protocol version; it only reports the five fields
  above.

## 7. Events

Auction events all carry the same six fields; fields that do not apply are `0`:

`room_id`, `item_id`, `user_id`, `amount`, `ends_at`, `server_time`

| Event | Sent to | Meaning / field values |
|---|---|---|
| `ITEM_STARTED` | all room members | a `PENDING` item became `ACTIVE`; `user_id`=seller, `amount`=start price, `ends_at`=start + duration |
| `NEW_BID` | all room members **including the bidder** | accepted bid; `user_id`=bidder, `amount`=bid (may be lower than the Buy Now price), `ends_at`=possibly extended deadline |
| `TIME_WARNING` | all room members | 30 s or less remain; sent once per deadline (again after an extension); `user_id`=current leader (0 if none), `amount`=current price |
| `ITEM_SOLD` | all room members | item sold; `user_id`=winner, `amount`=final price, `ends_at`=the deadline (expiry) or the purchase time (Buy Now) |
| `ITEM_UNSOLD` | all room members | expired with no bid; `user_id`=0, `amount`=0 |

Other events:

| Event | Sent to | Fields | When |
|---|---|---|---|
| `USER_JOINED` | all room members, **including the joiner** | `room_id`, `user_id`, `username` | after a successful `ROOM_JOIN` |
| `USER_LEFT` | remaining room members | `room_id`, `user_id`, `username` | `ROOM_LEAVE`, `ROOM_KICK`, `LOGOUT`, disconnect or heartbeat timeout |
| `KICKED` | the kicked client only | `room_id` | after the owner's successful `ROOM_KICK` |
| `QUEUE_UPDATED` | all room members | `room_id`, `item_id`, `action` (`CREATED` or `DELETED`) | after `ITEM_CREATE` / `ITEM_DELETE` |

`SESSION_ENDED` is defined in `common/common.h` and the client handles it, but the server never
sends it. A client must treat connection close as the end of the session.

## 8. Auction rules (the server is the only authority)

1. At most one `ACTIVE` item per room (enforced by a unique partial index).
2. The current price starts at `start_price`; the first bid must be at least
   `start_price + 10000`.
3. Only room members may bid; the seller may not.
4. Each accepted bid must be at least `current_price + 10000`.
5. If `ends_at - now < 30 s`, an accepted bid moves `ends_at` to `now + 30 s` (anti-sniping).
   The 30 s warning is re-armed after such an extension.
6. A `BID` with `amount >= buy_now_price`, or a `BUY_NOW`, sells the item immediately at
   `buy_now_price`.
7. When `ends_at` passes: with a highest bidder the item is `SOLD` at the current price, otherwise
   `UNSOLD`. The next eligible queued item starts immediately (same tick), with no delay.
8. Queue order is `scheduled_start`, then `created_at`, then `id`; an item is eligible when
   `scheduled_start <= now`. Items in closed rooms are not started.
9. Timers are checked every 100 ms.
10. On startup the server reloads `ACTIVE` items from the database. An auction whose persisted
    deadline has already passed is finalized as `SOLD`/`UNSOLD`; a later deadline is resumed with
    its current price, leader and extended deadline.

## 9. Liveness and limits

- A logged-in client that sends no complete frame for **45 s** is disconnected
  (`heartbeat_timeout`).
- A connection that has not logged in within **30 s** is disconnected (`login_deadline`).
- Both rules are checked every **5 s**. The three values can be changed for tests with
  `--heartbeat-timeout-ms`, `--login-deadline-ms`, `--sweep-ms`.
- Recommended client behaviour (used by `client/client.c`): send `PING` every 20 s and treat a
  `PING` unanswered for 10 s as a dead server.
- A client whose unsent output exceeds 1 MiB is disconnected as a slow consumer.
- An empty or oversized frame, a payload with no usable header, or a client-sent `RES`/`EVT`
  disconnects immediately.
- `SIGINT`/`SIGTERM` stop the server: queued output is flushed best-effort, then every connection is
  closed. `SIGHUP` reopens the log file.
- No event is sent when a session ends because of a timeout or shutdown; the peer simply sees EOF.
- Every request is logged with user, command, sequence, code and duration; handlers slower than
  50 ms are logged as warnings.

## 10. Clock sync (client side)

`server_time` and `ends_at` are epoch seconds. On `LOGIN`, `PING` and on every auction event, the
client records `offset = server_time - local_now` and shows the countdown as
`ends_at - (local_now + offset)`. Never trust the local clock alone; show "no active item" when
`ends_at = 0`.

## 11. Server restart

Sessions, room memberships and in-memory auctions are lost; accounts, rooms, items and bids persist.
On startup the server reloads every `ACTIVE` item. If its persisted deadline is still in the future
the auction resumes with the same current price, leader and extended deadline; if the deadline
passed while the server was down, the item is finalized as `SOLD`/`UNSOLD`. Pending items whose
`scheduled_start` has passed then start on the next tick.

## 12. Tests

`make test` (run from the repository root, which is also required at runtime because the schema is
loaded from `server/sql/schema.sql`) runs:

- unit tests: `tests/unit/test_buf.c`, `test_frame.c`, `test_proto.c`, `test_timer.c`;
- business tests: `tests/test_db.c`, `test_account.c`, `test_room.c`, `test_item.c`,
  `test_auction.c`, `test_history.c`;
- server-core integration with the stub: `tests/integration/integration_test.py`;
- real server integration: `tests/integration/real_integration_test.py`;
- C client core against the real server: `tests/integration/client_integration_test.py`;
- PySide6 client transport against the real server: `tests/integration/ui_integration_test.py`;
- PySide6 window against the real server (offscreen; skipped when PySide6 is absent):
  `tests/integration/qt_gui_test.py`.
