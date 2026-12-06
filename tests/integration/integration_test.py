#!/usr/bin/env python3
"""Integration tests for the server core, over real TCP sockets.

Runs against the stub modules in server/stub (LOGIN, WHOAMI, ROOM_JOIN, BID, ECHO, ...).
Each test starts its own server on a free port, so tests cannot affect each other.

    python3 tests/integration/integration_test.py [path/to/auction_server] [name-filter]
"""
import os
import re
import signal
import socket
import struct
import subprocess
import sys
import tempfile
import time
import traceback

BIN = sys.argv[1] if len(sys.argv) > 1 else "build/auction_server"
ONLY = sys.argv[2] if len(sys.argv) > 2 else ""


# ---- protocol helpers (an independent implementation, on purpose) ----------

def esc(v):
    return v.replace("\\", "\\\\").replace("\n", "\\n")


def unesc(v):
    out, i = [], 0
    while i < len(v):
        if v[i] == "\\":
            i += 1
            out.append("\n" if v[i] == "n" else v[i])
        else:
            out.append(v[i])
        i += 1
    return "".join(out)


def frame(payload):
    if isinstance(payload, str):
        payload = payload.encode()
    return struct.pack(">I", len(payload)) + payload


def parse(payload):
    """-> (header_tokens, {key: value})"""
    lines = payload.decode().split("\n")
    fields = {}
    for ln in lines[1:]:
        k, v = ln.split("=", 1)
        fields[k] = unesc(v)
    return lines[0].split(" "), fields


class Closed(Exception):
    pass


class Cli:
    def __init__(self, port, timeout=3.0):
        self.s = socket.create_connection(("127.0.0.1", port), timeout=timeout)
        self.s.settimeout(timeout)
        self.buf = b""
        self.seq = 0
        self.events = []          # (name, fields) received while waiting for something else

    def close(self):
        try:
            self.s.close()
        except OSError:
            pass

    def send(self, data):
        self.s.sendall(data)

    def _fill(self, n):
        while len(self.buf) < n:
            chunk = self.s.recv(65536)
            if not chunk:
                raise Closed()
            self.buf += chunk

    def recv_frame(self):
        self._fill(4)
        n = struct.unpack(">I", self.buf[:4])[0]
        self._fill(4 + n)
        payload = self.buf[4:4 + n]
        self.buf = self.buf[4 + n:]
        return payload

    def recv_msg(self):
        return parse(self.recv_frame())

    def request(self, cmd, **fields):
        """Send CMD and return (code, fields) of its RES; events seen on the way are kept."""
        self.seq += 1
        seq = self.seq
        text = "%s %d" % (cmd, seq) + "".join("\n%s=%s" % (k, esc(str(v))) for k, v in fields.items())
        self.send(frame(text))
        return self.wait_res(seq)

    def wait_res(self, seq):
        while True:
            hdr, f = self.recv_msg()
            if hdr[0] == "EVT":
                self.events.append((hdr[1], f))
            elif hdr[0] == "RES" and int(hdr[1]) == seq:
                return int(hdr[2]), f
            else:
                raise AssertionError("unexpected message %r" % (hdr,))

    def wait_event(self, name, timeout=2.0):
        end = time.time() + timeout
        while True:
            for i, (n, f) in enumerate(self.events):
                if n == name:
                    del self.events[i]
                    return f
            self.s.settimeout(max(0.05, end - time.time()))
            hdr, f = self.recv_msg()
            if hdr[0] == "EVT":
                self.events.append((hdr[1], f))
            if time.time() > end:
                raise AssertionError("no %s event" % name)

    def expect_closed(self, within=3.0):
        """Wait for the server to close the connection (EOF or reset)."""
        end = time.time() + within
        self.s.settimeout(within)
        try:
            while time.time() < end:
                data = self.s.recv(65536)
                if not data:
                    return time.time() - (end - within)
        except (ConnectionResetError, BrokenPipeError):
            return time.time() - (end - within)
        except socket.timeout:
            pass
        raise AssertionError("connection was not closed")

    def login(self, name, password="pw"):
        code, f = self.request("LOGIN", username=name, password=password)
        assert code == 200, (code, f)
        return f


