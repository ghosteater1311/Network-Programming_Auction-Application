
#!/usr/bin/env python3

import os
import sys
import time
import tempfile
import threading

from concurrent.futures import ThreadPoolExecutor
from pathlib import Path


# ==========================================
# CONFIGURATION
# ==========================================

ROOT = Path(__file__).resolve().parents[1]

SERVER_BIN = str(
    Path(sys.argv[1]).resolve()
    if len(sys.argv) > 1
    else ROOT / "build" / "auction_server"
)

CLIENT_COUNT = int(sys.argv[2]) if len(sys.argv) > 2 else 50

PING_COUNT = 10
BIDDER_COUNT = 20
PASSWORD = "Password123"

os.chdir(ROOT)

sys.path.insert(
    0,
    str(ROOT / "tests" / "integration")
)

# integration_test.py reads sys.argv[1]
sys.argv[1:] = [SERVER_BIN]

from integration_test import ServerCtx


# ==========================================
# HELPER FUNCTIONS
# ==========================================

def request_ok(client, cmd, **fields):
    code, result = client.request(cmd, **fields)

    assert code == 200, (
        f"{cmd} failed: code={code}, result={result}"
    )

    return result


def register_login(client, username):
    request_ok(
        client,
        "REGISTER",
        username=username,
        password=PASSWORD
    )

    result = request_ok(
        client,
        "LOGIN",
        username=username,
        password=PASSWORD
    )

    assert int(result["user_id"]) > 0
    assert result["token"]

    return result


def print_section(title):
    print("\n" + "=" * 55)
    print(title)
    print("=" * 55)


# ==========================================
# STRESS TEST
# ==========================================

