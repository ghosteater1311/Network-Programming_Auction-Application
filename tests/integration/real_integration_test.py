
#!/usr/bin/env python3

import os
import sys
import time
import tempfile

from integration_test import ServerCtx


PASSWORD = "Password123"


def request_ok(client, cmd, **fields):
    code, result = client.request(cmd, **fields)

    assert code == 200, (cmd, code, result)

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


def test_real_server():

    with tempfile.TemporaryDirectory() as temp_dir:

        db_path = os.path.join(temp_dir, "test.db")

        with ServerCtx(
            "--db", db_path,
            "--heartbeat-timeout-ms", 60000,
            "--login-deadline-ms", 60000
        ) as srv:

            seller = srv.client()
            buyer = srv.client()

            try:

                # TEST 1: Server connection
                request_ok(seller, "PING")
                print("[PASS] 01 Server connection")

                # TEST 2: Access control
                code, _ = seller.request("ROOM_LIST")
                assert code == 401
                print("[PASS] 02 Access control")

                # TEST 3: Register and login
                seller_info = register_login(
                    seller, "seller_test"
                )

                buyer_info = register_login(
                    buyer, "buyer_test"
                )

                buyer_id = int(buyer_info["user_id"])

                print("[PASS] 03 Register and login")

                # TEST 4: Duplicate username
                duplicate = srv.client()

                try:
                    code, _ = duplicate.request(
                        "REGISTER",
                        username="seller_test",
                        password=PASSWORD
                    )

                    assert code == 409
                finally:
                    duplicate.close()

                print("[PASS] 04 Duplicate username")

                # TEST 5: Create room
                result = request_ok(
                    seller,
                    "ROOM_CREATE",
                    name="Integration Room",
                    description="Real server test"
                )

                room_id = int(result["room_id"])

                assert room_id > 0
                print("[PASS] 05 Create room")

                # TEST 6: List rooms
                result = request_ok(
                    seller, "ROOM_LIST"
                )

                assert int(result["count"]) >= 1
                assert int(result["room_0_id"]) == room_id

                print("[PASS] 06 List rooms")

                # TEST 7: Join room
                request_ok(
                    seller,
                    "ROOM_JOIN",
                    room_id=room_id
                )

                request_ok(
                    buyer,
                    "ROOM_JOIN",
                    room_id=room_id
                )

                print("[PASS] 07 Join room")

                # TEST 8: Room information
                result = request_ok(
                    seller,
                    "ROOM_INFO",
                    room_id=room_id
                )

                assert int(result["member_count"]) == 2

                print("[PASS] 08 Room information")

                # TEST 9: Create item
                result = request_ok(
                    seller,
                    "ITEM_CREATE",
                    name="Test Laptop",
                    description="Integration test item",
                    start_price=100000,
                    buy_now_price=500000,
                    duration_sec=120,
                    scheduled_start=int(time.time()) + 2
                )

                item_id = int(result["item_id"])

                assert item_id > 0

                print("[PASS] 09 Create item")

                # TEST 10: Auction starts automatically
                event = buyer.wait_event(
                    "ITEM_STARTED",
                    timeout=10
                )

                assert int(event["item_id"]) == item_id

                buyer.s.settimeout(3.0)

                print("[PASS] 10 Auction started")

                # TEST 11: Reject seller bidding
                code, _ = seller.request(
                    "BID",
                    item_id=item_id,
                    amount=110000
                )

                assert code == 403

                print("[PASS] 11 Reject seller bidding")

                # TEST 12: Reject insufficient bid
                code, _ = buyer.request(
                    "BID",
                    item_id=item_id,
                    amount=105000
                )

                assert code == 409

                print("[PASS] 12 Reject insufficient bid")

                # TEST 13: Accept valid bid
                request_ok(
                    buyer,
                    "BID",
                    item_id=item_id,
                    amount=110000
                )

                print("[PASS] 13 Accept valid bid")

                # TEST 14: Broadcast NEW_BID
                for client in (seller, buyer):

                    event = client.wait_event(
                        "NEW_BID",
                        timeout=5
                    )

                    assert int(event["item_id"]) == item_id
                    assert int(event["amount"]) == 110000
                    assert int(event["user_id"]) == buyer_id

                    client.s.settimeout(3.0)

                print("[PASS] 14 Broadcast NEW_BID")

                # TEST 15: Buy Now
                request_ok(
                    buyer,
                    "BUY_NOW",
                    item_id=item_id
                )

                print("[PASS] 15 Buy Now")

                # TEST 16: Broadcast ITEM_SOLD
                event = seller.wait_event(
                    "ITEM_SOLD",
                    timeout=5
                )

                assert int(event["item_id"]) == item_id
                assert int(event["user_id"]) == buyer_id
                assert int(event["amount"]) == 500000

                seller.s.settimeout(3.0)

                print("[PASS] 16 Broadcast ITEM_SOLD")

                # TEST 17: Buyer history
                result = request_ok(
                    buyer,
                    "HISTORY",
                    filter="all"
                )

                assert int(result["count"]) == 1
                assert result["history_0_is_winner"] == "1"

                print("[PASS] 17 Buyer history")

                # TEST 18: Buyer statistics
                result = request_ok(buyer, "STATS")

                assert int(result["items_won"]) == 1
                assert int(result["total_spent"]) == 500000

                print("[PASS] 18 Buyer statistics")

                # TEST 19: Seller statistics
                result = request_ok(seller, "STATS")

                assert int(result["items_sold"]) == 1
                assert int(result["total_earned"]) == 500000

                print("[PASS] 19 Seller statistics")

                # TEST 20: Leave room and logout
                request_ok(buyer, "ROOM_LEAVE")
                request_ok(buyer, "LOGOUT")

                request_ok(seller, "ROOM_LEAVE")
                request_ok(seller, "LOGOUT")

                print("[PASS] 20 Leave room and logout")

            finally:
                seller.close()
                buyer.close()

    print("\n======================================")
    print("ALL 20 REAL INTEGRATION TESTS PASSED")
    print("======================================")


if __name__ == "__main__":
    test_real_server()