class Server:
    def __init__(self, *extra, debug=True):
        s = socket.socket()
        s.bind(("127.0.0.1", 0))
        self.port = s.getsockname()[1]
        s.close()
        self.dir = tempfile.mkdtemp(prefix="auction-test-")
        self.logfile = os.path.join(self.dir, "server.log")
        args = [BIN, "--port", str(self.port), "--log", self.logfile,
                "--log-level", "debug" if debug else "info", *map(str, extra)]
        self.p = subprocess.Popen(args, stderr=subprocess.PIPE)
        end = time.time() + 5
        while True:
            try:
                socket.create_connection(("127.0.0.1", self.port), timeout=0.2).close()
                break
            except OSError:
                if self.p.poll() is not None or time.time() > end:
                    raise RuntimeError("server did not start: %r" % self.p.stderr.read())
                time.sleep(0.02)

    def client(self, **kw):
        return Cli(self.port, **kw)

    def log(self):
        with open(self.logfile) as f:
            return f.read()

    def stop(self):
        """SIGTERM and return the exit code (non-zero also when a sanitizer complained)."""
        if self.p.poll() is None:
            self.p.send_signal(signal.SIGTERM)
        try:
            rc = self.p.wait(timeout=5)
        except subprocess.TimeoutExpired:
            self.p.kill()
            raise AssertionError("server did not stop on SIGTERM")
        err = self.p.stderr.read().decode()
        assert rc == 0 and "Sanitizer" not in err and "runtime error" not in err, (rc, err)
        return rc

    def kill(self):
        if self.p.poll() is None:
            self.p.kill()
            self.p.wait()
        self.p.stderr.close()


class ServerCtx:
    def __init__(self, *a, **kw):
        self.srv = Server(*a, **kw)

    def __enter__(self):
        return self.srv

    def __exit__(self, et, ev, tb):
        if et is None:
            try:
                self.srv.stop()
            finally:
                self.srv.kill()
        else:
            self.srv.kill()


# ---- tests ------------------------------------------------------------------

def test_ping_and_shutdown():
    with ServerCtx() as srv:
        c = srv.client()
        code, f = c.request("PING")
        assert code == 200
        assert abs(int(f["server_time"]) - time.time() * 1000) < 5000
        c.close()
    log = srv.log()
    assert re.search(r"INFO  start port=%d" % srv.port, log)
    assert "stopped exit=0" in log


def test_fragmented_frame():
    """The frame arrives one byte at a time, with pauses; the server must wait for all of it."""
    with ServerCtx() as srv:
        c = srv.client()
        data = frame("ECHO 7\ntext=hello")
        for i in range(len(data)):
            c.send(data[i:i + 1])
            if i % 5 == 0:
                time.sleep(0.005)
        hdr, f = c.recv_msg()
        assert hdr == ["RES", "7", "200"] and f["text"] == "hello"
        c.close()


def test_several_frames_in_one_send():
    with ServerCtx() as srv:
        c = srv.client()
        c.send(b"".join(frame("ECHO %d\ntext=m%d" % (i, i)) for i in range(1, 51)))
        for i in range(1, 51):
            hdr, f = c.recv_msg()
            assert hdr == ["RES", str(i), "200"] and f["text"] == "m%d" % i, (i, hdr)
        c.close()


def test_frame_split_inside_header_and_glued_to_next():
    with ServerCtx() as srv:
        c = srv.client()
        a, b = frame("ECHO 1\ntext=aa"), frame("ECHO 2\ntext=bb")
        data = a + b
        c.send(data[:2])
        time.sleep(0.05)
        c.send(data[2:len(a) + 3])          # rest of the first frame + 3 bytes of the second header+
        time.sleep(0.05)
        c.send(data[len(a) + 3:])
        assert c.recv_msg()[0] == ["RES", "1", "200"]
        assert c.recv_msg()[0] == ["RES", "2", "200"]
        c.close()


