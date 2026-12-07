#!/usr/bin/env python3
"""Regression tests for the three fixed defects:

- private-room items must not leak through ITEM_LIST or ITEM_SEARCH;
- USER_LEFT must reach the room on logout and on disconnect;
- an ACTIVE auction must survive a restart (resume) or be closed if it
  expired while the server was down.

    python3 tests/integration/regression_test.py [path/to/auction_server]
"""

import os
import tempfile
import time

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

    return login(client, username)


def login(client, username):
    result = request_ok(
        client,
        "LOGIN",
        username=username,
        password=PASSWORD
    )

    assert int(result["user_id"]) > 0
    assert result["token"]

    return result


def test_private_room_visibility():

    with tempfile.TemporaryDirectory() as temp_dir:

        db_path = os.path.join(temp_dir, "private.db")

        with ServerCtx(
            "--db", db_path,
            "--heartbeat-timeout-ms", 60000
        ) as srv:

            seller = srv.client()
            stranger = srv.client()

            try:
                register_login(seller, "priv_seller")
                register_login(stranger, "priv_stranger")

                public_room = int(request_ok(
                    seller,
                    "ROOM_CREATE",
                    name="Public Room",
                    description="Visible to everyone"
                )["room_id"])

                request_ok(seller, "ROOM_JOIN", room_id=public_room)

                request_ok(
                    seller,
                    "ITEM_CREATE",
                    name="Public Lot",
                    description="A public item",
                    start_price=100000,
                    buy_now_price=500000,
                    duration_sec=120,
                    scheduled_start=int(time.time()) + 3600
                )

                request_ok(seller, "ROOM_LEAVE")

                private_room = int(request_ok(
                    seller,
                    "ROOM_CREATE",
                    name="Private Room",
                    description="Members only",
                    password="secret"
                )["room_id"])

                request_ok(
                    seller,
                    "ROOM_JOIN",
                    room_id=private_room,
                    password="secret"
                )

                private_item = int(request_ok(
                    seller,
                    "ITEM_CREATE",
                    name="Private Lot",
                    description="A private item",
                    start_price=100000,
                    buy_now_price=500000,
                    duration_sec=120,
                    scheduled_start=int(time.time()) + 3600
                )["item_id"])

                code, _ = stranger.request(
                    "ITEM_LIST",
                    room_id=private_room
                )

                assert code == 403, code

                result = request_ok(
                    stranger,
                    "ITEM_SEARCH",
                    q="Private"
                )

                assert int(result["count"]) == 0, result

                result = request_ok(
                    stranger,
                    "ITEM_SEARCH",
                    q="Public"
                )

                assert int(result["count"]) == 1, result
                assert int(result["item_0_id"]) > 0

                result = request_ok(
                    seller,
                    "ITEM_LIST",
                    room_id=private_room
                )

                assert int(result["count"]) == 1, result
                assert int(result["item_0_id"]) == private_item

                result = request_ok(
                    stranger,
                    "ITEM_LIST",
                    room_id=public_room
                )

                assert int(result["count"]) == 1, result

                print("[PASS] private rooms hide items from non-members")

            finally:
                seller.close()
                stranger.close()


def test_user_left_on_logout_and_disconnect():

    with tempfile.TemporaryDirectory() as temp_dir:

        db_path = os.path.join(temp_dir, "user_left.db")

        with ServerCtx(
            "--db", db_path,
            "--heartbeat-timeout-ms", 60000
        ) as srv:

            owner = srv.client()
            leaver = srv.client()
            disconnected = srv.client()

            try:
                register_login(owner, "left_owner")

                leaver_info = register_login(leaver, "left_logout")

                disconnected_info = register_login(
                    disconnected,
                    "left_disconnect"
                )

                room_id = int(request_ok(
                    owner,
                    "ROOM_CREATE",
                    name="Leave Room",
                    description="USER_LEFT regression"
                )["room_id"])

                request_ok(owner, "ROOM_JOIN", room_id=room_id)
                request_ok(leaver, "ROOM_JOIN", room_id=room_id)

                request_ok(
                    disconnected,
                    "ROOM_JOIN",
                    room_id=room_id
                )

                request_ok(leaver, "LOGOUT")

                event = owner.wait_event("USER_LEFT", timeout=5)

                assert int(event["user_id"]) == int(
                    leaver_info["user_id"]
                )
                assert event["username"] == "left_logout"

                disconnected.close()

                event = owner.wait_event("USER_LEFT", timeout=5)

                assert int(event["user_id"]) == int(
                    disconnected_info["user_id"]
                )
                assert event["username"] == "left_disconnect"

                result = request_ok(
                    owner,
                    "ROOM_INFO",
                    room_id=room_id
                )

                assert int(result["member_count"]) == 1, result

                print("[PASS] USER_LEFT on logout and disconnect")

            finally:
                owner.close()
                leaver.close()
                disconnected.close()


