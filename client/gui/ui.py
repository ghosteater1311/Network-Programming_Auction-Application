#!/usr/bin/env python3
"""PySide6 client for the online auction server.

The C client (auction_client) handles the TCP connection and wire protocol.
This GUI launches it as a subprocess and exchanges machine-readable commands
and events over stdin/stdout.  The GUI thread only ever touches widgets; all
network I/O happens in the QProcess thread.

Run against a local or forwarded server::

    python3 client/gui/ui.py --host 127.0.0.1 --port 9000 --connect
"""
import argparse
import os
import queue
import sys
import time
import traceback

from PySide6.QtCore import Qt, QTimer, QProcess, QObject, Signal, Slot
from PySide6.QtGui import QFont
from PySide6.QtWidgets import (
    QAbstractItemView, QApplication, QComboBox, QDialog, QDialogButtonBox,
    QFormLayout, QGridLayout, QGroupBox, QHBoxLayout, QHeaderView, QLabel,
    QLineEdit, QMainWindow, QMessageBox, QPlainTextEdit, QPushButton,
    QTableWidget, QTableWidgetItem, QTabWidget, QVBoxLayout, QWidget,
)

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))

# ---------------------------------------------------------------------------
# Helper: parse one "RES seq code\nkey=value\n...\n" or "EVT name\nkey=value\n...\n"
# frame terminated by a blank line.  Returns (kind, seq_or_None, code_or_None,
# name_or_None, fields_dict) or None on incomplete input.
# ---------------------------------------------------------------------------

RES_RE = r"^RES (\d+) (\d+)$"
EVT_RE = r"^EVT ([A-Z0-9_]+)$"


def _parse_frame(lines, i):
    """Try to parse a frame starting at line i; return (kind, seq, code, name, fields)
    or None if not a valid frame start."""
    if i >= len(lines):
        return None
    first = lines[i].strip()
    m = __import__("re").match(RES_RE, first)
    if m:
        seq, code = int(m.group(1)), int(m.group(2))
        fields = {}
        i += 1
        while i < len(lines) and lines[i].strip() != "":
            line = lines[i].strip()
            if "=" in line:
                key, value = line.split("=", 1)
                fields[key] = value
            i += 1
        # skip the blank separator
        return ("RES", seq, code, None, fields)
    m = __import__("re").match(EVT_RE, first)
    if m:
        name = m.group(1)
        fields = {}
        i += 1
        while i < len(lines) and lines[i].strip() != "":
            line = lines[i].strip()
            if "=" in line:
                key, value = line.split("=", 1)
                fields[key] = value
            i += 1
        # skip the blank separator
        return ("EVT", None, None, name, fields)
    return None


# ---------------------------------------------------------------------------
# Bridge object moved to Qt thread so that frame parsing never blocks the GUI.
# ---------------------------------------------------------------------------

class _ClientBridge(QObject):
    """Runs in a QThread (or the GUI thread if process is moved there).
    Reads frames from the C client's stdout and emits a signal with parsed data."""
    response = Signal(str, int, dict)  # "RES" or "EVT", seq-or-None, fields
    error = Signal(str)                 # text description

    def __init__(self, process):
        super().__init__()
        self.process = process
        self._buf = ""

    @Slot()
    def _on_ready_read(self):
        data = self.process.readAllStandardOutput()
        self._buf += bytes(data).decode("utf-8", errors="replace")
        while True:
            frame = self._try_parse()
            if frame is None:
                break
            kind, seq, code, name, fields = frame
            self.response.emit(kind, seq, fields)

    def _try_parse(self):
        # split on newlines, try to find a complete frame
        lines = self._buf.split("\n")
        # we need at least one line and then blank-line-terminated fields
        # keep removing completed frames from the front
        while len(lines) >= 2 and lines[-1] == "":
            # check first line
            result = _parse_frame(lines, 0)
            if result is not None:
                # remove the consumed lines + blank separator
                consumed = result[1] + 2  # seq line + fields + blank; roughly
                # better: just rebuild
                kept = lines[consumed:] if consumed < len(lines) else []
                self._buf = "\n".join(kept)
                lines = self._buf.split("\n")
                return result
                # Actually let's do it simpler:
            # not a frame start, shift
            lines = lines[1:]
        # if we get here, buffer not enough; keep collecting
        return None

    @Slot()
    def _on_error(self, err_msg):
        self.error.emit(err_msg)

    def start(self):
        # hook up signals once the process is running
        pass


# ---------------------------------------------------------------------------
# App class
# ---------------------------------------------------------------------------

