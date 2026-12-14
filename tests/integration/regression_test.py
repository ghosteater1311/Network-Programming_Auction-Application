#!/usr/bin/env python3
"""Regression tests for auction and room rules:

- the creator joins automatically and is the only seller in that room;

- private-room items must not leak through ITEM_LIST or ITEM_SEARCH;
- USER_LEFT must reach the room on logout and on disconnect;
- an ACTIVE auction must survive a restart (resume) or be closed if it
  expired while the server was down.

    python3 tests/integration/regression_test.py [path/to/auction_server]
"""

import os
import sqlite3
import tempfile
import time

from integration_test import Server, ServerCtx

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


def test_room_ownership():
    with tempfile.TemporaryDirectory() as tmp, ServerCtx("--db", os.path.join(tmp, "roles.db")) as srv:
        owner, member = srv.client(), srv.client()
        try:
            owner_id = register_login(owner, "role_owner")["user_id"]
            member_id = register_login(member, "role_member")["user_id"]
            item = dict(name="Camera", start_price=100000, buy_now_price=500000,
                        scheduled_start=0, duration_sec=120)
            for password in ("", "private pass"):
                room = request_ok(owner, "ROOM_CREATE", name="Camera sale", password=password)
                rid = room["room_id"]
                assert room["owner_id"] == owner_id
                assert request_ok(owner, "ROOM_INFO", room_id=rid)["member_count"] == "1"
                assert owner.request("ROOM_JOIN", room_id=rid, password=password)[0] == 409
                before = request_ok(owner, "ROOM_LIST")
                assert owner.request("ROOM_CREATE", name="Should roll back")[0] == 409
                assert request_ok(owner, "ROOM_LIST") == before
                if password:
                    assert member.request("ROOM_JOIN", room_id=rid, password="wrong")[0] == 403
                assert request_ok(member, "ROOM_JOIN", room_id=rid, password=password)["owner_id"] == owner_id
                assert member.request("ITEM_CREATE", **item, seller_id=owner_id, room_id=rid)[0] == 403
                assert member.request("ROOM_CREATE", name="Blocked")[0] == 409
                assert request_ok(owner, "ITEM_LIST")["count"] == "0"
                assert request_ok(owner, "ROOM_INFO", room_id=rid)["member_count"] == "2"
                item_id = request_ok(owner, "ITEM_CREATE", **item)["item_id"]
                started = member.wait_event("ITEM_STARTED")
                assert started["item_id"] == item_id
                assert owner.request("BID", item_id=item_id, amount=110000)[0] == 403
                assert owner.request("BUY_NOW", item_id=item_id)[0] == 403
                request_ok(member, "BID", item_id=item_id, amount=110000)
                request_ok(member, "BUY_NOW", item_id=item_id)
                assert owner.wait_event("ITEM_SOLD")["user_id"] == member_id
                request_ok(member, "ROOM_LEAVE")
                request_ok(owner, "ROOM_LEAVE")
                assert owner.request("ITEM_CREATE", **item)[0] == 409
                request_ok(owner, "ROOM_JOIN", room_id=rid, password=password)
                request_ok(owner, "ITEM_CREATE", **dict(item, scheduled_start=int(time.time()) + 600))
                request_ok(owner, "ROOM_LEAVE")
            # A buyer can be a seller in their own room.
            request_ok(member, "ROOM_CREATE", name="Other sale")
            request_ok(member, "ITEM_CREATE", **item)
            print("[PASS] auto-join and owner-only listing in public and private rooms")
        finally:
            owner.close()
            member.close()