def test_error_codes_without_login():
    with ServerCtx() as srv:
        c = srv.client()
        assert c.request("NOSUCHCMD")[0] == 400
        assert c.request("WHOAMI")[0] == 401
        assert c.request("BID", amount=5)[0] == 401
        assert c.request("PING")[0] == 200            # connection still fine
        c.login("alice")
        code, f = c.request("BID", amount=5)
        assert code == 409 and f["msg"] == "not_in_room"
        assert c.request("ROOM_JOIN", room=3)[0] == 200
        assert c.request("BID", amount=5)[0] == 200
        c.close()


def test_malformed_request_with_seq_gets_400_and_stays_open():
    with ServerCtx() as srv:
        c = srv.client()
        c.send(frame("ECHO 5\nno_equals_sign"))
        hdr, f = c.recv_msg()
        assert hdr == ["RES", "5", "400"], hdr
        c.send(frame("ECHO 6\ntext=bad\\q"))          # bad escape
        assert c.recv_msg()[0] == ["RES", "6", "400"]
        c.send(frame("lowercase 8"))
        assert c.recv_msg()[0] == ["RES", "8", "400"]
        assert c.request("PING")[0] == 200
        c.close()


def test_unusable_message_closes_connection():
    for bad in [b"garbage without seq", b"RES 1 200", b"EVT X", b"\n", b"PING x"]:
        with ServerCtx() as srv:
            c = srv.client()
            c.send(frame(bad))
            c.expect_closed()
            c.close()
            assert "protocol_error" in srv.log(), bad


def test_bad_frame_lengths_close_connection():
    cases = {
        "zero": struct.pack(">I", 0),
        "too_big": struct.pack(">I", 65537),
        "huge": struct.pack(">I", 0xFFFFFFFF),
        "text_instead_of_frames": b"GET / HTTP/1.1\r\n\r\n",
    }
    for name, data in cases.items():
        with ServerCtx() as srv:
            c = srv.client()
            c.send(data)                               # only the 4 header bytes are needed to decide
            c.expect_closed()
            c.close()
            log = srv.log()
            assert "protocol_error" in log and "reason=" in log, name
            if name == "too_big":
                assert "frame_too_big" in log
            # the server is still alive for others
            d = srv.client()
            assert d.request("PING")[0] == 200
            d.close()


def test_max_size_frame_accepted():
    with ServerCtx() as srv:
        c = srv.client()
        head = "ECHO 1\ntext="
        text = "x" * (32768 - len(head) - 1)           # reply holds the text twice -> stays below 64 KiB
        c.send(frame(head + text))
        hdr, f = c.recv_msg()
        assert hdr == ["RES", "1", "200"] and f["text"] == text and f["again"] == text
        # a request of exactly 65536 payload bytes is accepted (answered with 500: the reply is too big)
        c.send(frame("ECHO 2\ntext=" + "y" * (65536 - len("ECHO 2\ntext="))))
        assert c.recv_msg()[0] == ["RES", "2", "500"]
        assert c.request("PING")[0] == 200
        c.close()


def test_escaping_round_trip():
    with ServerCtx() as srv:
        c = srv.client()
        for text in ["plain", "line1\nline2", "back\\slash", "\\n literal", "\n", "\\", "a\\\nb", "", "tiếng Việt ✓ =x="]:
            code, f = c.request("ECHO", text=text)
            assert code == 200 and f["text"] == text and f["again"] == text, text
        c.close()


def test_handler_without_reply_gets_500():
    with ServerCtx() as srv:
        c = srv.client()
        code, f = c.request("NOREPLY")
        assert code == 500
        assert c.request("PING")[0] == 200
        c.close()
    assert "handler_no_reply" in srv.log()


def test_reply_too_big_gets_500():
    with ServerCtx() as srv:
        c = srv.client()
        code, f = c.request("ECHO", text="z" * 40000)    # reply would carry it twice: > 64 KiB
        assert code == 500
        assert c.request("PING")[0] == 200
        c.close()
    assert "reply_failed" in srv.log()


