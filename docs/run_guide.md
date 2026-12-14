# Online Auction System — Run guide

Run commands from the project root. Use the updated server and client together. For the example below, start with a new database and two different accounts.

## 1. Start the Linux server

On macOS with the existing Kiri setup, start Kiri and the project container if they are stopped. The container must have the project mounted and port 9000 forwarded.

```sh
kiri start
docker --context kiri start auction-workspace
docker --context kiri exec -it auction-workspace bash
```

In the Linux shell, build and start the server. The longer login deadline gives you three minutes to sign in during the demo.

```sh
make BUILD=build-linux all
demo_dir=$(mktemp -d)
./build-linux/auction_server --port 9000 --db "$demo_dir/auction.db" --login-deadline-ms 180000
```

## 2. Start two clients

Choose either the GUI or the terminal for each client. Both use the same C program. On macOS, build it once outside the container.

```sh
make BUILD=build-macos client
```

### GUI

Install PySide6 once in a Python virtual environment. Reuse the existing environment if it is available.

```sh
python3 -m venv .venv
.venv/bin/python -m pip install -r client/gui/requirements.txt
```

Run this command in each of two macOS terminals.

```sh
.venv/bin/python client/gui/ui.py --client build-macos/auction_client --host 127.0.0.1 --port 9000 --connect
```

On Linux, run `make client` and use `.venv/bin/python client/gui/ui.py --connect`. The default client path is `build/auction_client`.

1. Register and log in with a different account in each window.
2. In the seller window, choose **Create room**. Enter a name and an optional password. The server joins the seller automatically.
3. In the buyer window, choose **Refresh**, select the room and choose **Join selected**. Enter the room password if needed.
4. The seller chooses **New item**. Set the start price to 100000, Buy Now to 500000, duration to 60 and start time to 0. The buyer cannot create items.
5. The buyer selects the active item, enters 150000 and chooses **Bid**. Both windows should show the new price. Try 120000 and check the rejection in Activity.
6. Wait for the result or choose **Buy Now**. Check **History** and the statistics in both windows.

To create a different room, use **Leave room** in the Lobby first. Each room has its own seller. Only the seller can add items to that room.

### Try the two-minute rule

1. Start a new auction. Give it 180 seconds and set Buy Now to 500000. Add a second item to the queue.
2. In the seller window, choose **Leave room**. The buyer should see a separate two-minute timer. Buyers can still join and bid.
3. Bid 110000. For a test with two buyers, join from a third window with another account. Choose **Buy Now** in that window and confirm the price.
4. The second buyer wins for 500,000 VND. The first buyer's bid still counts in their statistics. Only the first item ends. The next item can start.
5. Rejoin the same room as the seller before the two minutes end. The room timer should disappear. Signing in alone does not stop the timer.
6. To test room closure, start an item with more than two minutes left, then leave again as the seller. Place a bid and wait two minutes. The room closes. The active item and all waiting items have no winner. The earlier sale stays in **History**.

A late bid can give an item more time. It cannot give the seller more time to return.

### Terminal

Run one client per terminal.

```sh
./build-macos/auction_client 127.0.0.1 9000
```

The seller creates the room. The server returns the room ID and joins the owner automatically.

```text
REGISTER username=demoseller password=DemoSeller123
LOGIN username=demoseller password=DemoSeller123
ROOM_CREATE name=CheckpointDemo
```

The buyer joins the room. Replace the example IDs if the server returns different values.

```text
REGISTER username=demobuyer password=DemoBuyer123
LOGIN username=demobuyer password=DemoBuyer123
ROOM_JOIN room_id=1
```

The seller lists an item.

```text
ITEM_CREATE name="Demo Camera" start_price=100000 buy_now_price=500000 duration_sec=60
```

After `EVT ITEM_STARTED`, the buyer tries a valid bid and a lower bid.

```text
BID item_id=1 amount=150000
BID item_id=1 amount=120000
ITEM_LIST room_id=1 status=current
```

The lower bid returns 409. After `EVT ITEM_SOLD`, the buyer can check the result.

```text
HISTORY filter=won
ROOM_INFO room_id=1
```

## 3. Run checks on Linux

Use a Linux Python environment with PySide6 and the Qt system libraries installed. Keep the Linux build and Python environment separate from macOS. The server build needs a C11 compiler, SQLite and OpenSSL development libraries.

```sh
make BUILD=build-linux test
make BUILD=build-linux stress100
make SAN=1 test
```

Look for `Qt passed` in the test output. If PySide6 is missing, the window test prints `SKIP`. The transport test runs without Qt.

The normal tests check the 120-second limit, then move the deadline in a temporary test database. To wait the full two minutes, run this extra check.

```sh
FULL_SELLER_TIMEOUT=1 make BUILD=build-linux itest-regression
```
