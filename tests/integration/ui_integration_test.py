"""Test the GUI helper (machine.py) and C client --machine mode over real TCP.

Role:   Verifies the GUI-to-C text protocol without opening a Qt window:
        1. test_chunks() checks split UTF-8 text and size validation in Python.
        2. test_machine() sends quoted/escaped commands through the compiled C
           client in --machine mode and checks decoded replies, Unicode values,
           queue events, and that passwords never appear in output.
Run:    python3 tests/integration/ui_integration_test.py <server> <client>
"""
from pathlib import Path
import subprocess
import sys
import tempfile

from integration_test import ServerCtx

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "client/gui"))
from machine import Decoder, encode_command  # noqa: E402


def test_chunks():
    """Decoder must handle every possible split point and reject oversized/bad commands."""
    sample = ('RES 1 200\n  name=  Phòng A  \n\nCONNECTED\n'
              'EVT NEW_BID\n  amount=120000\n\nRES 3 409\n  msg=too_low\n\n').encode()
    expected = [("RES", 1, 200, {"name": "  Phòng A  "}),
                ("EVT", "NEW_BID", None, {"amount": "120000"}),
                ("RES", 3, 409, {"msg": "too_low"})]
    for i in range(len(sample) + 1):
        decoder = Decoder()
        assert list(decoder.feed(sample[:i])) + list(decoder.feed(sample[i:])) == expected
        assert not decoder.buffer
    for invalid in ["\0", "ấ" * 171]:
        try:
            encode_command("ROOM_CREATE", {"name": invalid})
        except ValueError:
            continue
        raise AssertionError("Invalid value reached the C client")


def test_machine(binary, port):
    """Drive the compiled C client in --machine mode with quoted and escaped values."""
    account = {"username": "gui_test", "password": 'Pass "quotes" \\ 123'}
    name = ' Phòng "A" = \\n '
    description = "Line one\nLine two\t\\x41"
    commands = [
        ("PING", {}), ("REGISTER", account), ("LOGIN", account),
        ("ROOM_CREATE", {"name": name, "description": description, "password": ""}),
        ("ROOM_INFO", {"room_id": 1}),
        ("ITEM_CREATE", {"name": name, "description": description, "start_price": 10000,
                         "buy_now_price": 60000, "duration_sec": 60, "scheduled_start": 4102444800}),
        ("ITEM_LIST", {"status": "upcoming"}), ("ROOM_LEAVE", {}), ("LOGOUT", {}),
    ]
    data = b"".join(encode_command(cmd, fields) for cmd, fields in commands)
    result = subprocess.run([binary, "127.0.0.1", str(port), "--machine"],
                            input=data, capture_output=True, timeout=10, check=True)
    assert not result.stderr, result.stderr
    decoder = Decoder()
    frames = list(decoder.feed(result.stdout))
    assert not decoder.buffer
    replies = [(seq, code, fields) for kind, seq, code, fields in frames if kind == "RES"]
    assert [(s, c) for s, c, _ in replies] == [(i+1, 200) for i in range(len(commands))]
    assert replies[4][2]["name"] == name
    assert replies[4][2]["description"] == description
    assert replies[6][2]["item_0_description"] == description
    assert any(f[:2] == ("EVT", "QUEUE_UPDATED") for f in frames)
    assert account["password"].encode() not in result.stdout


if __name__ == "__main__":
    test_chunks()
    with tempfile.TemporaryDirectory() as tmp:
        with ServerCtx("--db", Path(tmp) / "machine.db") as server:
            test_machine(sys.argv[2], server.port)
    print("GUI transport passed: split frames, escaping, Unicode, replies and events")