def test_login_and_whoami_and_logout():
    with ServerCtx() as srv:
        c = srv.client()
        assert c.request("LOGIN", username="bob", password="wrong")[0] == 403
        f = c.login("bob")
        assert re.fullmatch(r"[0-9a-f]{32}", f["token"]) and int(f["user_id"]) > 0
        code, w = c.request("WHOAMI")
        assert code == 200 and w["username"] == "bob" and w["room"] == "0"
        assert c.request("ROOM_JOIN", room=9)[0] == 200
        assert c.request("WHOAMI")[1]["room"] == "9"
        assert c.request("LOGIN", username="bob", password="pw")[0] == 409   # already logged in here
        assert c.request("LOGOUT")[0] == 200
        assert c.request("WHOAMI")[0] == 401
        f2 = c.login("carol")                            # same connection, other account
        assert f2["token"] != f["token"]
        assert c.request("WHOAMI")[1]["room"] == "0"     # room was reset by the logout
        c.close()
    log = srv.log()
    assert "session_end" in log and "reason=logout" in log
    assert f["token"] not in log and f2["token"] not in log       # tokens never logged
    assert "password" not in log


def test_duplicate_login_rejects_the_new_session():
    with ServerCtx() as srv:
        a, b = srv.client(), srv.client()
        a.login("dave")
        code, f = b.request("LOGIN", username="dave", password="pw")
        assert code == 409 and f["msg"] == "already_logged_in"
        assert a.request("WHOAMI")[0] == 200             # the first session was not touched
        assert b.request("WHOAMI")[0] == 401             # the second one has none
        b.login("erin")                                  # but can log in as somebody else
        a.close()                                        # first one leaves ...
        time.sleep(0.2)
        b2 = srv.client()
        b2.login("dave")                                 # ... and the account is free again
        b.close()
        b2.close()


def test_account_free_after_disconnect_races():
    """Reconnect immediately after dropping the connection many times: never stuck, never two sessions."""
    with ServerCtx() as srv:
        for _ in range(30):
            c = srv.client()
            c.login("frank")
            c.close()
            for attempt in range(50):                    # the close is noticed within a loop turn
                d = srv.client()
                code, _ = d.request("LOGIN", username="frank", password="pw")
                if code == 200:
                    d.close()
                    break
                assert code == 409
                d.close()
                time.sleep(0.01)
            else:
                raise AssertionError("account stayed locked")


def test_events_reach_only_the_room():
    with ServerCtx() as srv:
        a, b, c, d = (srv.client() for _ in range(4))
        for cli, name in ((a, "ann"), (b, "ben"), (c, "cat"), (d, "dan")):
            cli.login(name)
        assert a.request("ROOM_JOIN", room=1)[0] == 200
        assert b.request("ROOM_JOIN", room=1)[0] == 200
        assert c.request("ROOM_JOIN", room=2)[0] == 200
        # d is logged in but in no room
        f = a.wait_event("USER_JOINED")
        assert f == {"user": "ben", "room": "1"}
        code, r = b.request("BID", amount=1500)
        assert code == 200 and r["amount"] == "1500"
        for cli in (a, b):                                # bidder included
            assert cli.wait_event("NEW_BID") == {"user": "ben", "amount": "1500"}
        time.sleep(0.2)
        for cli in (c, d):
            cli.s.settimeout(0.1)
            try:
                cli.recv_frame()
                raise AssertionError("event leaked to another room")
            except socket.timeout:
                pass
        for cli in (a, b, c, d):
            cli.close()


def test_reply_is_not_corrupted_by_event_traffic():
    """Many bids from several clients while each also receives everyone's events: frames stay whole."""
    with ServerCtx() as srv:
        clients = [srv.client(timeout=10) for _ in range(5)]
        for i, c in enumerate(clients):
            c.login("u%d" % i)
            c.request("ROOM_JOIN", room=5)
        for rnd in range(40):
            for c in clients:
                c.seq += 1
                c.send(frame("BID %d\namount=%d" % (c.seq, rnd + 1)))
        for c in clients:
            got_res = 0
            got_evt = 0
            while got_res < 40 or got_evt < 5 * 40:
                hdr, f = c.recv_msg()
                if hdr[0] == "RES":
                    assert hdr[2] == "200"
                    got_res += 1
                else:
                    assert hdr[1] in ("NEW_BID", "USER_JOINED"), hdr
                    got_evt += hdr[1] == "NEW_BID"
        for c in clients:
            c.close()


