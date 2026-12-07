# The auction client: from a typed bid to a live price update

> **Status:** the `demo/` launcher and `mock_server/` described below were removed from the tree.
> Build the client with `make client` (macOS: `make BUILD=build-mac client`) and run
> `./build/auction_client 127.0.0.1 9000`. The walkthrough is kept as an explanation of the client
> internals, but its commands and output examples do not match the current protocol; see
> `docs/PROTOCOL.md`.
>
> **PySide6 GUI:** `client/gui/ui.py` is a graphical client that speaks the same protocol directly.
> Use Python 3.10+ and install the dependency from `client/gui/requirements.txt`, for example:
> `python3 -m venv .venv && .venv/bin/pip install -r client/gui/requirements.txt`, then
> `.venv/bin/python client/gui/ui.py --host 127.0.0.1 --port 9000 --connect`. The network layer is
> `client/gui/proto.py`; `make itest-ui` exercises it headlessly against the real server.

You can use two clients to watch the same auction. One person places a bid. The server checks the price and sends the result to both people. This guide shows how to record that exchange and how the C code makes it work.

## Record a demo in one terminal

The two programs in `demo/` are ready to run on an Apple Silicon Mac. Open a terminal in the project folder. Start your screen recording, then run this command.

```sh
./demo/run-demo
```

The launcher uses Python 3 to start the mock server and two copies of the C client. It types the commands for you. The lines marked `Buyer >` show what the buyer types. The lines marked `Buyer |` and `Seller |` show output from the two clients. The launcher hides the login token to keep the screen easy to read.

| What you see | What you can say in the recording |
|---|---|
| Both users join Room 01. | “We are looking at the same Camera. Its price is 1,500,000 VND.” |
| The buyer offers 1,500,000. The reply shows `409` and `min=1510000`. | “This bid is too low. The server tells me the smallest bid it will accept.” |
| The buyer offers 1,510,000. Both clients show `EVT NEW_BID`. | “My bid was accepted. The seller sees the new price without typing a command.” |
| The buyer uses `BUY_NOW`. Both clients show `EVT ITEM_SOLD`. | “Mira bought the Camera for 5,000,000 VND. Both screens show the same winner.” |

The launcher stops its server and clients at the end. Run it again for a fresh Camera auction. You can also press Ctrl-C to stop early.

## Type the demo yourself

Open three terminals in the project folder. Show the two client windows side by side in your recording. The Camera auction lasts 60 seconds from the moment the server starts, so have the windows ready first.

**Terminal 1 — start the mock server.** Leave this program running.

```sh
./demo/mock-server 9000
```

**Terminal 2 — open the seller’s client.** Run the shell command below. Once you see `Connected`, enter the auction commands in the second box.

```sh
./demo/auction-client
```

```text
LOGIN username=seller1 password=1234
ROOM_JOIN room_id=1
```

**Terminal 3 — open the buyer’s client.** Run `./demo/auction-client` here too. Enter these lines one at a time.

```text
REGISTER username=mira password=demo1234
LOGIN username=mira password=demo1234
ROOM_JOIN room_id=1
BID item_id=42 amount=1500000
BID item_id=42 amount=1510000
time
BUY_NOW item_id=42
```

Pause after the second bid so the viewer can read both screens. The seller can watch the auction but cannot bid on their own Camera. If item 42 has already ended, stop the mock server with Ctrl-C and start it again. A restart clears its test accounts, so register Mira again. Use `quit` in each client when you finish.

The client connects to `127.0.0.1` on port `9000` by default. This address means “this computer.” If port 9000 is busy, start the server with `./demo/mock-server 9100` and open both clients with `./demo/auction-client 127.0.0.1 9100`.

## Follow one bid through the code

Three C files handle different parts of the same bid. You can read them in the order below.

| File | Start with | What happens there |
|---|---|---|
| [client/gui/cli.c](../client/gui/cli.c) | `cli_command()` | Reads the words you typed and puts the command and its fields into a C structure. |
| [client/client.c](../client/client.c) | `submit()` and `send_command()` | Gives the command a number and sends it through the connection. |
| [common/common.c](../common/common.c) | `msg_write_frame()` | Writes the command and its length into one frame. The same file reads messages coming back. |

### 1. Read a line from the keyboard

Suppose Mira types `BID item_id=42 amount=1510000`. The command-line interface, or **CLI**, finds `BID` in its list of commands. It splits each field at the first equals sign. In `amount=1510000`, the key is `amount` and the value is the text `1510000`.