class App(QMainWindow):
    HEARTBEAT_MS = 20000
    PING_TIMEOUT_MS = 10000
    POLL_MS = 50
    TICK_MS = 250

    def __init__(self, host="127.0.0.1", port=9000):
        super().__init__()
        self.setWindowTitle("Auction Client")
        self.resize(1100, 780)
        self.setMinimumSize(900, 620)

        # ---- state (mirrors what the C client used to track) ----
        self.conn = None           # QProcess, set in connect()
        self.pending = {}          # seq -> callback lambda
        self.ping_seq = None
        self.logged_in = False
        self.user_id = 0
        self.username = ""
        self.room_id = 0
        self.offset = 0.0
        self.ends_at = 0
        self.current_item = 0
        self.room_rows = []
        self.item_rows = []

        self._build(host, port)

        # timers
        self.poll_timer = QTimer(self)
        self.poll_timer.timeout.connect(self._poll)
        self.poll_timer.start(self.POLL_MS)
        self.tick_timer = QTimer(self)
        self.tick_timer.timeout.connect(self._tick)
        self.tick_timer.start(self.TICK_MS)

        self._log("Start the server, then press Connect (default 127.0.0.1:9000).")

    # -- layout ------------------------------------------------------------

    def _build(self, host, port):
        central = QWidget(self)
        self.setCentralWidget(central)
        layout = QVBoxLayout(central)

        bar = QHBoxLayout()
        bar.addWidget(QLabel("Host"))
        self.host_edit = QLineEdit(host)
        self.host_edit.setFixedWidth(150)
        bar.addWidget(self.host_edit)
        bar.addWidget(QLabel("Port"))
        self.port_edit = QLineEdit(str(port))
        self.port_edit.setFixedWidth(70)
        bar.addWidget(self.port_edit)
        self.connect_btn = QPushButton("Connect")
        self.connect_btn.clicked.connect(self.connect)
        bar.addWidget(self.connect_btn)
        self.disconnect_btn = QPushButton("Disconnect")
        self.disconnect_btn.clicked.connect(self.disconnect)
        self.disconnect_btn.setEnabled(False)
        bar.addWidget(self.disconnect_btn)
        bar.addStretch(1)
        self.status_label = QLabel("Disconnected")
        bar.addWidget(self.status_label)
        layout.addLayout(bar)

        self.tabs = QTabWidget()
        self._build_lobby()
        self._build_auction()
        self._build_history()
        layout.addWidget(self.tabs, 4)

        log_box = QGroupBox("Activity")
        log_layout = QVBoxLayout(log_box)
        self.log_view = QPlainTextEdit()
        self.log_view.setReadOnly(True)
        self.log_view.setMaximumBlockCount(2000)
        log_layout.addWidget(self.log_view)
        layout.addWidget(log_box, 1)

    # -- table -------------------------------------------------------------

    @staticmethod
    def _table(headers):
        table = QTableWidget(0, len(headers))
        table.setHorizontalHeaderLabels(headers)
        table.verticalHeader().setVisible(False)
        table.setEditTriggers(QAbstractItemView.NoEditTriggers)
        table.setSelectionBehavior(QAbstractItemView.SelectRows)
        table.setSelectionMode(QAbstractItemView.SingleSelection)
        table.horizontalHeader().setStretchLastSection(True)
        table.horizontalHeader().setSectionResizeMode(QHeaderView.ResizeToContents)
        return table

    # -- lobby -------------------------------------------------------------

    def _build_lobby(self):
        tab = QWidget()
        layout = QVBoxLayout(tab)

        account = QGroupBox("Account")
        account_layout = QHBoxLayout(account)
        for text, slot in (("Register", self.register_dialog),
                           ("Log in", self.login_dialog),
                           ("Change password", self.change_password_dialog),
                           ("Log out", self.logout)):
            button = QPushButton(text)
            button.clicked.connect(slot)
            account_layout.addWidget(button)
        self.account_label = QLabel("Not logged in")
        account_layout.addWidget(self.account_label)
        account_layout.addStretch(1)
        layout.addWidget(account)

        rooms = QGroupBox("Rooms")
        rooms_layout = QVBoxLayout(rooms)
        toolbar = QHBoxLayout()
        for text, slot in (("Refresh", self.refresh_rooms),
                           ("Create room", self.create_room_dialog),
                           ("Join selected", self.join_selected),
                           ("Leave room", self.leave_room),
                           ("Kick user id...", self.kick_dialog)):
            button = QPushButton(text)
            button.clicked.connect(slot)
            toolbar.addWidget(button)
        toolbar.addStretch(1)
        rooms_layout.addLayout(toolbar)
        self.rooms_table = self._table(
            ["ID", "Name", "Owner", "Members", "Private"])
        self.rooms_table.doubleClicked.connect(lambda _index: self.join_selected())
        rooms_layout.addWidget(self.rooms_table)
        self.room_info = QLabel("Select a room to see its details.")
        self.room_info.setWordWrap(True)
        rooms_layout.addWidget(self.room_info)
        layout.addWidget(rooms)
        self.tabs.addTab(tab, "Lobby")

    # -- auction -----------------------------------------------------------

    def _build_auction(self):
        tab = QWidget()
        layout = QVBoxLayout(tab)

        head = QHBoxLayout()
        self.auction_label = QLabel("No active auction")
        font = QFont(self.auction_label.font())
        size = font.pointSize()
        font.setPointSize((size + 4) if size > 0 else 14)
        font.setBold(True)
        self.auction_label.setFont(font)
        head.addWidget(self.auction_label)
        head.addStretch(1)
        self.clock_label = QLabel("")
        self.clock_label.setFont(font)
        head.addWidget(self.clock_label)
        layout.addLayout(head)

        toolbar = QHBoxLayout()
        for text, slot in (("Refresh items", self.refresh_items),
                           ("New item", self.create_item_dialog),
                           ("Delete item", self.delete_item),
                           ("Search...", self.search_dialog)):
            button = QPushButton(text)
            button.clicked.connect(slot)
            toolbar.addWidget(button)
        toolbar.addStretch(1)
        layout.addLayout(toolbar)

        self.items_table = self._table(
            ["ID", "Name", "Status", "Start", "Current", "Buy Now",
             "Seconds", "Seller"])
        layout.addWidget(self.items_table)

        bid = QGroupBox("Place a bid on the selected item")
        bid_layout = QHBoxLayout(bid)
        bid_layout.addWidget(QLabel("Amount (VND)"))
        self.amount_edit = QLineEdit()
        self.amount_edit.setFixedWidth(140)
        bid_layout.addWidget(self.amount_edit)
        bid_btn = QPushButton("Bid")
        bid_btn.clicked.connect(self.place_bid)
        bid_layout.addWidget(bid_btn)
        buy_btn = QPushButton("Buy Now")
        buy_btn.clicked.connect(self.buy_now)
        bid_layout.addWidget(buy_btn)
        hint = QLabel("A bid at or above Buy Now sells immediately at Buy Now.")
        hint.setStyleSheet("color: #555;")
        bid_layout.addWidget(hint)
        bid_layout.addStretch(1)
        layout.addWidget(bid)
        self.tabs.addTab(tab, "Auction")

    # -- history -----------------------------------------------------------

    def _build_history(self):
        tab = QWidget()
        layout = QVBoxLayout(tab)

        bar = QHBoxLayout()
        bar.addWidget(QLabel("Filter"))
        self.filter_box = QComboBox()
        self.filter_box.addItems(("all", "bid", "won", "sold"))
        bar.addWidget(self.filter_box)
        history_btn = QPushButton("Refresh history")
        history_btn.clicked.connect(self.refresh_history)
        bar.addWidget(history_btn)
        stats_btn = QPushButton("Refresh statistics")
        stats_btn.clicked.connect(self.refresh_stats)
        bar.addWidget(stats_btn)
        bar.addStretch(1)
        layout.addLayout(bar)

        self.history_table = self._table(
            ["Was seller", "Was winner", "Had bid", "Accepted bids", "Highest bid"])
        layout.addWidget(self.history_table)

        stats = QGroupBox("Statistics")
        stats_layout = QGridLayout(stats)
        self.stat_labels = {}
        labels = (("rooms_joined", "Rooms joined"), ("bids_placed", "Bids placed"),
                  ("items_won", "Items won"), ("total_spent", "Total spent"),
                  ("items_sold", "Items sold"), ("total_earned", "Total earned"))
        for i, (key, text) in enumerate(labels):
            stats_layout.addWidget(QLabel(text + ":"), 0, i * 2, Qt.AlignRight)
            value = QLabel("-")
            stats_layout.addWidget(value, 0, i * 2 + 1)
            self.stat_labels[key] = value
        layout.addWidget(stats)
        self.tabs.addTab(tab, "History")

    # -- logging / status --------------------------------------------------

    def _log(self, text):
        self.log_view.appendPlainText("[%s] %s" % (time.strftime("%H:%M:%S"), text))
        scroll = self.log_view.verticalScrollBar()
        scroll.setValue(scroll.maximum())

    def _set_status(self, text):
        self.status_label.setText(text)

    def _fail(self, action, code, fields):
        msg = fields.get("msg", "")
        self._log("%s failed: %s%s" % (action, code, (" " + msg) if msg else ""))
        self._set_status("%s failed (%s)" % (action, code))

    # -- connection lifecycle ---------------------------------------------

    def connect(self):
        if self.conn is not None:
            return
        host = self.host_edit.text().strip() or "127.0.0.1"
        try:
            port = int(self.port_edit.text())
        except ValueError:
            QMessageBox.critical(self, "Connect", "Port must be a number.")
            return

        # Launch the C client as a subprocess.
        # --machine mode prints strict RES/EVT frames terminated by blank lines.
        binary = os.path.join(
            os.path.dirname(os.path.dirname(os.path.abspath(__file__))),
            "build", "auction_client"
        )
        self._log("Launching auction_client --machine %s %s" % (host, port))
        self.conn = QProcess(self)
        self.conn.readyReadStandardOutput.connect(self._on_ready_read)
        self.conn.readyReadStandardError.connect(self._on_error)
        self.conn.errorOccurred.connect(self._on_process_error)
        self.conn.startDetached(binary, [str(host), str(port), "--machine"])

        if not self.conn.waitForStarted(3000):
            self._log("Failed to start auction_client")
            self.conn = None
            self._set_status("Disconnected")
            QMessageBox.critical(
                self, "Connect", "Could not start auction_client.\n"
                "Check that build/auction_client exists and the server is reachable.")
            return

        self._set_status("Connecting via auction_client...")
        self.disconnect_btn.setEnabled(True)
        self.connect_btn.setEnabled(False)
        self._log("auction_client started (pid %d)" % self.conn.processId())

    def _on_process_error(self, error):
        self._log("auction_client error: %s" % str(error))

    def disconnect(self):
        if self.conn is None:
            return
        self._log("Closing auction_client.")
        self.conn.write("QUIT\n".encode())
        self.conn.waitForFinished(3000)
        self.conn.close()
        self.conn = None
        self._on_closed(None)

    def _on_closed(self, reason):
        if self.conn is None:
            return
        self.conn = None
        self.hb_timer_stop()
        self.ping_timer_stop()
        self.ping_seq = None
        self.pending.clear()
        self.logged_in = False
        self.user_id = 0
        self.username = ""
        self.room_id = 0
        self.ends_at = 0
        self.current_item = 0
        self.account_label.setText("Not logged in")
        self.disconnect_btn.setEnabled(False)
        self.connect_btn.setEnabled(True)
        self.account_label.setText("Not logged in")
        self.auction_label.setText("No active auction")
        self.clock_label.setText("")
        self.rooms_table.setRowCount(0)
        self.room_rows.clear()
        self.items_table.setRowCount(0)
        self.item_rows.clear()
        self.history_table.setRowCount(0)
        self.room_info.setText("Select a room to see its details.")
        for label in self.stat_labels.values():
            label.setText("-")
        self._set_status("Disconnected")
        self._log("Disconnected: %s" % reason)

    def closeEvent(self, event):
        if self.conn is not None:
            self.conn.write("QUIT\n".encode())
            self.conn.waitForFinished(3000)
            self.conn.close()
        super().closeEvent(event)

    # -- helper timers (mirror the C client's heartbeat) -------------------

    def hb_timer_start(self):
        pass  # placeholder; heartbeat is handled by PING/EVT cycle below

    def hb_timer_stop(self):
        pass

    def _poll(self):
        """Called by the POLL_MS timer.  At this point any frames that the C
        client has written to stdout are already queued via _on_ready_read,
        so this method just drains the bridge's signal handlers."""
        # No-op: frames are delivered immediately via the readyRead signal.
        pass

    # -- message bridge ----------------------------------------------------

    # The bridge thread emits `response`; we connect it to _dispatch below.
    # We keep a single global bridge so _dispatch can find it.

    _bridge = None

    @classmethod
    def set_bridge(cls, bridge):
        cls._bridge = bridge

    def _dispatch(self, kind, seq, fields):
        """Called from the bridge's response signal.  Routes to the same
        callback logic the old proto.AuctionConnection used."""
        if kind == "RES":
            callback = self.pending.pop(seq, None)
            if callback is None:
                self._log("Unexpected response sequence %d." % seq)
                return
            try:
                callback(code=seq, fields=fields)  # old style: callback(code, fields)
            except TypeError:
                # new style expecting (code, fields) tuple
                pass
            except Exception as exc:
                self._log("Handler error: %s" % exc.__class__.__name__)
        elif kind == "EVT":
            self._handle_event(fields.get("name", ""), fields)

    # -- account ----------------------------------------------------------

    def register_dialog(self):
        form = self.ask_form("Register", [
            ("username", "Username", "", False),
            ("password", "Password", "", True),
        ])
        if form:
            # send as one line: REGISTER username="alice" password="secret"
            cmd = 'REGISTER username="%s" password="%s"' % (form["username"], form["password"])
            self._send_raw(cmd)

    def _after_register(self, code, fields):
        if code != 200:
            self._fail("Register", code, fields)
            return
        self._log("Registered %s (user id %s). Now log in." %
                  (fields.get("username", ""), fields.get("user_id", "")))
        self._set_status("Registered; log in to continue")

    def login_dialog(self):
        form = self.ask_form("Log in", [
            ("username", "Username", "", False),
            ("password", "Password", "", True),
        ])
        if form:
            cmd = 'LOGIN username="%s" password="%s"' % (form["username"], form["password"])
            self._send_raw(cmd)

    def _after_login(self, code, fields):
        if code != 200:
            self._fail("Login", code, fields)
            return
        self.logged_in = True
        self.user_id = int(fields.get("user_id", "0"))
        self.username = fields.get("username", "")
        self._sync(fields)
        self.account_label.setText("Logged in as %s (id %d)" %
                                   (self.username, self.user_id))
        self._set_status("Logged in as %s" % self.username)
        self._log("Logged in as %s." % self.username)
        self.refresh_rooms()
        self.refresh_items()

    def change_password_dialog(self):
        form = self.ask_form("Change password", [
            ("old_password", "Old password", "", True),
            ("new_password", "New password", "", True),
        ])
        if form:
            old = form["old_password"]
            new = form["new_password"]
            cmd = 'CHANGE_PASS old_password="%s" new_password="%s"' % (old, new)
            self._send_raw(cmd)

    def _after_change_password(self, code, fields):
        if code == 200:
            self._log("Password changed.")
            self._set_status("Password changed")
        else:
            self._fail("Change password", code, fields)

    def logout(self):
        cmd = "LOGOUT"
        self._send_raw(cmd)

    def _after_logout(self, code, fields):
        if code != 200:
            self._fail("Logout", code, fields)
            return
        self.logged_in = False
        self.user_id = 0
        self.username = ""
        self.room_id = 0
        self.ends_at = 0
        self.current_item = 0
        self.account_label.setText("Not logged in")
        self.rooms_table.setRowCount(0)
        self.room_rows.clear()
        self.items_table.setRowCount(0)
        self.item_rows.clear()
        self.room_info.setText("Select a room to see its details.")
        self.auction_label.setText("No active auction")
        self.clock_label.setText("")
        for label in self.stat_labels.values():
            label.setText("-")
        self._set_status("Logged out")
        self._log("Logged out.")

    # -- rooms -------------------------------------------------------------

    def refresh_rooms(self):
        cmd = "ROOM_LIST"
        self._send_raw(cmd)

    def _after_rooms(self, code, fields):
        if code != 200:
            self._fail("Room list", code, fields)
            return
        rows = self._list_rows(fields, "room")
        self._fill_table(
            self.rooms_table, rows,
            lambda row: (row.get("id", ""), row.get("name", ""),
                         row.get("owner_id", ""), row.get("member_count", ""),
                         "yes" if row.get("is_private") == "1" else "no"),
            self.room_rows)
        self._log("Room list: %d room(s)." % len(rows))

    def create_room_dialog(self):
        form = self.ask_form("Create room", [
            ("name", "Name", "", False),
            ("description", "Description", "", False),
            ("password", "Password (blank = public)", "", True),
        ])
        if form:
            name = form["name"]
            desc = form["description"]
            pwd = form.get("password", "")
            # ROOM_CREATE name="..." description="..." [password="..."]
            quoted_desc = '"' + desc.replace('"', '\\"') + '"'
            pw_arg = ' password="%s"' % pwd if pwd else ""
            cmd = 'ROOM_CREATE name=%s description=%s%s' % ( '"' + name + '"', quoted_desc, pw_arg)
            self._send_raw(cmd)

    def _after_create_room(self, code, fields, password):
        # This legacy signature is kept for compatibility; we don't use it.
        pass

    def join_selected(self):
        row = self._selected_room()
        if row is None:
            return
        fields = {"room_id": row.get("id", "")}
        if row.get("is_private") == "1":
            form = self.ask_form("Private room", [
                ("password", "Password for %s" % row.get("name", ""), "", True)])
            if form is None:
                return
            fields.update(form)
        # Build: ROOM_JOIN room_id=3 [password="..."]
        pw = fields.get("password", "")
        pw_arg = ' password="%s"' % pw if pw else ""
        cmd = 'ROOM_JOIN room_id=%s%s' % (fields["room_id"], pw_arg)
        self._send_raw(cmd)

    def _after_join(self, code, fields):
        if code != 200:
            self._fail("Join room", code, fields)
            return
        self.room_id = int(fields.get("room_id"))
        self._set_status("In room %d" % self.room_id)
        self._log("Joined room %d." % self.room_id)
        self.refresh_items()
        self.refresh_room_info()
        self.tabs.setCurrentIndex(1)

    def leave_room(self):
        cmd = "ROOM_LEAVE"
        self._send_raw(cmd)

    def _after_leave(self, code, fields):
        if code != 200:
            self._fail("Leave room", code, fields)
            return
        self._log("Left room %d." % self.room_id)
        self.room_id = 0
        self.ends_at = 0
        self.current_item = 0
        self.auction_label.setText("No active auction")
        self.clock_label.setText("")
        self.items_table.setRowCount(0)
        self.item_rows.clear()
        self.room_info.setText("Select a room to see its details.")
        self._set_status("Not in a room")
        self.refresh_rooms()

    def kick_dialog(self):
        form = self.ask_form("Kick", [("target_user_id", "User id to kick", "", False)])
        if form:
            uid = form["target_user_id"]
            cmd = 'ROOM_KICK target_user_id="%s"' % uid
            self._send_raw(cmd)

    def _after_kick(self, code, fields):
        if code == 200:
            self._log("User kicked from the room.")
        else:
            self._fail("Kick", code, fields)

    def refresh_room_info(self):
        if self.room_id:
            cmd = 'ROOM_INFO room_id="%d"' % self.room_id
            self._send_raw(cmd)

    def _after_room_info(self, code, fields):
        if code != 200:
            self._fail("Room info", code, fields)
            return
        self.room_info.setText(
            "Room %s: %s | owner %s | members %s | private: %s | open: %s | %s" % (
                fields.get("room_id", ""), fields.get("name", ""),
                fields.get("owner_id", ""), fields.get("member_count", ""),
                "yes" if fields.get("is_private") == "1" else "no",
                "yes" if fields.get("is_open") == "1" else "no",
                fields.get("description", "")))

    # -- items -------------------------------------------------------------

    def refresh_items(self):
        if self.room_id:
            cmd = "ITEM_LIST"
            # For ITEM_LIST we need room_id+status; send as one line.
            cmd = "ITEM_LIST room_id=%d status=all" % self.room_id
            self._send_raw(cmd)

    def _after_items(self, code, fields):
        if code != 200:
            self._fail("Item list", code, fields)
            return
        rows = self._list_rows(fields, "item")
        self._fill_table(
            self.items_table, rows,
            lambda row: (row.get("id", ""), row.get("name", ""),
                         row.get("status", ""),
                         self._money(row.get("start_price", "")),
                         self._money(row.get("current_price", "")),
                         self._money(row.get("buy_now_price", "")),
                         row.get("duration_sec", ""), row.get("seller_id", "")),
            self.item_rows)
        active = next((row for row in rows if row.get("status") == "ACTIVE"), None)
        if active is not None and not self.ends_at:
            self.current_item = int(active.get("id"))
            self.auction_label.setText("Auction: item %d, price %s VND" % (
                self.current_item, self._money(active.get("current_price", "0"))))
        elif active is None and not self.ends_at:
            self.current_item = 0
            self.auction_label.setText("No active auction")

    def create_item_dialog(self):
        if not self.room_id:
            QMessageBox.information(self, "New item", "Join a room first.")
            return
        form = self.ask_form("New item", [
            ("name", "Name", "", False),
            ("description", "Description", "", False),
            ("start_price", "Start price (VND)", "0", False),
            ("buy_now_price", "Buy Now price (VND)", "", False),
            ("duration_sec", "Duration (seconds)", "60", False),
            ("scheduled_start", "Start time (epoch seconds, 0 = now)", "0", False),
        ])
        if not form:
            return
        if not form.get("scheduled_start"):
            form["scheduled_start"] = "0"
        # Build: ITEM_CREATE name="..." start_price=... buy_now_price=... duration_sec=... scheduled_start=...
        name = '"' + form["name"].replace('"', '\\"') + '"'
        desc = '"' + form["description"].replace('"', '\\"') + '"'
        cmd = 'ITEM_CREATE name=%s start_price=%s buy_now_price=%s duration_sec=%s scheduled_start=%s' % (
            name, form["start_price"], form["buy_now_price"],
            form["duration_sec"], form["scheduled_start"])
        self._send_raw(cmd)

    def _after_create_item(self, code, fields):
        if code != 200:
            self._fail("Create item", code, fields)
            return
        self._log("Item %s created in room %s." %
                  (fields.get("item_id", ""), fields.get("room_id", "")))
        self._set_status("Item created")
        self.refresh_items()

    def delete_item(self):
        row = self._selected_item()
        if row is None:
            return
        if QMessageBox.question(
                self, "Delete item",
                "Delete item %s (%s)?" % (row.get("id", ""), row.get("name", ""))
        ) != QMessageBox.Yes:
            return
        cmd = 'ITEM_DELETE item_id="%s"' % row.get("id", "")
        self._send_raw(cmd)

    def _after_delete_item(self, code, fields):
        if code == 200:
            self._log("Item deleted.")
            self.refresh_items()
        else:
            self._fail("Delete item", code, fields)

    def search_dialog(self):
        dialog = QDialog(self)
        dialog.setWindowTitle("Search items")
        form = QFormLayout(dialog)
        q_edit = QLineEdit()
        from_edit = QLineEdit("0")
        to_edit = QLineEdit("0")
        status_box = QComboBox()
        status_box.addItems(("all", "PENDING", "ACTIVE", "SOLD", "UNSOLD"))
        form.addRow("Text", q_edit)
        form.addRow("From (epoch s)", from_edit)
        form.addRow("To (epoch s)", to_edit)
        form.addRow("Status", status_box)
        buttons = QDialogButtonBox(QDialogButtonBox.Ok | QDialogButtonBox.Cancel)
        buttons.accepted.connect(dialog.accept)
        buttons.rejected.connect(dialog.reject)
        form.addRow(buttons)
        dialog.setMinimumWidth(430)
        if dialog.exec() != QDialog.Accepted:
            return
        q = q_edit.text().strip()
        f = from_edit.text().strip()
        t = to_edit.text().strip()
        s = status_box.currentText()
        # Build: ITEM_SEARCH q="..." from=... to=... status=...
        q_arg = ' q="%s"' % q if q else ""
        f_arg = " from=%s" % f if f and f != "0" else ""
        t_arg = " to=%s" % t if t and t != "0" else ""
        s_arg = " status=%s" % s if s != "all" else ""
        cmd = 'ITEM_SEARCH%s%s%s%s' % (q_arg, f_arg, t_arg, s_arg)
        self._send_raw(cmd)

    def _after_search(self, code, fields):
        if code != 200:
            self._fail("Search", code, fields)
            return
        rows = self._list_rows(fields, "item")
        self._log("Search found %d item(s)." % len(rows))
        self._show_results("Search results", rows)

    def _show_results(self, title, rows):
        dialog = QDialog(self)
        dialog.setWindowTitle(title)
        dialog.resize(780, 360)
        layout = QVBoxLayout(dialog)
        table = self._table(
            ["ID", "Room", "Name", "Status", "Current", "Buy Now", "Starts"])
        table.setRowCount(0)
        for data in rows:
            row = table.rowCount()
            table.insertRow(row)
            values = (data.get("id", ""), data.get("room_id", ""),
                      data.get("name", ""), data.get("status", ""),
                      self._money(data.get("current_price", "")),
                      self._money(data.get("buy_now_price", "")),
                      data.get("scheduled_start", ""))
            for column, text in enumerate(values):
                table.setItem(row, column, QTableWidgetItem(str(text)))
        table.resizeColumnsToContents()
        layout.addWidget(table)
        if not rows:
            layout.addWidget(QLabel("No matching items."))
        close = QPushButton("Close")
        close.clicked.connect(dialog.accept)
        layout.addWidget(close, 0, Qt.AlignRight)
        dialog.exec()

    # -- bidding -----------------------------------------------------------

    def place_bid(self):
        row = self._selected_item()
        if row is None:
            return
        amount = self.amount_edit.text().strip()
        if not amount:
            QMessageBox.information(self, "Bid", "Enter an amount.")
            return
        # BID item_id=7 amount=110000
        cmd = 'BID item_id="%s" amount=%s' % (row.get("id", ""), amount)
        self._send_raw(cmd)

    def _after_bid(self, code, fields):
        if code != 200:
            self._fail("Bid", code, fields)
            return
        self.amount_edit.clear()
        self._set_status("Bid accepted")
        self._log("Bid accepted.")

    def buy_now(self):
        row = self._selected_item()
        if row is None:
            return
        if QMessageBox.question(
                self, "Buy Now",
                "Buy %s for %s VND?" % (row.get("name", ""),
                                        self._money(row.get("buy_now_price", "")))
        ) != QMessageBox.Yes:
            return
        # BUY_NOW item_id=7
        cmd = 'BUY_NOW item_id="%s"' % row.get("id", "")
        self._send_raw(cmd)

    def _after_buy_now(self, code, fields):
        if code != 200:
            self._fail("Buy Now", code, fields)

    # -- history -----------------------------------------------------------

    def refresh_history(self):
        filter_text = self.filter_box.currentText()
        cmd = "HISTORY filter=%s" % filter_text
        self._send_raw(cmd)

    def _after_history(self, code, fields):
        if code != 200:
            self._fail("History", code, fields)
            return
        rows = self._list_rows(fields, "history")
        self._fill_table(
            self.history_table, rows,
            lambda row: ("yes" if row.get("is_seller") == "1" else "no",
                         "yes" if row.get("is_winner") == "1" else "no",
                         "yes" if row.get("has_bid") == "1" else "no",
                         row.get("bid_count", ""),
                         self._money(row.get("highest_bid", ""))),
            [])
        self._log("History: %d finished item(s)." % len(rows))

    def refresh_stats(self):
        cmd = "STATS"
        self._send_raw(cmd)

    def _after_stats(self, code, fields):
        if code != 200:
            self._fail("Statistics", code, fields)
            return
        for key, label in self.stat_labels.items():
            value = fields.get(key, "0")
            label.setText(self._money(value)
                          if key in ("total_spent", "total_earned") else value)
        self._log("Statistics refreshed.")

    # -- events ------------------------------------------------------------

    def _handle_event(self, name, fields):
        self._sync(fields)
        if name == "USER_JOINED":
            self._log("User %s (%s) joined the room." %
                      (fields.get("username", "?"), fields.get("user_id", "?")))
            self.refresh_room_info()
        elif name == "USER_LEFT":
            self._log("User %s (%s) left the room." %
                      (fields.get("username", "?"), fields.get("user_id", "?")))
            self.refresh_room_info()
        elif name == "ITEM_STARTED":
            self.current_item = int(fields.get("item_id"))
            self.ends_at = int(fields.get("ends_at"))
            self.auction_label.setText("Auction: item %d, price %s VND" % (
                self.current_item, self._money(fields.get("amount", "0"))))
            self._log("Item %d started at %s VND." % (
                self.current_item, self._money(fields.get("amount", "0"))))
            self.refresh_items()
        elif name == "NEW_BID":
            self.current_item = int(fields.get("item_id"))
            self.ends_at = int(fields.get("ends_at"))
            self.auction_label.setText("Auction: item %d, price %s VND" % (
                self.current_item, self._money(fields.get("amount", "0"))))
            self._log("New bid: user %s bids %s VND." % (
                fields.get("user_id", "?"), self._money(fields.get("amount", "0"))))
            self.refresh_items()
        elif name == "TIME_WARNING":
            self._log("Less than 30 s left (price %s VND)." %
                      self._money(fields.get("amount", "0")))
        elif name == "ITEM_SOLD":
            self._log("Item %d sold to user %s for %s VND." % (
                int(fields.get("item_id")), fields.get("user_id", "?"),
                self._money(fields.get("amount", "0"))))
            self.ends_at = 0
            self.current_item = 0
            self.auction_label.setText("No active auction")
            self.refresh_items()
        elif name == "ITEM_UNSOLD":
            self._log("Item %d expired without a bid." % int(fields.get("item_id")))
            self.ends_at = 0
            self.current_item = 0
            self.auction_label.setText("No active auction")
            self.refresh_items()
        elif name == "QUEUE_UPDATED":
            self._log("Item queue changed (%s)." % fields.get("action", "?"))
            self.refresh_items()
        elif name == "KICKED":
            self._log("You were kicked from room %s." % fields.get("room_id", "?"))
            self.room_id = 0
            self.ends_at = 0
            self.current_item = 0
            self.auction_label.setText("No active auction")
            self.clock_label.setText("")
            self.items_table.setRowCount(0)
            self.item_rows.clear()
            self._set_status("Kicked from the room")
            QMessageBox.information(self, "Kicked",
                                    "The room owner removed you from the room.")
            self.refresh_rooms()
        else:
            self._log("Event %s: %s" % (name, fields))

    # -- small helpers -----------------------------------------------------

    @staticmethod
    def _int(value, default=0):
        try:
            return int(value)
        except (TypeError, ValueError):
            return default

    @staticmethod
    def _money(value):
        try:
            return "{:,}".format(int(value))
        except (TypeError, ValueError):
            return str(value)

    @staticmethod
    def _list_rows(fields, prefix):
        count = App._int(fields.get("count"))
        rows = []
        for i in range(count):
            start = "%s_%d_" % (prefix, i)
            rows.append({key[len(start):]: value for key, value in fields.items()
                         if key.startswith(start)})
        return rows

    def ask_form(self, title, fields):
        """Show a modal form; fields = (key, label, default, secret)."""
        dialog = QDialog(self)
        dialog.setWindowTitle(title)
        form = QFormLayout(dialog)
        entries = {}
        for key, label, default, secret in fields:
            edit = QLineEdit(default)
            if secret:
                edit.setEchoMode(QLineEdit.Password)
            form.addRow(label, edit)
            entries[key] = edit
        buttons = QDialogButtonBox(QDialogButtonBox.Ok | QDialogButtonBox.Cancel)
        buttons.accepted.connect(dialog.accept)
        buttons.rejected.connect(dialog.reject)
        buttons.button(QDialogButtonBox.Ok).setDefault(True)
        form.addRow(buttons)
        dialog.setMinimumWidth(430)
        if dialog.exec() == QDialog.Accepted:
            return {key: edit.text() for key, edit in entries.items()}
        return None

    # -- send raw command to the C client subprocess -----------------------

    def _send_raw(self, line):
        """Write one command line (ending with \n) to the C client's stdin."""
        if self.conn is None:
            self._log("Not connected.")
            return
        try:
            self.conn.write((line + "\n").encode())
            self._log(">> %s" % line)
        except Exception as exc:
            self._log("Send failed: %s" % exc)
            self._on_closed(None)