def test_peer_disconnect_ends_session_and_leaves_room():
    with ServerCtx() as srv:
        a, b = srv.client(), srv.client()
        a.login("gus")
        a.request("ROOM_JOIN", room=4)
        b.login("hal")
        b.request("ROOM_JOIN", room=4)
        a.close()
        time.sleep(0.2)
        # b alone in room 4 now: a bid reaches only b (and nothing crashes)
        assert b.request("BID", amount=9)[0] == 200
        assert b.wait_event("NEW_BID")["amount"] == "9"
        b.close()
    log = srv.log()
    assert re.search(r"stub_session_end .*room=4 reason=disconnect", log)


def test_kickme_closes_after_reply():
    with ServerCtx() as srv:
        c = srv.client()
        assert c.request("KICKME")[0] == 200
        c.expect_closed()
        c.close()


def test_heartbeat_timeout_and_ping_keeps_alive():
    with ServerCtx("--heartbeat-timeout-ms", 600, "--sweep-ms", 100, "--login-deadline-ms", 60000) as srv:
        idle, alive = srv.client(), srv.client()
        idle.login("ivy")
        alive.login("jon")
        t0 = time.time()
        while time.time() - t0 < 1.8:                    # jon pings every 200 ms
            assert alive.request("PING")[0] == 200
            time.sleep(0.2)
        waited = idle.expect_closed(within=1.0)          # ivy has been silent for ~1.8 s already
        assert alive.request("WHOAMI")[0] == 200
        alive.close()
        idle.close()
    log = srv.log()
    assert "heartbeat_timeout" in log and re.search(r"stub_session_end .*reason=timeout", log)


def test_login_deadline():
    with ServerCtx("--login-deadline-ms", 500, "--sweep-ms", 100, "--heartbeat-timeout-ms", 60000) as srv:
        lazy, quick = srv.client(), srv.client()
        quick.login("kim")
        t = lazy.expect_closed(within=2.0)
        assert 0.4 < t < 1.5, t                         # not instantly, and within deadline + sweep slack
        assert quick.request("PING")[0] == 200            # logged-in clients are not subject to the deadline
        # after LOGOUT a fresh deadline starts
        quick.request("LOGOUT")
        quick.expect_closed(within=2.0)
        quick.close()
        lazy.close()
    assert "login_deadline" in srv.log()


def test_many_clients():
    with ServerCtx() as srv:
        clients = [srv.client(timeout=10) for _ in range(200)]
        for i, c in enumerate(clients):
            c.seq += 1
            c.send(frame("PING %d" % c.seq))
        for c in clients:
            assert c.recv_msg()[0][:3] == ["RES", "1", "200"]
        for i, c in enumerate(clients[:100]):
            c.login("m%d" % i)
        for c in clients:
            c.close()
        time.sleep(0.3)
        c = srv.client()
        assert c.request("PING")[0] == 200
        c.close()
    log = srv.log()
    # 200 + 1 test clients, plus the connection the harness uses to see that the server is up
    assert log.count(" connect ") == 202 and log.count(" disconnect ") == 202, (log.count(" connect "), log.count(" disconnect "))


def test_client_limit():
    """Over MAX_CLIENTS (1024) connections: the extra ones are refused, the others keep working."""
    with ServerCtx() as srv:
        socks = []
        for _ in range(1040):
            socks.append(srv.client(timeout=5))
        time.sleep(0.5)
        alive = refused = 0
        for c in socks:
            c.s.settimeout(0.3)
            try:
                c.send(frame("PING 1"))
                c.recv_msg()
                alive += 1
            except (Closed, ConnectionResetError, BrokenPipeError):
                refused += 1
        assert alive == 1024 and refused == 16, (alive, refused)
        for c in socks:
            c.close()
        time.sleep(0.5)
        c = srv.client()
        assert c.request("PING")[0] == 200                # slots are free again
        c.close()
    assert "reject_full" in srv.log()