def test_seller_timeout():
    # Use the full two minutes on request. Normal test runs move just the test
    # database deadline forward after checking that it really starts at 120 s.
    full = os.environ.get("FULL_SELLER_TIMEOUT") == "1"
    with tempfile.TemporaryDirectory() as tmp:
        path = os.path.join(tmp, "seller.db")
        with ServerCtx("--db", path, "--heartbeat-timeout-ms", 180000) as srv:
            seller, buyer = srv.client(), srv.client()
            try:
                register_login(seller, "time_seller")
                buyer_id = register_login(buyer, "time_buyer")["user_id"]
                rid = request_ok(seller, "ROOM_CREATE", name="Timed room")["room_id"]
                request_ok(buyer, "ROOM_JOIN", room_id=rid)
                terms = dict(start_price=100000, buy_now_price=500000, scheduled_start=0)
                ids = [request_ok(seller, "ITEM_CREATE", name=name, duration_sec=duration,
                                  **terms)["item_id"] for name, duration in
                       [("Sold", 20), ("Unfinished", 105 if full else 180), ("Queued", 60)]]
                assert buyer.wait_event("ITEM_STARTED")["item_id"] == ids[0]
                start = time.monotonic()
                left = request_ok(seller, "ROOM_LEAVE")
                deadline = int(left["closes_at_ms"])
                assert 119000 <= deadline - int(left["server_time_ms"]) <= 120000
                assert int(buyer.wait_event("USER_LEFT")["closes_at_ms"]) == deadline
                request_ok(buyer, "BID", item_id=ids[0], amount=110000)
                if not full:
                    request_ok(buyer, "BUY_NOW", item_id=ids[0])
                sale = buyer.wait_event("ITEM_SOLD", timeout=36)
                assert sale["user_id"] == buyer_id and sale["item_id"] == ids[0]
                assert buyer.wait_event("ITEM_STARTED")["item_id"] == ids[1]
                if full:
                    time.sleep(max(0, start + 115 - time.monotonic()))
                request_ok(buyer, "BID", item_id=ids[1], amount=150000)
                assert request_ok(buyer, "ITEM_LIST", status="current")["item_0_current_price"] == "150000"
                assert int(request_ok(buyer, "ROOM_INFO", room_id=rid)["closes_at_ms"]) == deadline
                if not full:
                    with sqlite3.connect(path) as db:
                        db.execute("UPDATE room_deadlines SET closes_at_ms=? WHERE room_id=?",
                                   (int(time.time()*1000), rid))
                closed = buyer.wait_event("ROOM_CLOSED", timeout=8)
                assert closed["room_id"] == rid and closed["reason"] == "seller_timeout"
                if full:
                    elapsed = time.monotonic() - start
                    print("Full seller timeout after %.3f seconds" % elapsed)
                    assert 119.95 <= elapsed < 123
                info = request_ok(buyer, "ROOM_INFO", room_id=rid)
                assert info["is_open"] == "0" and info["member_count"] == "0"
                assert request_ok(buyer, "ROOM_LIST")["count"] == "0"
                assert seller.request("ROOM_JOIN", room_id=rid)[0] == 403
                assert buyer.request("BID", item_id=ids[1], amount=160000)[0] == 409
                assert buyer.request("BUY_NOW", item_id=ids[1])[0] == 409
                history = request_ok(buyer, "HISTORY")
                assert history["count"] == "1" and history["history_0_item_id"] == ids[0]
                stats = request_ok(buyer, "STATS")
                # Buy Now also writes an accepted bid at the final price.
                assert stats["items_won"] == "1", stats
                assert stats["bids_placed"] == ("2" if full else "3"), stats
                with sqlite3.connect(path) as db:
                    rows = db.execute("SELECT status,winner_id,final_price FROM items ORDER BY id").fetchall()
                    assert rows == [("SOLD", int(buyer_id), 110000 if full else 500000),
                                    ("DELETED", None, None), ("DELETED", None, None)], rows
                request_ok(buyer, "ROOM_CREATE", name="Next room")
                print("[PASS] Bids count while the seller is away. Timeout cancels only unfinished items.")
            finally:
                buyer.close()
                seller.close()


