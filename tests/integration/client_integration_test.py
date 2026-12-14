"""Exercise the compiled C client against the real server over TCP.

The first two sessions cover the 7-room/Unicode listing, item listing/search,
history and kicking a member. The rest of the file drives every remaining
command through the same binary: item creation (with escaped text), bidding,
Buy Now, statistics, item deletion, password change followed by a fresh login,
and a private room whose password contains a space (visibility, wrong
password, then the right one).

    client_integration_test.py <server-binary> <client-binary>
"""
import os
import re
import subprocess
import sys
import tempfile
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))

from integration_test import ServerCtx

PW = "Password123"


def run_client(binary, port, commands, timeout=20):
    result = subprocess.run(
        [binary, "127.0.0.1", str(port)],
        input="\n".join(commands) + "\n", capture_output=True,
        encoding="utf-8", timeout=timeout,
    )
    assert result.returncode == 0, (result.returncode, result.stdout, result.stderr)
    return result.stdout


def responses(stdout):
    return [(int(seq), int(code)) for seq, code in
            re.findall(r"^RES (\d+) (\d+)$", stdout, re.MULTILINE)]


def expect_ok(stdout, count):
    assert responses(stdout) == [(i, 200) for i in range(1, count + 1)], stdout


def field_ids(stdout, name):
    return [int(v) for v in
            re.findall(rf"^  {name}=(\d+)$", stdout, re.MULTILINE)]