def test_restart_recovery():

    with tempfile.TemporaryDirectory() as temp_dir:

        db_path = os.path.join(temp_dir, "restart.db")

        with ServerCtx(
            "--db", db_path,
            "--heartbeat-timeout-ms", 60000
        ) as srv:

            seller = srv.client()
            bidder = srv.client()
            other_owner = srv.client()
            other_bidder = srv.client()

            try:
                register_login(seller, "restart_seller")
                register_login(bidder, "restart_bidder")

                register_login(other_owner, "restart_owner")
                register_login(other_bidder, "restart_other")

                room_id = int(request_ok(
                    seller,
                    "ROOM_CREATE",
                    name="Resume Room"
                )["room_id"])

                request_ok(seller, "ROOM_JOIN", room_id=room_id)
                request_ok(bidder, "ROOM_JOIN", room_id=room_id)

                resumed_item = int(request_ok(
                    seller,
                    "ITEM_CREATE",
                    name="Resumed Laptop",
                    description="Still running after restart",
                    start_price=100000,
                    buy_now_price=500000,
                    duration_sec=120,
                    scheduled_start=0
                )["item_id"])

                assert int(bidder.wait_event(
                    "ITEM_STARTED",
                    timeout=10
                )["item_id"]) == resumed_item

                request_ok(
                    bidder,
                    "BID",
                    item_id=resumed_item,
                    amount=110000
                )

                other_room = int(request_ok(
                    other_owner,
                    "ROOM_CREATE",
                    name="Expire Room"
                )["room_id"])

                request_ok(
                    other_owner,
                    "ROOM_JOIN",
                    room_id=other_room
                )

                request_ok(
                    other_bidder,
                    "ROOM_JOIN",
                    room_id=other_room
                )

                expired_item = int(request_ok(
                    other_owner,
                    "ITEM_CREATE",
                    name="Expired Phone",
                    description="Ends while the server is down",
                    start_price=100000,
                    buy_now_price=500000,
                    duration_sec=3,
                    scheduled_start=0
                )["item_id"])

                assert int(other_bidder.wait_event(
                    "ITEM_STARTED",
                    timeout=10
                )["item_id"]) == expired_item

            finally:
                seller.close()
                bidder.close()
                other_owner.close()
                other_bidder.close()

        # The graceful stop leaves both items marked ACTIVE in the database.
        time.sleep(4.5)

        with ServerCtx(
            "--db", db_path,
            "--heartbeat-timeout-ms", 60000
        ) as srv:

            seller = srv.client()
            bidder = srv.client()
            other_bidder = srv.client()

            try:
                login(seller, "restart_seller")
                login(bidder, "restart_bidder")
                login(other_bidder, "restart_other")

                request_ok(seller, "ROOM_JOIN", room_id=room_id)
                request_ok(bidder, "ROOM_JOIN", room_id=room_id)

                result = request_ok(
                    bidder,
                    "ITEM_LIST",
                    status="current"
                )

                assert int(result["count"]) == 1, result
                assert int(result["item_0_id"]) == resumed_item
                assert result["item_0_status"] == "ACTIVE"
                assert int(result["item_0_current_price"]) == 110000

                request_ok(
                    bidder,
                    "BID",
                    item_id=resumed_item,
                    amount=120000
                )

                result = request_ok(
                    bidder,
                    "ITEM_LIST",
                    status="current"
                )

                assert int(result["item_0_current_price"]) == 120000

                request_ok(
                    other_bidder,
                    "ROOM_JOIN",
                    room_id=other_room
                )

                result = request_ok(
                    other_bidder,
                    "ITEM_LIST",
                    status="past"
                )

                assert int(result["count"]) == 1, result
                assert int(result["item_0_id"]) == expired_item
                assert result["item_0_status"] == "UNSOLD"

                print("[PASS] restart resumes or closes ACTIVE auctions")

            finally:
                seller.close()
                bidder.close()
                other_bidder.close()


def main():
    test_private_room_visibility()
    test_user_left_on_logout_and_disconnect()
    test_restart_recovery()

    print("\n=====================================")
    print("ALL 3 REGRESSION SUITES PASSED")
    print("=====================================")


if __name__ == "__main__":
    main()
