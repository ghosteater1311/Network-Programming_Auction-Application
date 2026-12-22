"""Drive two offscreen Qt windows through the real C clients and server.

Role:   Full end-to-end GUI test without a display: opens Seller and Buyer
        windows, starts real C clients, and checks the whole demo flow
        (accounts, private room, roles, items, bid, Buy Now, timers, history,
        statistics, kick, password change, logout, reconnect, and room closure).
Input:  Server binary + client binary (or --port for an already running server).
Output: prints "Qt passed: ..." or "SKIP" if PySide6 is not installed.

    qt_gui_test.py <server-binary> <client-binary>
    qt_gui_test.py --port 9000 <client-binary>   # isolated running server
"""
import os
from pathlib import Path
import sys
import tempfile
import time
from unittest.mock import patch

os.environ.setdefault("QT_QPA_PLATFORM", "offscreen")
sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "client/gui"))

try:
    from PySide6.QtCore import QTimer
    from PySide6.QtWidgets import QApplication, QLineEdit, QMessageBox, QTableWidget
except ModuleNotFoundError as exc:
    if exc.name != "PySide6":
        raise
    print("SKIP: PySide6 is not installed")
    raise SystemExit(0)

import ui  # noqa: E402


def run(port, client, db_path=None):
    """Create Seller and Buyer windows, run every GUI step, and assert UI state.

    Helpers: wait() processes Qt events until a condition is true; form() clicks
    a button and fills the popup dialog; log() reads the Activity text.
    """
    app = QApplication.instance() or QApplication([])
    seller, buyer = [ui.App("127.0.0.1", port, client) for _ in range(2)]
    errors = []
    original_hook = sys.excepthook
    sys.excepthook = lambda kind, exc, tb: errors.append(exc)

    def wait(done, action, seconds=6):
        end = time.monotonic() + seconds
        while time.monotonic() < end:
            app.processEvents()
            if errors:
                raise errors[0]
            if done():
                return
            time.sleep(0.01)
        raise AssertionError((action, seller.log_view.toPlainText(), buyer.log_view.toPlainText()))

    def form(window, button, fields):
        assert window.buttons[button].isEnabled(), button

        def fill():
            dialog = app.activeModalWidget()
            try:
                edits = dialog.findChildren(QLineEdit)
                assert len(edits) == len(fields), button
                for edit, value in zip(edits, fields.values()):
                    edit.setText(value)
                dialog.accept()
            finally:
                if dialog and dialog.isVisible():
                    dialog.reject()

        QTimer.singleShot(0, fill)
        window.buttons[button].click()
        if errors:
            raise errors[0]

    def log(window):
        return window.log_view.toPlainText()

    def idle():
        return not seller.pending and not buyer.pending

    suffix = str(time.time_ns())
    password = 'Testing "space" \\ 123'
    room_password = "secret room"
    try:
        for user, window in (("seller", seller), ("buyer", buyer)):
            window.show()
            window.connect_btn.click()
            wait(lambda: window.connected, "connect")
            credentials = dict(username=user + suffix, password=password)
            form(window, "Register", credentials)
            wait(lambda: "Registered" in log(window), "register")
            form(window, "Log in", credentials)
            wait(lambda: window.logged_in and idle(), "login")
        form(seller, "Create room", dict(name="Phòng Qt", description="Private", password=room_password))
        wait(lambda: seller.room_id and idle(), "create and auto-join")
        assert seller.owner_id == seller.user_id and seller.buttons["New item"].isEnabled()
        assert not seller.buttons["Create room"].isEnabled()
        assert "1 member" in seller.room_info.text()

        buyer.buttons["Refresh"].click()
        wait(lambda: buyer.room_rows and idle(), "room list")
        buyer.rooms_table.selectRow(0)
        form(buyer, "Join selected", {"password": "wrong"})
        wait(lambda: "403" in log(buyer), "wrong password")
        assert not buyer.room_id
        form(buyer, "Join selected", {"password": room_password})
        wait(lambda: buyer.room_id == seller.room_id and "2 members" in seller.room_info.text()
             and idle(), "join and live membership")
        assert not buyer.buttons["New item"].isEnabled()
        assert not buyer.buttons["Kick user id..."].isEnabled()
        item = dict(name='Máy ảnh "A"', description="Camera \\ 1", start_price="100000",
                    buy_now_price="500000", duration_sec="60", scheduled_start="4102444800")
        form(seller, "New item", item)
        wait(lambda: buyer.item_rows and seller.item_rows and idle(), "queued item")
        assert buyer.item_rows[0]["name"] == item["name"]
        assert buyer.item_rows[0]["description"] == item["description"]
        form(buyer, "Search...", dict(q="Camera", start="0", end="0"))
        wait(lambda: app.activeModalWidget() is not None, "search results")
        result = app.activeModalWidget()
        assert result.findChild(QTableWidget).item(0, 2).text() == item["name"]
        result.accept()
        seller.items_table.selectRow(0)
        assert seller.buttons["Delete item"].isEnabled()
        with patch.object(QMessageBox, "question", return_value=QMessageBox.Yes):
            seller.buttons["Delete item"].click()
        wait(lambda: not buyer.item_rows and not seller.item_rows and idle(), "delete")
        form(seller, "New item", dict(item, scheduled_start="0", duration_sec="20"))
        wait(lambda: buyer.current_item and seller.current_item and idle()
             and buyer.buttons["Bid"].isEnabled(), "start")
        assert seller.ends_at == buyer.ends_at and buyer.clock_label.text()
        assert not seller.buttons["Bid"].isEnabled()
        assert not seller.buttons["Buy Now"].isEnabled()
        assert not seller.buttons["Delete item"].isEnabled()

        buyer.buttons["Leave room"].click()
        wait(lambda: not buyer.room_id and idle(), "leave")
        assert buyer.clock_label.text() == "" and not buyer.item_rows
        buyer.rooms_table.selectRow(0)
        form(buyer, "Join selected", {"password": room_password})
        wait(lambda: buyer.ends_at == seller.ends_at and buyer.buttons["Bid"].isEnabled()
             and idle(), "join during auction")
        seller.buttons["Leave room"].click()
        wait(lambda: not seller.room_id and buyer.room_timer.isVisible() and idle(), "seller away")
        assert buyer.buttons["Buy Now"].isEnabled() and buyer.buttons["Bid"].isEnabled()
        assert "Bids and Buy Now still count" in buyer.room_timer.text()
        before = buyer.ends_at
        buyer.amount_edit.setText("105000")
        buyer.buttons["Bid"].click()
        wait(lambda: "BID failed (409)" in log(buyer), "low bid")
        assert buyer.item_rows[0]["current_price"] == "100000"
        buyer.amount_edit.setText("150000")
        buyer.buttons["Bid"].click()
        wait(lambda: "Bid accepted" in log(buyer) and "150,000" in buyer.auction_label.text()
             and idle(), "accepted bid while seller is away")
        seller.rooms_table.selectRow(0)
        form(seller, "Join selected", {"password": room_password})
        wait(lambda: seller.current_item and not buyer.room_timer.isVisible() and idle(), "seller back")
        assert seller.ends_at == buyer.ends_at > before
        assert seller.item_rows[0]["current_price"] == "150000"
        with patch.object(QMessageBox, "question", return_value=QMessageBox.Yes):
            buyer.buttons["Buy Now"].click()
        wait(lambda: "sold to" in log(seller) and "sold to" in log(buyer) and idle(), "sale")
        assert buyer.current_item == seller.current_item == 0
        assert buyer.clock_label.text() == ""
        buyer.tabs.setCurrentIndex(2)
        buyer.filter_box.setCurrentText("won")
        wait(lambda: buyer.stat_labels["items_won"].text() == "1" and idle(), "history and stats")
        assert buyer.history_table.item(0, 1).text() == item["name"]
        assert buyer.history_table.item(0, 3).text() == "500,000"

        form(seller, "New item", dict(item, name="No bids", scheduled_start="0", duration_sec="2"))
        wait(lambda: "ended without a bid" in log(buyer) and "ended without a bid" in log(seller)
             and idle(), "expiry without bids")
        assert seller.current_item == buyer.current_item == 0
        form(seller, "Kick user id...", {"target_user_id": str(buyer.user_id)})
        wait(lambda: not buyer.room_id and "removed" in log(buyer) and idle(), "kick")
        assert buyer.logged_in and not buyer.item_rows
        assert password not in log(buyer) and room_password not in log(seller)
        new_password = "Another test password"
        form(buyer, "Change password", dict(old_password=password, new_password=new_password))
        wait(lambda: "Password changed" in log(buyer), "change password")
        assert new_password not in log(buyer)
        credentials["password"] = new_password
        buyer.buttons["Log out"].click()
        wait(lambda: not buyer.logged_in and idle(), "logout")
        assert not buyer.history_table.rowCount()
        buyer.disconnect_btn.click()
        assert buyer.conn is None and buyer.connect_btn.isEnabled()
        buyer.connect_btn.click()
        wait(lambda: buyer.connected, "reconnect")
        form(buyer, "Log in", credentials)
        wait(lambda: buyer.logged_in and idle(), "login after reconnect")
        buyer.buttons["Refresh"].click()
        wait(lambda: buyer.room_rows and idle(), "refresh before disconnect")
        buyer.rooms_table.selectRow(0)
        form(buyer, "Join selected", {"password": room_password})
        wait(lambda: buyer.room_id and idle(), "join before disconnect")
        seller.conn.kill()
        wait(lambda: seller.conn is None, "unexpected client exit")
        assert not seller.logged_in and not seller.room_id and seller.connect_btn.isEnabled()
        wait(lambda: buyer.room_timer.isVisible() and idle(), "lost seller connection")
        if db_path:
            import sqlite3
            with sqlite3.connect(db_path) as db:
                db.execute("UPDATE room_deadlines SET closes_at_ms=? WHERE room_id=?",
                           (int(time.time()*1000), buyer.room_id))
            wait(lambda: not buyer.room_id and idle(), "room closed")
            assert buyer.connected and buyer.logged_in and not buyer.room_timer.isVisible()
            assert not buyer.item_rows and buyer.tabs.currentIndex() == 0
            assert "Room closed" in log(buyer)
        assert not errors
    finally:
        seller.close()
        buyer.close()
        sys.excepthook = original_hook
    print("Qt passed: two windows, private room, roles, queue, late join, bid, "
          "search, extension, sale, expiry, history, stats, kick, password, logout and reconnect")


if __name__ == "__main__":
    binary = sys.argv[3] if sys.argv[1] == "--port" else sys.argv[2]
    if sys.argv[1] == "--port":
        run(int(sys.argv[2]), binary)
    else:
        from integration_test import ServerCtx
        with tempfile.TemporaryDirectory() as tmp:
            with ServerCtx("--db", Path(tmp) / "qt.db") as server:
                run(server.port, binary, Path(tmp) / "qt.db")
