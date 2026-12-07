# Note in Client Design

## Theory

On the OS, when we open a file, the OS kernel gives a integer to program called File Descriptor (FD) refer to it. A **socket** is act same things, except instead pointing to data, the integer points to a network communication endpoint managed by the OS kernel. Inside the kernel, the socket has memory buffers for incomming bytes and outgoing bytes.

On the auction application, we choose TCP because, it provides reliable, ordered, connection-oriented channel.

* **Reliable:** If a packet drops on the Wi-Fi, TCP automatically detects it and retransmits it. You cannot afford to silently lose someone’s winning bid.
* **Ordered:** Bytes arrive in the exact order they were sent.
* **Connection-oriented:** Both sides establish a dedicated session before exchanging data, making it easy for the server to track **who** is currently logged in and bidding.

### TCP Trap: It is a Byte Stream, Not a Message Stream

Beginners often assume that if the client sends **"BID 500"** in one call, the server will receive **"BID 500"** in one call. This is false.

TCP treats data like water flowing through a pipe—it has no concept of "messages" or "packets" at the application level.

* **If the server sends **"BID 100"** followed quickly by **"BID 200"**, your client might read **"BID 100BID 200"** all at once (coalescing).**
* **Or, if the network is congested, a single **"BID 100"** might arrive as **"BID "** in one read and **"100"** in the next read (fragmentation).**

**How you solve this:** You must design **Application-Level Framing** (rules for where one message ends and the next begins). Two common strategies in C are:

* **Delimiter-based:** Every message ends with a special character, like a newline (**\n**). You keep reading bytes into a buffer until you see that character.
* **Length-prefixed:** Every message starts with a fixed-size header (e.g., 4 bytes) telling the receiver exactly how many bytes to expect next.

### Byte Ordering (Endianness)

### Design Challenge

Imagine User A is staring at the terminal, slowly typing a bid. Meanwhile, User B places a higher bid, and the server broadcasts "NEW HIGHEST BID: $500" to everyone.
If User A's client is currently stuck waiting on fgets or scanf (blocking on keyboard input), the client program is frozen. It cannot run recv to hear the server's update until User A finishes typing and hits Enter! Conversely, if the client is blocked on recv waiting for broadcasts, User A can't type anything.

Multithreading (pthreads):

- One thread does nothing except block on keyboard input and call send.
- A second thread does nothing except block on recv and print incoming auction updates to the screen.
- Trade-off: It works across platforms, but you must be careful about clean shutdowns and console output collisions (e.g., a server broadcast printing in the middle of a line the user is actively typing).

## Coding

### common.h

#### 1. The Vocabulary (Constants & Codes)

* **Limits:** Payloads are capped at **64 KiB** (`MAX_FRAME = 65536`), with up to **32 key-value fields** (`MAX_FIELDS`) per message. Remember that `MAX_KEY` (32), `MAX_NAME` (32), and `MAX_VALUE` (512) are array sizes—meaning maximum string lengths are **1 byte shorter** to leave room for the null terminator (`'\0'`).
* **Commands (`CMD_*`):** Actions your client sends to the server (`REGISTER`, `LOGIN`, `LOGOUT`, `PING`, `ROOM_LIST`, `ROOM_JOIN`, `ROOM_LEAVE`, `BID`, `BUY_NOW`).
* **Events (`EVT_*`):** Unsolicited real-time broadcasts the server pushes to clients in a room (`USER_JOINED`, `USER_LEFT`, `ITEM_STARTED`, `NEW_BID`, `TIME_WARNING`, `ITEM_SOLD`, `ITEM_UNSOLD`).
* **Response Codes (`RES_*`):** HTTP-style status codes (`200` OK, `400` Bad Request, `401` Not Logged In, `403` Forbidden, `404` Not Found, `409` Conflict—e.g., someone outbid you before your bid arrived—and `500` Server Error).
* **Field Names (`F_*`):** Standardized keys for the payload (e.g., `F_TOKEN`, `F_SERVER_TIME`, `F_ENDS_AT`, `F_MSG`).

#### 2. The Unified Message Struct (`msg_t` and `field_t`)

Every message in your app—whether sent or received—is represented in memory as a `msg_t` containing:

* `kind`: One of three types:
  * `MSG_CMD` (Client $\rightarrow$ Server): Has a `name` (`CMD_*`), a `seq` number, and `fields`.
  * `MSG_RES` (Server $\rightarrow$ Client): Reply to a command. Has `seq` (matching the command), `code` (`RES_*`), and `fields` (e.g., `F_MSG` explaining a `409` error). `name` is unused.
  * `MSG_EVT` (Server $\rightarrow$ Client): Real-time broadcast. Has `name` (`EVT_*`) and `fields`. `seq` and `code` are not used.
* **Why `seq` exists:** Because TCP can deliver a server `MSG_EVT` (like `NEW_BID`) right between the moment you send `CMD_BID` and the moment the server sends back your `MSG_RES`. The `seq` integer lets your client match every `MSG_RES` to the exact command that triggered it.

#### 3. Layer 1 — TCP Framing (`send_all`, `frame_encode`, `frame_buf_*`)

Remember that TCP is a raw byte stream, not a message stream. `common.h` solves this using **Length-Prefixed Framing**:

$$
\text{Frame} = [\text{4-byte big-endian unsigned length}] + [\text{exact payload bytes}]
$$

* **`send_all`:** Wraps `send()` in a loop to guarantee all bytes go out even if the OS kernel only accepts a partial chunk on the first try.
* **`frame_encode`:** Takes a serialized payload, checks size limits, writes the 4-byte big-endian length prefix, and copies the payload right after it.
* **`frame_buf_t` (`frame_buf_init`, `frame_buf_append`, `frame_buf_pop`):** An accumulator buffer (`MAX_FRAME + 4` bytes) for receiving. Every time `recv()` hands you raw TCP bytes, you append them into `frame_buf_t`, then call `frame_buf_pop()` in a loop to extract complete frames one by one until it returns `FRAME_NEED_MORE`.

#### 4. Layer 2 — Text Payload Serialization (`msg_encode`, `msg_decode`, `escape_value`, `unescape_value`)

Inside each frame is a plain-text payload formatted as:

1. One **header line**
2. Followed by `key=value` lines (one per field in `fields[]`)

Because newlines separate fields, `escape_value` turns literal newlines inside a value into `\n` (two characters: backslash + `n`) and literal backslashes into `\\`. Inside `msg_t`, `field_t.val` is always stored *unescaped* so your GUI/client logic doesn't have to worry about escaping.

### common.c
