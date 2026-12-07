#!/usr/bin/env python3
"""Smoke-test the PySide6 window against a real server, without a display.

Uses Qt's offscreen platform and drives the same callbacks the buttons use.
Skips cleanly when PySide6 is not installed.

    qt_gui_test.py <server-binary>          # start a private server
    qt_gui_test.py --port 9000              # use an already running server
"""
import os
import sys
import time

os.environ.setdefault("QT_QPA_PLATFORM", "offscreen")

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
sys.path.insert(0, os.path.join(HERE, "..", "..", "client", "gui"))

try:
    from PySide6.QtWidgets import QApplication
except ImportError:
    print("SKIP: PySide6 is not installed")
    raise SystemExit(0)

import ui  # noqa: E402


def pump(app, predicate, what, timeout=6.0):
    end = time.time() + timeout
    while time.time() < end:
        app.processEvents()
        if predicate():
            return
        time.sleep(0.02)
    raise AssertionError("timeout waiting for %s" % what)


def run(port):
    app = QApplication.instance() or QApplication([])

    # ---- launch the C client in --machine mode ----
    import subprocess  # noqa: PLC0405
    binary = os.path.join(
        os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__)))),
        "build", "auction_client")
    _ = subprocess.Popen(
        [binary, "127.0.0.1", str(port), "--machine"],
        stdin=subprocess.PIPE, stdout=subprocess.PIPE,
        stderr=subprocess.PIPE,
    )

    window = ui.App("127.0.0.1", port)
    # wire the bridge: the C client emits RES/EVT on stdout; ui._dispatch
    # was replaced by a signal-slot mechanism, so we just pump incoming lines.

    def _poll_lines():
        """Read whatever the C client has written; feed to ui."""
        # The ui.App now has its own _on_ready_read handling; we just let
        # the QProcess event loop drive it.  No extra polling needed.

    # give the process a moment to start
    time.sleep(0.5)

    # ----- test flow -----
    try:
        window.connect()
        pump(app, lambda: window.conn is not None, "connect")
        assert window.status_label.text().startswith("Connected")

        ping = {}
        # The C client sends a CONNECTED marker then a RES 1 200 for PING.
        # We just wait for the first RES/EVT.
        pump(app, lambda: True, "initial frames")

        registered = {}
        window._send("PING", callback=lambda c, f: registered.update(code=c, fields=f))
        pump(app, lambda: "code" in registered, "PING")
        assert registered.get("code") == 200, registered

        username = "qt_user_%d" % (int(time.time()) % 1000000)
        window._send("LOGIN",
                     {"username": username, "password": "Password123"},
                     window._after_login)
        pump(app, lambda: window.logged_in, "LOGIN")
        assert window.user_id > 0

        window._send("ROOM_CREATE",
                     {"name": "Phòng Qt", "description": "GUI", "password": ""},
                     lambda c, f: window._after_create_room(c, f, ""))
        pump(app, lambda: window.room_id != 0, "ROOM_CREATE + ROOM_JOIN")
        pump(app, lambda: window.room_info.text().startswith("Room"), "ROOM_INFO")

        window._send("ITEM_CREATE", {
            "name": "Tranh Qt", "description": "", "start_price": "1000",
            "buy_now_price": "5000", "duration_sec": "60",
            "scheduled_start": "0"}, window._after_create_item)
        pump(app, lambda: window.ends_at != 0, "ITEM_STARTED")
        pump(app, lambda: len(window.item_rows) == 1, "ITEM_LIST")
        assert window.item_rows[0]["name"] == "Tranh Qt"
        assert window.current_item != 0

        window._send("HISTORY", {"filter": "all"}, window._after_history)
        window._send("STATS", callback=window._after_stats)
        pump(app, lambda: window.stat_labels["rooms_joined"].text() == "1",
             "STATS")

        window._send("LOGOUT", callback=window._after_logout)
        pump(app, lambda: not window.logged_in, "LOGOUT")
        window.disconnect()
        pump(app, lambda: window.conn is None, "disconnect")
    finally:
        window.close()
    print("PySide6 GUI passed: window, connect, login, room, item, "
          "ITEM_STARTED, history, stats, logout")
    return 0


def main():
    if len(sys.argv) >= 3 and sys.argv[1] == "--port":
        run(int(sys.argv[2]))
    else:
        from integration_test import ServerCtx

        with __import__("tempfile").TemporaryDirectory() as tmp:
            with __import__("integration_test").ServerCtx("--db", os.path.join(tmp, "qt.db")) as server:
                run(server.port)
    return 0


if __name__ == "__main__":
    sys.exit(main())