def test_away_sale_and_return():
    with tempfile.TemporaryDirectory() as tmp:
        path = os.path.join(tmp, "away.db")
        srv = Server("--db", path)
        seller, first, second = srv.client(), srv.client(), srv.client()
        try:
            register_login(seller, "seller_away")
            register_login(first, "first_bidder")
            second_id = register_login(second, "next_bidder")["user_id"]
            room = request_ok(seller, "ROOM_CREATE", name="Private sale", password="pass")
            rid = room["room_id"]
            join = dict(room_id=rid, password="pass")
            request_ok(first, "ROOM_JOIN", **join)
            terms = dict(start_price=100000, buy_now_price=500000, scheduled_start=0, duration_sec=300)
            first_id, next_id = [request_ok(seller, "ITEM_CREATE", name=name, **terms)["item_id"]
                                 for name in ("item one", "item two")]
            first.wait_event("ITEM_STARTED")
            request_ok(seller, "LOGOUT")
            deadline = first.wait_event("USER_LEFT")["closes_at_ms"]
            assert request_ok(second, "ROOM_JOIN", **join)["closes_at_ms"] == deadline
            request_ok(first, "BID", item_id=first_id, amount=110000)
            request_ok(second, "BUY_NOW", item_id=first_id)
            sold = first.wait_event("ITEM_SOLD")
            assert (sold["item_id"], sold["user_id"], sold["amount"]) == (first_id, second_id, "500000")
            assert first.wait_event("ITEM_STARTED")["item_id"] == next_id
            assert first.request("BID", item_id=first_id, amount=200000)[0] == 409
            assert request_ok(first, "STATS")["items_won"] == "0"
            assert request_ok(second, "STATS")["items_won"] == "1"
            login(seller, "seller_away")
            assert seller.request("ROOM_JOIN", room_id=rid, password="wrong")[0] == 403
            assert request_ok(first, "ROOM_INFO", room_id=rid)["closes_at_ms"] == deadline
            request_ok(first, "BID", item_id=next_id, amount=120000)
            assert request_ok(seller, "ROOM_JOIN", **join)["amount"] == "120000"
            assert "closes_at_ms" not in request_ok(first, "ROOM_INFO", room_id=rid)
            seller.close()
            lost = first.wait_event("USER_LEFT")["closes_at_ms"]
            assert int(lost) >= int(deadline)
        finally:
            # Force a stop with two buyers still in the room.
            srv.kill()
            seller.close()
            first.close()
            second.close()

        with ServerCtx("--db", path) as srv:
            buyer = srv.client()
            try:
                login(buyer, "first_bidder")
                info = request_ok(buyer, "ROOM_INFO", room_id=rid)
                assert info["member_count"] == "0" and info["closes_at_ms"] == lost
                assert request_ok(buyer, "ROOM_JOIN", **join)["amount"] == "120000"
            finally:
                buyer.close()

        # Both deadlines pass during downtime. Room closure must win over
        # the later item deadline, even with a valid leading bid.
        with sqlite3.connect(path) as db:
            past = int(time.time()) - 10
            db.execute("UPDATE room_deadlines SET closes_at_ms=?", (past * 1000,))
            db.execute("UPDATE items SET ends_at=? WHERE status='ACTIVE'", (past + 1,))
        with ServerCtx("--db", path) as srv:
            seller = srv.client()
            try:
                login(seller, "seller_away")
                assert seller.request("ROOM_JOIN", **join)[0] == 403
                assert request_ok(seller, "STATS")["items_sold"] == "1"
                assert request_ok(seller, "HISTORY")["history_0_item_id"] == first_id
            finally:
                seller.close()
        print("[PASS] Buy Now beats an earlier bid, seller rejoin and timeout across restart")


def main():
    test_away_sale_and_return()
    test_seller_timeout()
    test_room_ownership()
    test_private_room_visibility()
    test_user_left_on_logout_and_disconnect()
    test_restart_recovery()

    print("\n=====================================")
    print("ALL 6 REGRESSION SUITES PASSED")
    print("=====================================")


if __name__ == "__main__":
    main()
