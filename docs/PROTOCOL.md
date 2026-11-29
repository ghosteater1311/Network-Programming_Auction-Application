# Online Auction System: Application Protocol (v2)

Scope: v1 is the checkpoint 2 subset (sections 6 and 7). v2 is the final version and only **adds** to v1 (sections marked FINAL), so a v1 server still passes the checkpoint 2 tests.
Constants and names used here are the same as in `common/common.h`.

## 1. Transport and framing

- TCP, default server port 9000. **One TCP connection per client.** Clients never talk to each other; the server pushes events to every client in a room.
- Frame = **4-byte big-endian unsigned length L**, then **L bytes of UTF-8 payload**.
- `1 <= L <= 65536` (`MAX_FRAME`). A larger L is a protocol error: the receiver closes the connection.
- A receiver must cope with a frame split across several reads and with several frames in one read.

## 2. Payload format

- First line is the **header**. It is followed by zero or more lines `key=value`. Lines are separated by LF (`\n`).
- Escaping inside values: newline is written `\n` (backslash, n); backslash is written `\\`.
- Limits: key at most 31 chars (`[a-z0-9_]`), value at most 511 chars after unescaping, at most 32 fields, command/event name at most 31 chars.

Example (a bid), shown before framing:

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

- `seq` is a positive integer chosen by the client, increasing. The server copies it into the response.
- Every command gets **exactly one** response. A response goes only to the sender.
- Error responses (code not 200) carry `msg=<reason>`.
- For a successful `BID`, `BUY_NOW`, `ROOM_JOIN` or `ROOM_LEAVE`, the response is sent **before** the events it causes, on the same connection.
- Events can arrive at any time, including while a command is waiting for its response.

## 4. Response codes

| Code | Meaning |
|---|---|
| 200 | OK |
| 400 | Bad request (missing or invalid field, unknown or unimplemented command) |
| 401 | Not logged in, or wrong credentials |
| 403 | Forbidden (not a room member, or seller bidding on own item) |
| 404 | Not found |
| 409 | Conflict (state does not allow it) |
| 500 | Server error |

## 5. Conventions

- Times are **epoch milliseconds** (`server_time`, `ends_at`). Money is an integer number of VND.
- Lists are comma separated (`members=alice,bob`), so usernames must not contain `,`, spaces or newlines. Room and item names must not contain `,` or newlines either (the server answers `400`).
- An empty value (`key=`) is legal. Row-style lists use `count=N` then `<prefix>0` ... `<prefix>N-1`, each row a comma-separated list of sub-fields.
- All commands except `REGISTER`, `LOGIN`, `PING` require a logged-in session, otherwise `401`.
- One session per user (a second `LOGIN` for the same user is `409`). One room per user. A disconnect counts as `ROOM_LEAVE` then `LOGOUT`.

## 6. Commands (checkpoint 2)

| Command | Request fields | Success (200) fields | Errors |
|---|---|---|---|
| `REGISTER` | `username`, `password` | none | 400 missing/invalid field; 409 username taken |
| `LOGIN` | `username`, `password` | `token`, `server_time` | 401 wrong credentials; 409 already logged in |
| `LOGOUT` | none | none | none |
| `PING` | none | `server_time` | none |
| `ROOM_LIST` | none | `count`, then `room0` ... `room<count-1>`, each `id,name,public\|private,num_users` | 401 |
| `ROOM_JOIN` | `room_id` | snapshot: `room_id`, `members`, `item_id`, `item_name`, `seller`, `price`, `buy_now`, `ends_at`, `queue` | 404 unknown room; 409 already in a room |
| `ROOM_LEAVE` | none | none | 409 not in a room |
| `BID` | `item_id`, `amount` | none | 400 invalid amount; 403 not a member or bidder is the seller; 409 item not active; 409 `msg=bid too low` with `min=<value>` |
| `BUY_NOW` | `item_id` | none | same as `BID` except the price check |

**FINAL change to `ROOM_JOIN`:** an optional `password` field is required when the room is private. A wrong or missing password is `403 msg=wrong room password`. Public rooms ignore it.

## 6b. Commands (FINAL additions)

The **snapshot** is the field set returned by `ROOM_JOIN`. When a room has no ACTIVE item, `item_id`, `item_name` and `seller` are empty and `price`, `buy_now`, `ends_at` are `0`.

| Command | Request fields | Success (200) fields | Errors |
|---|---|---|---|
| `ROOM_CREATE` | `name`, `visibility` (`public` or `private`), `password` (required if private) | snapshot of the new room. The creator becomes the owner and its first member | 400 invalid field; 409 already in a room |
| `ROOM_INFO` | `room_id` | `room_id`, `name`, `visibility`, `owner`, `num_users`, `item_id`, `item_name`, `price`, `ends_at`, `queue` | 404 unknown room |
| `ROOM_KICK` | `user` | none | 403 not the room owner; 404 that user is not in your room; 409 cannot kick yourself |
| `ITEM_CREATE` | `name`, `start_price`, `buy_now` (0 = no Buy Now, otherwise at least `start_price` + 10000), `duration` (seconds, 30 to 3600), optional `start_at` (epoch ms) | `item_id` | 400 invalid field; 409 not in a room |
| `ITEM_DELETE` | `item_id` | none | 403 not the seller; 404 unknown item; 409 item is not PENDING |
| `ITEM_LIST` | `scope`: `queue` (PENDING items of your room), `past` (last 50 SOLD or UNSOLD items of your room), `mine` (all your items as seller) | `count`, `item0` ... each an item row | 400 bad scope; 409 `queue` or `past` while not in a room |
| `ITEM_SEARCH` | optional `keyword` (case-insensitive substring of the name), optional `from` and `to` (epoch ms, matched against `start_at`) | `count`, `item0` ... (at most 50) | 400 invalid field |
| `HISTORY` | `kind`: `joined` (you placed at least one bid), `won`, or `sold` | `count`, `entry0` ... each `id,room_id,status,seller,winner,final_price,ended_at,name` | 400 bad kind |
| `STATS` | none | `joined`, `won`, `sold`, `spent`, `earned` | none |
| `CHANGE_PASS` | `old_password`, `new_password` (4 to 64 chars) | none | 401 wrong old password; 400 invalid new password |