def main():
    if len(sys.argv) < 3:
        raise SystemExit(f"usage: {sys.argv[0]} <server-binary> <client-binary>")
    binary = sys.argv[2]
    names = [f"Phòng {i}" for i in range(7)]
    with tempfile.TemporaryDirectory() as tmp:
        with ServerCtx("--db", os.path.join(tmp, "client.db")) as server:
            first = [
                "register username=client_test password=Password123",
                "login username=client_test password=Password123",
                *(cmd for name in names for cmd in (
                    f'room_create name="{name}" description="Phòng thử"', "room_leave")),
                "room_list",
                "logout",
            ]
            out1 = run_client(binary, server.port, first)
            assert responses(out1) == [(i + 1, 200) for i in range(len(first))], out1
            assert "  count=7\n" in out1, out1
            received = re.findall(r"^  room_\d+_name=(.*)$", out1, re.MULTILINE)
            assert sorted(received) == sorted(names), out1
            room_ids = field_ids(out1, "room_id")
            assert len(room_ids) == 7, out1
            room_id = str(room_ids[0])

            victim = server.client()
            code, victim_info = victim.request(
                "REGISTER", username="kick_me", password="Password123")
            assert code == 200, (code, victim_info)
            victim.login("kick_me", "Password123")
            victim_id = victim_info["user_id"]
            assert victim.request("ROOM_JOIN", room_id=room_id)[0] == 200

            # Far in the future, so the item stays PENDING while we list it.
            scheduled = int(time.time()) + 3600
            second = [
                "login username=client_test password=Password123",
                f"room_join room_id={room_id}",
                ('item_create name="Đồng hồ" description="Máy cơ" '
                 f"start_price=1000 buy_now_price=5000 duration_sec=90 "
                 f"scheduled_start={scheduled}"),
                "item_list status=upcoming",
                'item_search q="Đồng hồ" status=PENDING',
                "history filter=all",
                f"room_kick target_user_id={victim_id}",
                "logout",
            ]
            out2 = run_client(binary, server.port, second)
            assert responses(out2) == [(i + 1, 200) for i in range(len(second))], out2
            assert "  count=1\n" in out2, out2
            assert "  item_0_name=Đồng hồ\n" in out2, out2
            assert "  item_0_status=PENDING\n" in out2, out2
            assert victim.wait_event("KICKED")["room_id"] == room_id
            victim.close()

            # ---- the rest of the CLI surface -------------------------------
            registrar = server.client()
            for name in ("c_seller", "c_buyer", "c_out", "watch_user"):
                assert registrar.request(
                    "REGISTER", username=name, password=PW)[0] == 200
            registrar.close()

            watcher = server.client()
            watcher.login("watch_user", PW)

            # The seller gets a fresh room so only the live item is queued.
            out = run_client(binary, server.port, [
                "login username=c_seller password=" + PW,
                'room_create name="Surface Room" description="full surface"',
                "logout",
            ])
            expect_ok(out, 3)
            surface_room = str(field_ids(out, "room_id")[0])
            assert watcher.request("ROOM_JOIN", room_id=surface_room)[0] == 200

            out = run_client(binary, server.port, [
                "login username=c_seller password=" + PW,
                f"room_join room_id={surface_room}",
                'item_create name="C Lot" description="first\\nsecond \\\\ end" '
                "start_price=100000 buy_now_price=500000 duration_sec=120 "
                "scheduled_start=0",
                f"room_info room_id={surface_room}",
                "logout",
            ])
            expect_ok(out, 5)
            item_id = field_ids(out, "item_id")[0]
            assert "  member_count=2\n" in out, out
            assert int(watcher.wait_event(
                "ITEM_STARTED", timeout=10)["item_id"]) == item_id

            out = run_client(binary, server.port, [
                "login username=c_buyer password=" + PW,
                f"room_join room_id={surface_room}",
                "item_list room_id=" + surface_room + " status=current",
                'item_search q="C Lot" from=0 to=0 status=ACTIVE',
                f"bid item_id={item_id} amount=105000",
                f"bid item_id={item_id} amount=110000",
                "item_list status=current",
                "history filter=bid",
                "stats",
                f"buy_now item_id={item_id}",
                "stats",
                "history filter=won",
                "history filter=all",
                "logout",
            ])
            assert responses(out) == [
                (1, 200), (2, 200), (3, 200), (4, 200), (5, 409),
                (6, 200), (7, 200), (8, 200), (9, 200), (10, 200),
                (11, 200), (12, 200), (13, 200), (14, 200)], out
            assert "  item_0_current_price=110000\n" in out, out
            assert "  bids_placed=1\n" in out, out
            assert "  items_won=1\n" in out, out

            out = run_client(binary, server.port, [
                "login username=c_seller password=" + PW,
                f"room_join room_id={surface_room}",
                'item_create name="Second Lot" description="temp" start_price=1000 '
                f"buy_now_price=5000 duration_sec=60 scheduled_start={scheduled}",
                "item_list status=upcoming",
                "change_pass old_password=" + PW + ' new_password="New Pass 456"',
                "logout",
                'login username=c_seller password="New Pass 456"',
                "history filter=sold",
                "stats",
                "logout",
            ])
            expect_ok(out, 10)
            second_id = field_ids(out, "item_id")[0]
            assert f"  item_0_id={second_id}\n" in out, out
            assert "  items_sold=1\n" in out, out

            out = run_client(binary, server.port, [
                'login username=c_seller password="New Pass 456"',
                f"room_join room_id={surface_room}",
                f"item_delete item_id={second_id}",
                "item_list status=upcoming",
                "logout",
            ])
            expect_ok(out, 5)
            assert "  count=0\n" in out, out

            out = run_client(binary, server.port, [
                'login username=c_seller password="New Pass 456"',
                'room_create name="Secret Room" password="pw with space"',
                "room_list",
                "logout",
            ])
            expect_ok(out, 4)
            private_id = str(field_ids(out, "room_id")[0])

            out = run_client(binary, server.port, [
                'login username=c_seller password="New Pass 456"',
                f'room_join room_id={private_id} password="pw with space"',
                'item_create name="Secret Lot" description="hidden" start_price=7 '
                f"buy_now_price=9 duration_sec=60 scheduled_start={scheduled}",
                'item_search q="Secret"',
                "logout",
            ])
            expect_ok(out, 5)
            assert "  count=1\n" in out, out

            out = run_client(binary, server.port, [
                "login username=c_out password=" + PW,
                'item_search q="Secret"',
                f"item_list room_id={private_id}",
                f'room_join room_id={private_id} password="wrong pass"',
                f'room_join room_id={private_id} password="pw with space"',
                'item_search q="Secret"',
                f"item_list room_id={private_id}",
                "logout",
            ])
            assert responses(out) == [
                (1, 200), (2, 200), (3, 403), (4, 403),
                (5, 200), (6, 200), (7, 200), (8, 200)], out
            assert out.count("  item_0_name=Secret Lot\n") == 2, out
            watcher.close()

    print("C client/server passed: Unicode rooms and full command surface "
          "(bid, buy now, stats, delete, change pass, private room)")


if __name__ == "__main__":
    main()