The CLI calls `msg_set()` to put each key and value into a `msg_t`. A **structure** is a group of values kept together in C. Here it holds the kind of message, its name, its number, and its fields. The client checks that it can read the command. The server decides whether the bid is high enough. You can see the structure in [common/common.h](../common/common.h).

Command names can be lowercase or uppercase. Use double quotes when a value has spaces, for example `ITEM_SEARCH q="film camera"`. Type `help` to see all 19 commands. The full server supports searches, history and statistics. The mock server supports the smaller set of commands used in the recording.

### 2. Turn the bid into bytes

Each connection has its own sequence number. Suppose this is Mira’s fifth request. `msg_write_frame()` writes the following text. Each line break takes one byte. There is no extra line break after the amount.

```text
BID 5
item_id=42
amount=1510000
```

This text is the **payload**. It is 31 bytes long. The writer stores its length in the first four bytes of the frame. The four bytes and the payload together are one **frame**.

```text
00 00 00 1F   +   31 bytes of text   =   35 bytes to send
```

The length above is shown in hexadecimal. `1F` means 31. The largest part of the number goes first. This order is called **big-endian**. Both computers use the same order. The length counts bytes, so a letter in a Vietnamese name can take more than one byte.

Inside a value, a real line break is sent as `\n`, and one backslash is sent as `\\`. This lets the receiver tell a line break inside a value from the start of another field. The writer adds these escapes and the parser removes them.

### 3. Send the frame and read the reply

A **socket** is the connection the client uses to talk to the server. `connect_server()` opens it. `send_all()` sends bytes through it. If one call sends only part of the frame, the function continues from the first byte still waiting.

TCP delivers bytes in order. One read can give the client half a frame, one complete frame, or parts of several frames. `read_socket()` uses a **buffer**, an area of memory where bytes can wait. It calls `frame_buf_append()` to add new bytes and `frame_buf_pop()` to take out one complete payload. If only two of the four length bytes have arrived, the result is `FRAME_NEED_MORE`. The client keeps those two bytes for the next read. After a complete frame, it keeps any bytes that belong to the next frame.

Finally, `receive_payload()` uses the shared parser to read the header and fields. A payload can contain 1 to 65,536 bytes. Commands have up to 32 fields. The client also reads longer list replies when the server sends a separate field for each column. The client ends the connection if it receives a broken frame, such as a frame with a length above the limit.

### 4. Understand the two answers on screen

Each event starts with the local time when your client received it. For example,
`[10:35:12.084] EVT NEW_BID` means your client saw the bid at 10:35:12 and 84 milliseconds.
Two clients can show slightly different times for the same bid. The `ends_at` field tells you when the auction ends.

| Message | Who sees it? | What it means |
|---|---|---|
| `RES 5 200` | Mira | The server accepted request 5. The number 5 links the reply to her bid. |
| `EVT NEW_BID` with `user_id=<Mira>` and `amount=1510000` | Everyone in the room, including Mira | The room has a new bid. Both users now know the price. |

A **response** answers one request. An **event** reports a change in the room. Mira gets both because she sent the request and she is also in the room. The seller gets the event. A rejected bid gets an error response such as `409`, with a reason in `msg`. The price stays the same.

## How the client stays ready

**Keyboard and network.** In `session_loop()`, `poll()` waits for keyboard input, socket data, or a timer. When the seller is typing, the same loop can read and display a new bid. The client sends one user command at a time. A room event can arrive while that command is waiting for its response.

**Connection check.** About every 20 seconds the client sends a small `PING`. This is called a **heartbeat**. It has its own request number. A normal heartbeat reply is quiet. If a ping gets no reply within 10 seconds, the client ends that connection. In an interactive terminal, press Enter to reconnect, then log in and join the room again. A new connection starts a new set of request numbers.

**Auction clock.** A successful login or ping gives the client the server’s time. The room or item message gives it `ends_at`, the time the auction will end. Suppose the server says 40 seconds are left. Five seconds later, the client can show about 35 seconds left. It uses a local clock that measures time passed. Type `time` for a fresh reading. The client also prints the time after a new bid. The server makes the final decision about when the sale ends.

## Build the programs again

The supplied binaries run on Apple Silicon macOS. To rebuild them after a code change, run these commands from the project folder. You can use the same commands on Linux to build Linux binaries.

```sh
mkdir -p demo
cc -std=c11 -O2 -Wall -Wextra -Wpedantic -Werror \
  common/common.c client/client.c client/gui/cli.c -o demo/auction-client
cc -std=c11 -O2 -Wall -Wextra -Wpedantic -Werror -pthread \
  mock_server/mock_server.c -o demo/mock-server
```

For all command fields, event names and server rules, see [the protocol](PROTOCOL.md).