**Item row** (used by `ITEM_LIST` and `ITEM_SEARCH`): `id,room_id,status,seller,price,buy_now,start_at,ends_at,name`. `status` is PENDING, ACTIVE, SOLD or UNSOLD. `name` is last. For a PENDING item `ends_at` is 0, and `start_at` is 0 if none was given. `ITEM_SEARCH` covers items of public rooms only, never DELETED ones.
In a `HISTORY` entry `winner` is empty for UNSOLD items and `ended_at` is epoch ms.

## 7. Events (server -> client, checkpoint 2)

| Event | Sent to | Fields | When |
|---|---|---|---|
| `USER_JOINED` | other members | `user` | after a `ROOM_JOIN` |
| `USER_LEFT` | other members | `user` | `ROOM_LEAVE` or disconnect |
| `ITEM_STARTED` | all members | `item_id`, `item_name`, `seller`, `price`, `buy_now`, `ends_at` | next item starts |
| `NEW_BID` | all members **including the bidder** | `item_id`, `user`, `price`, `ends_at` | a valid bid was accepted |
| `TIME_WARNING` | all members | `item_id`, `ends_at` | once per distinct `ends_at`, when 30 s or less remain |
| `ITEM_SOLD` | all members | `item_id`, `winner`, `price` | expiry with a bid, Buy Now, or a bid at or above Buy Now |
| `ITEM_UNSOLD` | all members | `item_id` | expiry with no bid |

## 7b. Events (FINAL additions)

| Event | Sent to | Fields | When |
|---|---|---|---|
| `QUEUE_UPDATED` | all members | `queue` (ids of PENDING items in order, comma separated) | an item was created, deleted or became ACTIVE |
| `KICKED` | the kicked user only | `room_id`, `by` | the owner used `ROOM_KICK` (the others get `USER_LEFT`) |
| `SESSION_ENDED` | the affected client, right before the server closes its connection | `reason`: `idle_timeout` or `server_shutdown` | see section 11 |

## 8. Auction rules (the server is the only authority)

1. One ACTIVE item per room. The current price starts at the item's start price.
2. Only room members can bid. The seller cannot bid on their own item.
3. Minimum bid = current price + 10,000 VND, including the first bid.
4. If `amount >= buy_now` (or the command is `BUY_NOW`) the item is sold immediately. The sale price is `amount` for `BID` and `buy_now` for `BUY_NOW`.
5. Otherwise `price = amount` and the sender becomes the highest bidder. If less than 30,000 ms remain, `ends_at = now + 30,000`.
6. When `ends_at` passes: `ITEM_SOLD` to the highest bidder, or `ITEM_UNSOLD` if nobody bid. The next queued item starts 5 s later (`ITEM_STARTED`).

## 8b. Item rules (FINAL)

1. Lifecycle: PENDING, then ACTIVE, then SOLD or UNSOLD. A PENDING item can also be DELETED.
2. Queue order is by `start_at` (an item without it counts as created-now), then by `item_id`. An item becomes ACTIVE when it is the head of its room's queue, its `start_at` has passed and the room has no ACTIVE item. After an item ends the next one starts 5 s later. In an idle room a newly eligible item starts within 1 s.
3. `buy_now=0` means no Buy Now: `BUY_NOW` answers `409 msg=no buy now` and a bid never triggers an immediate sale.
4. On server restart any ACTIVE item is resolved as if it had expired (SOLD to the highest bidder, otherwise UNSOLD). PENDING items stay queued. Nobody is in any room.

## 9. Clock sync (client side)

Clients show the countdown from `ends_at`, never from their own timer alone. At `LOGIN` (and optionally `PING`) the client computes `offset = server_time - local_now_ms`. Remaining time = `ends_at - (local_now_ms + offset)`.

## 10. Conformance

Checkpoint 2: `smoke_test.py` (two clients: `REGISTER`, `LOGIN`, `ROOM_JOIN`, `BID`) passes against the server.
Final: `conformance_test.py` covers every command and event in sections 6, 6b, 7 and 7b, every error code, event recipients and the ordering rules.

## 11. Liveness (FINAL)

- A client sends `PING` at least every 20 s. The server closes a connection that sent no complete frame for 60 s, after sending `EVT SESSION_ENDED` with `reason=idle_timeout`.
- A client that gets no response to a `PING` within 10 s treats the server as down and must reconnect and `LOGIN` again.
- A malformed or oversized frame makes the server close the connection at once, without a reply.
- On shutdown (SIGINT or SIGTERM) the server sends `SESSION_ENDED` with `reason=server_shutdown` to every client, then closes.
- A disconnect removes the session and the room membership. Accounts, rooms, items and bids persist.