def test_slow_consumer_is_dropped_and_others_unaffected():
    with ServerCtx() as srv:
        healthy = srv.client(timeout=10)
        healthy.login("nia")
        slow = srv.client(timeout=10)
        slow.s.setsockopt(socket.SOL_SOCKET, socket.SO_RCVBUF, 4096)
        text = "q" * 30000                               # each reply: ~60 KB
        data = frame("ECHO 1\ntext=%s" % text)
        closed = False
        try:
            for _ in range(400):                         # ~24 MB of replies requested, none read
                slow.send(data)
                time.sleep(0.001)
        except (BrokenPipeError, ConnectionResetError, socket.timeout):
            closed = True
        time.sleep(0.3)
        log = srv.log()
        assert "slow_consumer" in log or closed, "slow client was not dropped"
        assert "reason=slow_consumer" in log
        t0 = time.time()
        assert healthy.request("PING")[0] == 200
        assert time.time() - t0 < 1.0
        slow.close()
        healthy.close()


def test_client_that_never_reads_and_hangs_up_does_not_crash_server():
    with ServerCtx() as srv:
        for _ in range(20):
            c = srv.client()
            c.s.setsockopt(socket.SOL_SOCKET, socket.SO_LINGER, struct.pack("ii", 1, 0))   # RST on close
            c.send(frame("ECHO 1\ntext=" + "w" * 20000) * 5)
            c.close()
        d = srv.client()
        assert d.request("PING")[0] == 200
        d.close()


def test_log_cannot_be_forged_by_client_data():
    with ServerCtx() as srv:
        c = srv.client()
        c.login("x\nERROR forged event=1")                # newline and spaces inside a username
        c.request("ECHO", text="a\nWARN also forged")
        c.close()
    line = re.compile(r"^\d{4}-\d\d-\d\dT\d\d:\d\d:\d\d\.\d{3}Z (DEBUG|INFO |WARN |ERROR) [a-z_]+ \S")
    for ln in srv.log().splitlines():
        assert line.match(ln), repr(ln)
        assert not re.match(r"^\S+ \S+ forged", ln)
    assert "session_start" in srv.log()


def test_sighup_reopens_log():
    with ServerCtx() as srv:
        c = srv.client()
        c.request("PING")
        os.rename(srv.logfile, srv.logfile + ".1")
        srv.p.send_signal(signal.SIGHUP)
        time.sleep(0.2)
        c.request("PING")
        c.close()
        time.sleep(0.1)
        assert "cmd=PING" in open(srv.logfile + ".1").read()
        assert "log_reopened" in open(srv.logfile).read()
        assert "cmd=PING" in open(srv.logfile).read()


def test_shutdown_with_clients_connected():
    srv = Server()
    try:
        a, b = srv.client(), srv.client()
        a.login("oli")
        a.request("ROOM_JOIN", room=2)
        srv.stop()
        a.expect_closed(1.0)
        b.expect_closed(1.0)
    finally:
        srv.kill()
    log = srv.log()
    assert "reason=shutdown" in log and "stub_shutdown" in log
    assert re.search(r"stub_session_end .*reason=shutdown", log)


def test_port_in_use_fails_cleanly():
    with ServerCtx() as srv:
        p = subprocess.run([BIN, "--port", str(srv.port), "--log", os.path.join(srv.dir, "x.log")],
                           capture_output=True, timeout=5)
        assert p.returncode == 1
        assert b"Sanitizer" not in p.stderr


def test_bad_command_line():
    for args in (["--port", "0"], ["--port", "70000"], ["--bogus", "1"], ["--port"], ["--log-level", "loud"]):
        p = subprocess.run([BIN, *args], capture_output=True, timeout=5)
        assert p.returncode == 2, args


# ---- runner -----------------------------------------------------------------

def main():
    tests = [(n, f) for n, f in sorted(globals().items()) if n.startswith("test_") and ONLY in n]
    failed = []
    for name, fn in tests:
        t0 = time.time()
        try:
            fn()
            print("  ok    %-58s %.2fs" % (name, time.time() - t0))
        except Exception:
            failed.append(name)
            print("  FAIL  %s" % name)
            traceback.print_exc()
    print("\n%d tests, %d failed" % (len(tests), len(failed)))
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