def run_stress_test():

    if CLIENT_COUNT < BIDDER_COUNT:
        raise ValueError(
            "At least 20 clients are required"
        )

    clients = []
    seller = None

    total_start = time.perf_counter()

    print_section("AUCTION SERVER STRESS TEST")

    print(f"Server: {SERVER_BIN}")
    print(f"Clients: {CLIENT_COUNT}")
    print(f"Concurrent bidders: {BIDDER_COUNT}")

    with tempfile.TemporaryDirectory() as temp_dir:

        db_path = os.path.join(
            temp_dir,
            "stress_test.db"
        )

        with ServerCtx(
            "--db", db_path,
            "--heartbeat-timeout-ms", 120000,
            "--login-deadline-ms", 120000
        ) as srv:

            try:

                # ==================================
                # TEST 1: SERVER CONNECTION
                # ==================================

                print_section("TEST 1: SERVER CONNECTION")

                seller = srv.client()

                request_ok(seller, "PING")

                register_login(
                    seller,
                    "stress_seller"
                )

                print("[PASS] Server is running")


                # ==================================
                # TEST 2: CONCURRENT CONNECTIONS
                # ==================================

                print_section(
                    "TEST 2: CONCURRENT CONNECTIONS"
                )

                start = time.perf_counter()

                client_lock = threading.Lock()

                def connect_client(index):

                    client = srv.client()

                    with client_lock:
                        clients.append(client)

                    return client

                with ThreadPoolExecutor(
                    max_workers=CLIENT_COUNT
                ) as executor:

                    list(
                        executor.map(
                            connect_client,
                            range(CLIENT_COUNT)
                        )
                    )

                elapsed = time.perf_counter() - start

                assert len(clients) == CLIENT_COUNT

                print(
                    f"[PASS] {CLIENT_COUNT} clients connected"
                )

                print(f"Time: {elapsed:.3f} seconds")


                # ==================================
                # TEST 3: REGISTER AND LOGIN
                # ==================================

                print_section(
                    "TEST 3: CONCURRENT REGISTER AND LOGIN"
                )

                start = time.perf_counter()

                def authenticate(index):

                    return register_login(
                        clients[index],
                        f"stress_user_{index:03d}"
                    )

                with ThreadPoolExecutor(
                    max_workers=CLIENT_COUNT
                ) as executor:

                    results = list(
                        executor.map(
                            authenticate,
                            range(CLIENT_COUNT)
                        )
                    )

                user_ids = {
                    int(result["user_id"])
                    for result in results
                }

                assert len(user_ids) == CLIENT_COUNT

                elapsed = time.perf_counter() - start

                print(
                    f"[PASS] {CLIENT_COUNT} users registered"
                )

                print(
                    f"[PASS] {CLIENT_COUNT} users logged in"
                )

                print(f"Time: {elapsed:.3f} seconds")


                # ==================================
                # TEST 4: CREATE ROOM
                # ==================================

                print_section("TEST 4: CREATE ROOM")

                result = request_ok(
                    seller,
                    "ROOM_CREATE",
                    name="Stress Test Room",
                    description="Concurrent client testing"
                )

                room_id = int(result["room_id"])

                request_ok(
                    seller,
                    "ROOM_JOIN",
                    room_id=room_id
                )

                print(f"[PASS] Room created: {room_id}")


                # ==================================
                # TEST 5: CONCURRENT ROOM JOIN
                # ==================================

                print_section(
                    "TEST 5: CONCURRENT ROOM JOIN"
                )

                start = time.perf_counter()

                def join_room(client):

                    return request_ok(
                        client,
                        "ROOM_JOIN",
                        room_id=room_id
                    )

                with ThreadPoolExecutor(
                    max_workers=CLIENT_COUNT
                ) as executor:

                    list(
                        executor.map(
                            join_room,
                            clients
                        )
                    )

                result = request_ok(
                    seller,
                    "ROOM_INFO",
                    room_id=room_id
                )

                member_count = int(
                    result["member_count"]
                )

                assert member_count == CLIENT_COUNT + 1, (
                    f"Unexpected member count: {member_count}"
                )

                elapsed = time.perf_counter() - start

                print(
                    f"[PASS] {CLIENT_COUNT} clients joined"
                )

                print(
                    f"[PASS] Room members: {member_count}"
                )

                print(f"Time: {elapsed:.3f} seconds")


                # ==================================
                # TEST 6: CONCURRENT PING
                # ==================================

                print_section(
                    "TEST 6: CONCURRENT PING REQUESTS"
                )

                start = time.perf_counter()

                def ping_client(client):

                    latencies = []

                    for _ in range(PING_COUNT):

                        request_start = time.perf_counter()

                        request_ok(client, "PING")

                        latency = (
                            time.perf_counter()
                            - request_start
                        ) * 1000

                        latencies.append(latency)

                    return latencies

                with ThreadPoolExecutor(
                    max_workers=CLIENT_COUNT
                ) as executor:

                    results = list(
                        executor.map(
                            ping_client,
                            clients
                        )
                    )

                latencies = [
                    latency
                    for group in results
                    for latency in group
                ]

                elapsed = time.perf_counter() - start

                total_requests = CLIENT_COUNT * PING_COUNT

                assert len(latencies) == total_requests

                average_latency = (
                    sum(latencies) / len(latencies)
                )

                throughput = total_requests / elapsed

                print(
                    f"[PASS] {total_requests} PING requests"
                )

                print(f"Failed requests: 0")
                print(f"Total time: {elapsed:.3f} seconds")
                print(f"Average latency: {average_latency:.3f} ms")
                print(f"Maximum latency: {max(latencies):.3f} ms")
                print(f"Throughput: {throughput:.2f} requests/sec")


                # ==================================
                # TEST 7: CREATE AUCTION ITEM
                # ==================================

                print_section(
                    "TEST 7: CREATE AUCTION ITEM"
                )

                start_price = 100000
                buy_now_price = 1000000

                scheduled_start = int(time.time()) + 2

                result = request_ok(
                    seller,
                    "ITEM_CREATE",
                    name="Stress Test Laptop",
                    description="Concurrent bidding item",
                    start_price=start_price,
                    buy_now_price=buy_now_price,
                    duration_sec=120,
                    scheduled_start=scheduled_start
                )

                item_id = int(result["item_id"])

                print(f"[PASS] Item created: {item_id}")

                print("Waiting for auction to start...")

                time.sleep(4)


                # ==================================
                # TEST 8: CONCURRENT BIDDING
                # ==================================

                print_section(
                    "TEST 8: CONCURRENT BIDDING"
                )

                bid_amount = start_price + 10000

                barrier = threading.Barrier(
                    BIDDER_COUNT,
                    timeout=30
                )

                def place_bid(index):

                    client = clients[index]

                    barrier.wait()

                    code, result = client.request(
                        "BID",
                        item_id=item_id,
                        amount=bid_amount
                    )

                    return index, code, result

                start = time.perf_counter()

                with ThreadPoolExecutor(
                    max_workers=BIDDER_COUNT
                ) as executor:

                    bid_results = list(
                        executor.map(
                            place_bid,
                            range(BIDDER_COUNT)
                        )
                    )

                accepted = [
                    result
                    for result in bid_results
                    if result[1] == 200
                ]

                rejected = [
                    result
                    for result in bid_results
                    if result[1] == 409
                ]

                unexpected = [
                    result
                    for result in bid_results
                    if result[1] not in (200, 409)
                ]

                elapsed = time.perf_counter() - start

                print(f"Total bidders: {BIDDER_COUNT}")
                print(f"Bid amount: {bid_amount} VND")
                print(f"Accepted bids: {len(accepted)}")
                print(f"Rejected bids: {len(rejected)}")
                print(f"Unexpected responses: {unexpected}")
                print(f"Time: {elapsed:.3f} seconds")

                assert len(accepted) == 1, (
                    f"Expected one accepted bid: {accepted}"
                )

                assert len(rejected) == BIDDER_COUNT - 1

                assert not unexpected

                winner_index = accepted[0][0]

                print(f"Accepted bidder: stress_user_{winner_index:03d}")

                print(
                    "[PASS] Only one identical bid accepted"
                )

                print(
                    "[PASS] Remaining bids rejected correctly"
                )


                # ==================================
                # TEST 9: BUY NOW
                # ==================================

                print_section("TEST 9: BUY NOW")

                request_ok(
                    clients[winner_index],
                    "BUY_NOW",
                    item_id=item_id
                )

                print("[PASS] Buy Now successful")


                # ==================================
                # TEST 10: SERVER HEALTH
                # ==================================

                print_section(
                    "TEST 10: SERVER HEALTH AFTER LOAD"
                )

                request_ok(seller, "PING")

                def check_client(client):
                    request_ok(client, "PING")

                with ThreadPoolExecutor(
                    max_workers=CLIENT_COUNT
                ) as executor:

                    list(
                        executor.map(
                            check_client,
                            clients
                        )
                    )

                print("[PASS] Server is still responsive")

                print(
                    f"[PASS] All {CLIENT_COUNT} clients responsive"
                )


                # ==================================
                # TEST 11: LEAVE ROOM AND LOGOUT
                # ==================================

                print_section(
                    "TEST 11: LEAVE ROOM AND LOGOUT"
                )

                def logout_client(client):

                    request_ok(client, "ROOM_LEAVE")
                    request_ok(client, "LOGOUT")

                with ThreadPoolExecutor(
                    max_workers=CLIENT_COUNT
                ) as executor:

                    list(
                        executor.map(
                            logout_client,
                            clients
                        )
                    )

                result = request_ok(
                    seller,
                    "ROOM_INFO",
                    room_id=room_id
                )

                assert int(result["member_count"]) == 1

                request_ok(seller, "ROOM_LEAVE")
                request_ok(seller, "LOGOUT")

                print(
                    f"[PASS] {CLIENT_COUNT} clients logged out"
                )

                print("[PASS] Room membership cleaned up")

            finally:

                for client in clients:

                    try:
                        client.close()
                    except Exception:
                        pass

                if seller is not None:

                    try:
                        seller.close()
                    except Exception:
                        pass

    total_elapsed = time.perf_counter() - total_start

    print_section("STRESS TEST SUMMARY")

    print(f"Concurrent test clients: {CLIENT_COUNT}")
    print(f"Concurrent bidders: {BIDDER_COUNT}")
    print(f"Total PING requests in load test: {CLIENT_COUNT * PING_COUNT}")
    print(f"Total execution time: {total_elapsed:.3f} seconds")

    print("\nALL 11 STRESS TEST STAGES PASSED")

    print("=" * 55)


if __name__ == "__main__":
    run_stress_test()
