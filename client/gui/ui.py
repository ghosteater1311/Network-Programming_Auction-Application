#!/usr/bin/env python3
"""Online Auction System — Graphical User Interface (PySide6).

Role:   Draws the desktop window (Lobby, Auction, History tabs + Activity log)
        and starts the compiled C client (auction_client --machine) as a child
        process. All TCP networking, framing, and heartbeats stay in C.
Input:  User clicks/forms, and decoded reply/event blocks from machine.py.
Output: Visual screen updates, confirmation dialogs, friendly Activity messages,
        and quoted text commands written to the C client pipe.

Run with: python3 client/gui/ui.py --connect (after building the C client).

Main sections in App:
  - Window setup & styles (_style, _build, _table)
  - Three tabs (_build_lobby, _build_auction, _build_history)
  - Helpers & popup dialogs (_log, _list_rows, ask_form, search_dialog)
  - Child C client link & pipes (connect, _close, _send, _read)
  - State & button rules (_controls, _reset_room, _reset_account)
  - Account & room actions (register, login, rooms, create/join/leave/kick)
  - Auction & live event actions (items, bid, Buy Now, timers, _handle_event)
  - History & personal statistics
"""
import argparse
from collections import deque
import math
from pathlib import Path
import sys
import time

from PySide6.QtCore import Qt, QTimer, QProcess
from PySide6.QtGui import QFont
from PySide6.QtWidgets import (
    QAbstractItemView, QApplication, QComboBox, QDialog, QDialogButtonBox,
    QFormLayout, QGridLayout, QGroupBox, QHBoxLayout, QHeaderView, QLabel,
    QLineEdit, QMainWindow, QMessageBox, QPlainTextEdit, QPushButton,
    QTableWidget, QTableWidgetItem, QTabWidget, QVBoxLayout, QWidget,
)

if __package__:
    from .machine import Decoder, encode_command
else:
    from machine import Decoder, encode_command


ROOT = Path(__file__).resolve().parents[2]


class App(QMainWindow):
    """Main desktop window. Holds UI state and links to one C client process."""

    def __init__(self, host="127.0.0.1", port=9000, client=None):
        super().__init__()
        self.setWindowTitle("Online Auction System")
        self.resize(1200, 780)
        self.binary = str(Path(client or ROOT / "build/auction_client").resolve())
        self.conn = None
        self.connected = False
        self.pending = deque()
        self.buttons = {}
        self.room_rows = []
        self.item_rows = []
        self.member_rows = []
        self.usernames = {}
        self.item_bidders = {}
        self.room_id = self.owner_id = self.user_id = 0
        self.logged_in = False
        self._build(host, port)
        self._style()
        self.timeout = QTimer(self)
        self.timeout.setSingleShot(True)
        self.timeout.timeout.connect(lambda: self._close("Server response timed out"))
        self.tick_timer = QTimer(self)
        self.tick_timer.timeout.connect(self._tick)
        self.tick_timer.start(250)
        self.tabs.currentChanged.connect(self._tab_changed)
        self._reset_account()
        self._log("Connect to the server, then register or log in.")

    def _style(self):
        """Apply button names and the Qt style sheet (colors, spacing, fonts)."""
        self.connect_btn.setObjectName("primary")
        for name in ("Log in", "Create room", "New item", "Bid"):
            self.buttons[name].setObjectName("primary")
        self.clock_label.setObjectName("title")
        self.setStyleSheet("""
            QMainWindow, QDialog, QTabWidget::pane { background: #f3f6fa; }
            QWidget { color: #1b3049; font-size: 13px; }
            QLabel#title { font-weight: bold; font-size: 20px; color: #006b62; }
            QGroupBox { background: white; border: 1px solid #d7e1eb;
                border-radius: 8px; margin-top: 10px; padding: 13px 6px 6px; }
            QGroupBox::title { left: 12px; font-weight: bold; }
            QTabWidget::pane { border: 1px solid #d7e1eb; border-radius: 6px; }
            QTabBar::tab { padding: 10px 24px; background: #e4eaf1; }
            QTabBar::tab:selected { background: #173754; color: white; }
            QLineEdit, QComboBox, QPushButton { background: white; padding: 6px 10px;
                border: 1px solid #bfcddd; border-radius: 5px; }
            QPushButton:hover { background: #e6f3f2; }
            QPushButton#primary { background: #00766a; color: white; border-color: #00766a; }
            QPushButton#primary:hover { background: #005f55; }
            QPushButton:disabled, QPushButton#primary:disabled, QLineEdit:disabled {
                background: #edf1f5; color: #748496; border-color: #d7e1eb; }
            QPlainTextEdit, QTableWidget, QAbstractItemView { background: white;
                alternate-background-color: #f5f8fb; border: 1px solid #d7e1eb;
                selection-background-color: #c6ede6; selection-color: #123e43; }
            QPlainTextEdit { padding: 6px; }
            QHeaderView::section { background: #e7edf4; padding: 7px; border: none; }
        """)

    def _build(self, host, port):
        """Build the main window: connection bar, seller-away banner, 3 tabs, Activity log."""
        central = QWidget(self)
        self.setCentralWidget(central)
        layout = QVBoxLayout(central)
        layout.setContentsMargins(20, 16, 20, 16)
        layout.setSpacing(14)

        bar = QHBoxLayout()
        title = QLabel("Auction room")
        title.setObjectName("title")
        bar.addWidget(title)
        bar.addSpacing(18)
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
        self.room_timer = QLabel()
        self.room_timer.setStyleSheet("color: #874400; font-weight: bold;")
        layout.addWidget(self.room_timer)

        self.status_label.setTextFormat(Qt.PlainText)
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
        """Create a read-only single-selection table with styled headers for one list.

        Input:  column titles list.
        Output: configured QTableWidget (the Name/Item column stretches to fill width).
        """
        table = QTableWidget(0, len(headers))
        table.setHorizontalHeaderLabels(headers)
        table.verticalHeader().setVisible(False)
        table.setAlternatingRowColors(True)
        table.setShowGrid(False)
        table.verticalHeader().setDefaultSectionSize(32)
        table.setEditTriggers(QAbstractItemView.NoEditTriggers)
        table.setSelectionBehavior(QAbstractItemView.SelectRows)
        table.setSelectionMode(QAbstractItemView.SingleSelection)
        header = table.horizontalHeader()
        header.setSectionResizeMode(QHeaderView.ResizeToContents)
        stretch = next((i for i, h in enumerate(headers) if h in ("Name", "Item", "Username")), 0)
        header.setSectionResizeMode(stretch, QHeaderView.Stretch)
        return table

    # -- lobby -------------------------------------------------------------

    def _build_lobby(self):
        """Build the Lobby tab: Account buttons, room list, and room details label."""
        tab = QWidget()
        layout = QVBoxLayout(tab)

        account = QGroupBox("Account")
        account_layout = QHBoxLayout(account)
        for text, slot in (("Register", self.register_dialog),
                           ("Log in", self.login_dialog),
                           ("Change password", self.change_password_dialog),
                           ("Log out", self.logout)):
            button = self.buttons[text] = QPushButton(text)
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
                           ("Join selected", self.join_selected)):
            button = self.buttons[text] = QPushButton(text)
            button.clicked.connect(slot)
            toolbar.addWidget(button)
        toolbar.addStretch(1)
        rooms_layout.addLayout(toolbar)
        self.rooms_table = self._table(
            ["ID", "Name", "Owner", "Members", "Private"])
        self.rooms_table.doubleClicked.connect(lambda _index: self.join_selected())
        rooms_layout.addWidget(self.rooms_table)
        self.room_info = QLabel("Select a room to see its details.")
        self.room_info.setTextFormat(Qt.PlainText)
        self.rooms_table.itemSelectionChanged.connect(self._room_selected)
        self.room_info.setWordWrap(True)
        rooms_layout.addWidget(self.room_info)
        layout.addWidget(rooms)
        self.tabs.addTab(tab, "Lobby")

    # -- auction -----------------------------------------------------------

    def _build_auction(self):
        """Build the Room tab: room actions, active item label, clock, item table, and bid/buy controls."""
        tab = QWidget()
        layout = QVBoxLayout(tab)

        room_bar = QHBoxLayout()
        self.role_label = QLabel()
        room_bar.addWidget(self.role_label)
        room_bar.addStretch(1)
        for text, slot in (("Kick user id...", self.kick_dialog),
                           ("Leave room", self.leave_room)):
            button = self.buttons[text] = QPushButton(text)
            button.clicked.connect(slot)
            room_bar.addWidget(button)
        layout.addLayout(room_bar)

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
            button = self.buttons[text] = QPushButton(text)
            button.clicked.connect(slot)
            toolbar.addWidget(button)
        toolbar.addStretch(1)
        self.item_filter = QComboBox()
        self.item_filter.addItems(["all", "current", "upcoming", "past"])
        self.item_filter.currentTextChanged.connect(self.refresh_items)
        toolbar.addWidget(QLabel("Show"))
        toolbar.addWidget(self.item_filter)
        layout.addLayout(toolbar)

        tables = QHBoxLayout()
        tables.setSpacing(12)

        self.items_table = self._table(
            ["ID", "Name", "Status", "Start", "Current Bid", "Buy Now",
             "Time (s)", "Current User"])
        self.items_table.itemSelectionChanged.connect(self._controls)
        tables.addWidget(self.items_table, 4)

        members_box = QGroupBox("Members")
        members_box.setMinimumWidth(240)
        members_box.setMaximumWidth(300)
        members_layout = QVBoxLayout(members_box)
        self.members_table = self._table(["Username", "UID", "Role"])
        members_layout.addWidget(self.members_table)
        tables.addWidget(members_box, 1)

        layout.addLayout(tables)

        bid = QGroupBox("Place a bid on the selected item")
        bid_layout = QHBoxLayout(bid)
        bid_layout.addWidget(QLabel("Amount (VND)"))
        self.amount_edit = QLineEdit()
        self.amount_edit.setFixedWidth(140)
        bid_layout.addWidget(self.amount_edit)
        bid_btn = self.buttons["Bid"] = QPushButton("Bid")
        bid_btn.clicked.connect(self.place_bid)
        bid_layout.addWidget(bid_btn)
        buy_btn = self.buttons["Buy Now"] = QPushButton("Buy Now")
        buy_btn.clicked.connect(self.buy_now)
        bid_layout.addWidget(buy_btn)
        hint = QLabel("Minimum increase 10,000 VND. Reaching Buy Now ends the sale.")
        hint.setStyleSheet("color: #555;")
        bid_layout.addWidget(hint)
        bid_layout.addStretch(1)
        layout.addWidget(bid)
        self.tabs.addTab(tab, "Room")

    # -- history -----------------------------------------------------------

    def _build_history(self):
        """Build the History tab: filter bar, finished-auction table, and statistics grid."""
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
            ["ID", "Item", "Result", "Final price", "My listing", "I won", "My bids", "Highest bid"])
        layout.addWidget(self.history_table)

        stats = QGroupBox("Statistics")
        stats_layout = QGridLayout(stats)
        self.stat_labels = {}
        labels = (("rooms_joined", "Rooms joined"), ("bids_placed", "Bids placed"),
                  ("items_won", "Items won"), ("total_spent", "Total spent"),
                  ("items_sold", "Items sold"), ("total_earned", "Total earned"))
        for i, (key, text) in enumerate(labels):
            stats_layout.addWidget(QLabel(text), 0, i)
            value = QLabel("-")
            stats_layout.addWidget(value, 1, i)
            self.stat_labels[key] = value
        layout.addWidget(stats)
        self.tabs.addTab(tab, "History")
        self.filter_box.currentTextChanged.connect(self.refresh_history)

    # -- logging / status / helpers ----------------------------------------

    def _log(self, text):
        """Append one timestamped message to the Activity panel at the bottom."""
        self.log_view.appendPlainText("[%s] %s" % (time.strftime("%H:%M:%S"), text))
        scroll = self.log_view.verticalScrollBar()
        scroll.setValue(scroll.maximum())

    @staticmethod
    def _int(value, default=0):
        """Turn server text into an int; return default when missing or invalid."""
        try:
            return int(value)
        except (TypeError, ValueError):
            return default

    @staticmethod
    def _money(value):
        """Format a number of VND with thousands separators (e.g. 150,000)."""
        try:
            return "{:,}".format(int(value))
        except (TypeError, ValueError):
            return str(value)

    @staticmethod
    def _list_rows(fields, prefix):
        """Convert flat server fields (e.g. room_0_name, room_1_name) into a list of dicts.

        Input:  reply fields dictionary and prefix ("room", "item", or "history").
        Output: list of row dictionaries without the prefix.
        """
        count = App._int(fields.get("count"))
        rows = []
        for i in range(count):
            start = "%s_%d_" % (prefix, i)
            rows.append({key[len(start):]: value for key, value in fields.items()
                         if key.startswith(start)})
        return rows

    def ask_form(self, title, fields):
        """Show a modal popup form and return typed values.

        Input:  title text and a list of (key, label, default, secret) tuples;
                secret=True hides the text as password dots.
        Output: dictionary key -> text, or None if the user cancelled.
        """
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
        try:
            if dialog.exec() == QDialog.Accepted:
                return {key: edit.text() for key, edit in entries.items()}
            return None
        finally:
            dialog.deleteLater()

    def search_dialog(self):
        """Open the item search popup (text, time range, status), then send ITEM_SEARCH."""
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
        accepted = dialog.exec() == QDialog.Accepted
        dialog.deleteLater()
        if not accepted:
            return
        q = q_edit.text().strip()
        f = from_edit.text().strip()
        t = to_edit.text().strip()
        s = status_box.currentText()
        self._send("ITEM_SEARCH", {"q": q, "from": f or 0, "to": t or 0, "status": s},
                   lambda fields: self._show_results("Search results", self._list_rows(fields, "item")))

    def _show_results(self, title, rows):
        """Show search results in a non-blocking popup table (or "No matching items")."""
        dialog = QDialog(self)
        dialog.setWindowTitle(title)
        dialog.resize(780, 360)
        layout = QVBoxLayout(dialog)
        table = self._table(
            ["ID", "Room", "Name", "Status", "Current Bid", "Buy Now", "Starts"])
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
        dialog.setAttribute(Qt.WA_DeleteOnClose)
        dialog.open()

    # -- child C client connection & local pipes ---------------------------
    # The C client owns the TCP socket and heartbeat. Qt owns the child process.

    def connect(self):
        """Start auction_client in --machine mode and send an initial PING handshake."""
        if self.conn:
            return
        host = self.host_edit.text().strip() or "127.0.0.1"
        port = self._int(self.port_edit.text())
        if not 1 <= port <= 65535:
            self._log("Enter a port between 1 and 65535.")
            return
        self.decoder = Decoder()
        self.last_seq = 0
        proc = self.conn = QProcess(self)
        proc.started.connect(lambda: self._send("PING", callback=self._connected))
        proc.readyReadStandardOutput.connect(self._read)
        proc.readyReadStandardError.connect(self._stderr)
        proc.errorOccurred.connect(self._process_error)
        proc.finished.connect(self._finished)
        self.status_label.setText("Connecting…")
        self._controls()
        proc.start(self.binary, [host, str(port), "--machine"])

    def _connected(self, fields):
        """Called after the initial PING reply arrives: mark connection ready and enable buttons."""
        self.connected = True
        self.status_label.setText("Connected")
        self._log("Connected. Register or log in.")
        self._controls()

    def _stderr(self):
        """Copy human-readable notices/errors from the C client error pipe into Activity."""
        if self.sender() == self.conn and self.conn:
            message = bytes(self.conn.readAllStandardError()).decode(errors="replace").strip()
            self._log(message)

    def _process_error(self, error):
        """Reset the window if the C client program could not be started."""
        if self.sender() == self.conn and error == QProcess.FailedToStart:
            self._close(f"Cannot start {self.binary}. Build the client or use --client.")

    def _finished(self):
        """Called when the C client exits: close cleanly and ask the user to reconnect."""
        if self.sender() == self.conn:
            self._close("Connection ended. Reconnect and log in again.")

    def disconnect(self):
        """Disconnect button action: stop the C client and clear all session state."""
        self._close("Disconnected")

    def _close(self, reason):
        """Stop the C client process, clear account/room state, and log the reason."""
        proc, self.conn = self.conn, None
        self.timeout.stop()
        self.pending.clear()
        self.connected = False
        self._reset_account()
        self.status_label.setText("Disconnected")
        self._log(reason)
        if proc:
            if proc.state() != QProcess.NotRunning:
                proc.closeWriteChannel()
                if not proc.waitForFinished(350):
                    proc.kill()
                    proc.waitForFinished(1000)
            proc.deleteLater()

    def closeEvent(self, event):
        """Close the window cleanly: disconnect the C client process first."""
        self.disconnect()
        super().closeEvent(event)

    def _send(self, command, fields=None, callback=None):
        """Encode one command via machine.py, write it to the C client pipe, and queue its callback.

        Starts a 15-second reply timeout while waiting for the server answer.
        """
        if not self.conn or (not self.connected and command != "PING"):
            self._log("Connect to the server first.")
            return
        try:
            line = encode_command(command, fields or {})
        except ValueError as error:
            self._log(str(error))
            return
        if self.conn.write(line) != len(line):
            self._close("Could not send command")
            return
        if not self.pending:
            self.timeout.start(15000)
        self.pending.append((command, callback))

    def _read(self):
        """Read output from the C client pipe and process every decoded block.

        Logic:
          - Update local clock offset whenever a message includes server_time.
          - Route EVT blocks to _handle_event() immediately.
          - For RES blocks, check the sequence number increases (never reusing old
            replies), pop the matching callback, and log only safe error text.
        """
        proc = self.conn
        if not proc or self.sender() != proc:
            return
        try:
            for kind, key, code, fields in self.decoder.feed(bytes(proc.readAllStandardOutput())):
                if proc != self.conn:
                    return
                if "server_time" in fields:
                    self.offset = int(fields["server_time"]) - time.monotonic()
                if kind == "EVT":
                    self._handle_event(key, fields)
                    continue
                # client.c serializes commands and checks each wire sequence.
                # Automatic heartbeats consume sequence numbers without a reply here.
                if not self.pending or key <= self.last_seq:
                    raise ValueError("Unexpected response sequence")
                self.last_seq = key
                command, callback = self.pending.popleft()
                self.timeout.stop()
                if self.pending:
                    self.timeout.start(15000)
                if code != 200:
                    reason = fields.get("msg", "request failed").replace("_", " ")
                    self._log(f"{command} failed ({code}) — {reason}")
                    if command == "PING":
                        self._close("Server handshake failed")
                elif callback:
                    callback(fields)
                else:
                    self._log(f"{command} succeeded")
        except (ValueError, KeyError):
            self._close("Invalid client response")

    # -- account & room state / button permissions -------------------------

    def _controls(self):
        """Enable or disable buttons and tabs based on current state and role.

        Rules: disconnected -> only Connect; logged in -> rooms/search/history;
        owner -> Kick/New item/Delete waiting item; buyer -> Bid/Buy Now on active item.
        """
        self.connect_btn.setEnabled(self.conn is None)
        self.disconnect_btn.setEnabled(self.conn is not None)
        self.host_edit.setEnabled(self.conn is None)
        self.port_edit.setEnabled(self.conn is None)
        for name in ("Register", "Log in"):
            self.buttons[name].setEnabled(self.connected and not self.logged_in)
        for name in ("Change password", "Log out", "Refresh", "Search..."):
            self.buttons[name].setEnabled(self.logged_in)
        for name in ("Create room", "Join selected"):
            self.buttons[name].setEnabled(self.logged_in and not self.room_id)
        self.tabs.setTabEnabled(1, self.logged_in)
        self.tabs.setTabEnabled(2, self.logged_in)
        owner = bool(self.room_id and self.owner_id == self.user_id)
        self.role_label.setText(f"Room ID: {self.room_id}" if self.room_id else "Join a room to bid")
        for name in ("Leave room", "Refresh items"):
            self.buttons[name].setEnabled(bool(self.room_id))
        self.item_filter.setEnabled(bool(self.room_id))
        for name in ("Kick user id...", "New item"):
            self.buttons[name].setEnabled(owner)
        item = self._selected(self.items_table, self.item_rows)
        self.buttons["Delete item"].setEnabled(owner and item.get("status") == "PENDING")
        can_bid = bool(self.room_id and not owner and item.get("status") == "ACTIVE"
                       and self._int(item.get("id")) == self.current_item)
        self.amount_edit.setEnabled(can_bid)
        self.buttons["Bid"].setEnabled(can_bid)
        self.buttons["Buy Now"].setEnabled(can_bid)

    def _reset_room(self):
        """Leave the current room on screen: clear room/item/bid state and go back to the Lobby tab."""
        self.room_id = self.owner_id = 0
        self._room_deadline({})
        self.current_item = self.ends_at = 0
        self.item_bidders.clear()
        self.item_rows.clear()
        self.items_table.setRowCount(0)
        self.member_rows.clear()
        self.members_table.setRowCount(0)
        self.item_filter.setCurrentIndex(0)
        self.amount_edit.clear()
        self.room_info.setText("Select a room to see its details.")
        self.auction_label.setText("No active auction")
        self.clock_label.clear()
        self.tabs.setCurrentIndex(0)
        self._controls()

    def _reset_account(self):
        """Clear logged-in account, rooms, history, and statistics; also reset room state."""
        self.logged_in = False
        self.user_id = 0
        self.username = ""
        self.usernames.clear()
        self.offset = 0
        self.account_label.setText("Not logged in")
        self.room_rows.clear()
        self.rooms_table.setRowCount(0)
        self.history_table.setRowCount(0)
        self.filter_box.setCurrentIndex(0)
        for label in self.stat_labels.values():
            label.setText("–")
        self._reset_room()

    def _tab_changed(self, index):
        """Auto-refresh the data for the tab the user just opened (only when logged in)."""
        if not self.logged_in:
            return
        if index == 0:
            self.refresh_rooms()
        elif index == 1:
            self.refresh_items()
            if self.room_id:
                self.refresh_room_info()
        elif index == 2:
            self.refresh_history()
            self.refresh_stats()

    def _credentials(self, title, command, callback):
        """Shared popup for username/password commands (REGISTER and LOGIN)."""
        fields = self.ask_form(title, [
            ("username", "Username", "", False),
            ("password", "Password", "", True),
        ])
        if fields:
            self._send(command, fields, callback)

    def register_dialog(self):
        """Open the Register form and show a short success message from the reply."""
        self._credentials("Register", "REGISTER", lambda f: self._log(
            f"Registered {f['username']}. Log in to continue."))

    def login_dialog(self):
        """Open the Log in form; on success run _after_login()."""
        self._credentials("Log in", "LOGIN", self._after_login)

    def _after_login(self, fields):
        """Save user ID/name, switch UI to logged-in state, and load the room list."""
        self.logged_in = True
        self.user_id = int(fields["user_id"])
        self.username = fields["username"]
        self.usernames[self.user_id] = self.username
        self.account_label.setText(f"{self.username} · UID: {self.user_id}")
        self._log(f"Logged in as {self.username}.")
        self._controls()
        self.refresh_rooms()

    def change_password_dialog(self):
        """Open the Change password form with masked old/new password boxes."""
        fields = self.ask_form("Change password", [
            ("old_password", "Old password", "", True),
            ("new_password", "New password", "", True),
        ])
        if fields:
            self._send("CHANGE_PASS", fields, lambda _: self._log("Password changed."))

    def logout(self):
        """Send LOGOUT; the server reply then runs _after_logout()."""
        self._send("LOGOUT", callback=self._after_logout)

    def _after_logout(self, fields):
        """Clear account/room state after a successful logout."""
        self._reset_account()
        self._log("Logged out.")

    @staticmethod
    def _selected(table, rows):
        """Return the full row dictionary for the table's selected row (or {} if none)."""
        index = table.currentRow()
        return rows[index] if 0 <= index < len(rows) else {}

    @staticmethod
    def _fill(table, rows, columns, storage=None):
        """Replace table rows using a column formatter and remember them in storage.

        Logic: blocks selection signals while refilling, then re-selects the
        previously selected item (if it is not already SOLD/UNSOLD) and shows
        the row description as a tooltip.
        """
        previous = App._selected(table, storage or []).get("id")
        table.blockSignals(True)
        table.setRowCount(0)
        table.setRowCount(len(rows))
        if storage is not None:
            storage[:] = rows
        for i, row in enumerate(rows):
            for j, value in enumerate(columns(row)):
                cell = QTableWidgetItem(str(value))
                cell.setToolTip(row.get("description") or str(value))
                table.setItem(i, j, cell)
            if previous and row.get("id") == previous and row.get("status") not in ("SOLD", "UNSOLD"):
                table.selectRow(i)
        table.blockSignals(False)

    def _owner_text(self, owner_id):
        """Return known owner username, or 'UID: <id>' when the server only sends an ID."""
        uid = self._int(owner_id)
        return self.usernames.get(uid) or f"UID: {uid}"

    def _bidder_text(self, item_id):
        """Return the current highest bidder username, or 'UID: <id>' / '–' if unknown."""
        uid = self.item_bidders.get(self._int(item_id))
        if not uid:
            return "–"
        return self.usernames.get(uid) or f"UID: {uid}"

    def refresh_rooms(self):
        """Request the room list from the server when logged in."""
        if self.logged_in:
            self._send("ROOM_LIST", callback=self._after_rooms)

    def _after_rooms(self, fields):
        """Fill the room table from the reply and refresh current room details if inside one."""
        rows = self._list_rows(fields, "room")
        for r in rows:
            uname = r.get("owner_username")
            if uname:
                self.usernames[self._int(r.get("owner_id"))] = uname
        self._fill(self.rooms_table, rows, lambda r: (
            r["id"], r["name"], self._owner_text(r["owner_id"]), r["member_count"],
            "Yes" if r["is_private"] == "1" else "No"), self.room_rows)
        if self.room_id:
            self.refresh_room_info()

    def _room_selected(self):
        """When a room row is clicked in the Lobby, ask the server for its details."""
        if self.logged_in and not self.room_id:
            self.refresh_room_info()

    def refresh_room_info(self):
        """Send ROOM_INFO for the current room, or for the selected Lobby room."""
        selected = self._selected(self.rooms_table, self.room_rows)
        room_id = self.room_id or selected.get("id")
        if room_id:
            self._send("ROOM_INFO", {"room_id": room_id}, self._after_room_info)

    def _after_room_info(self, fields):
        """Show room details text; if inside the room, also update owner ID and seller-away timer."""
        room_id = int(fields["room_id"])
        selected = self._selected(self.rooms_table, self.room_rows)
        if room_id != (self.room_id or self._int(selected.get("id"))):
            return
        if self.room_id:
            self.owner_id = int(fields["owner_id"])
            self._room_deadline(fields)
            self._update_members(fields)
            self._controls()
        if fields.get("owner_username"):
            self.usernames[self._int(fields.get("owner_id"))] = fields["owner_username"]
        count = fields["member_count"]
        members = "1 member" if count == "1" else f"{count} members"
        self.room_info.setText(
            f"Room ID: {room_id} · {fields['name']} · Owner: {self._owner_text(fields['owner_id'])} · "
            f"{members} · {fields['description']}")

    def _update_members(self, fields):
        """Fill the Room tab's Members table from ROOM_INFO member fields (Seller first)."""
        if "members_count" not in fields:
            return
        count = self._int(fields.get("members_count"))
        rows = []
        for i in range(count):
            uid = self._int(fields.get(f"member_{i}_id"))
            uname = fields.get(f"member_{i}_username", "")
            if uid > 0:
                if uname:
                    self.usernames[uid] = uname
                role = "Seller" if uid == self.owner_id else "Buyer"
                rows.append({"id": str(uid), "username": uname or f"UID: {uid}", "role": role})
        rows.sort(key=lambda r: (0 if r["role"] == "Seller" else 1, self._int(r["id"])))
        self._fill(self.members_table, rows, lambda r: (
            r["username"], r["id"], r["role"]), self.member_rows)

    def create_room_dialog(self):
        """Ask for room details (blank password = public) and send ROOM_CREATE.

        The server auto-joins the creator as Seller, so the reply goes straight
        to _after_join() without sending a second ROOM_JOIN command.
        """
        fields = self.ask_form("Create room", [
            ("name", "Name", "", False),
            ("description", "Description", "", False),
            ("password", "Password (blank for public)", "", True),
        ])
        if fields:
            self._send("ROOM_CREATE", fields, self._after_join)

    def join_selected(self):
        """Join the selected room, asking for a masked password if it is private."""
        if self.room_id:
            return
        room = self._selected(self.rooms_table, self.room_rows)
        if not room:
            self._log("Select a room first.")
            return
        fields = {"room_id": room["id"]}
        if room["is_private"] == "1":
            password = self.ask_form("Private room", [("password", "Password", "", True)])
            if not password:
                return
            fields.update(password)
        self._send("ROOM_JOIN", fields, self._after_join)

    def _after_join(self, fields):
        """Save room ID, owner/role, seller-away timer, and any active auction from the reply.

        Used for both ROOM_CREATE and ROOM_JOIN so late joiners see live price/clock right away.
        """
        self.room_id = int(fields["room_id"])
        self.owner_id = self._int(fields.get("owner_id"))
        self._room_deadline(fields)
        if "ends_at" in fields:
            bidder = self._int(fields.get("highest_bidder_id"))
            if bidder > 0:
                self.item_bidders[self._int(fields["item_id"])] = bidder
                if fields.get("highest_bidder_name"):
                    self.usernames[bidder] = fields["highest_bidder_name"]
            self._active(fields["item_id"], fields["amount"], fields["ends_at"])
        role = "seller" if self.owner_id == self.user_id else "buyer"
        self._log(f"Joined Room ID: {self.room_id} as {role}.")
        self._controls()
        self.refresh_rooms()
        if self.tabs.currentIndex() == 1:
            self.refresh_items()
        else:
            self.tabs.setCurrentIndex(1)

    def leave_room(self):
        """Send ROOM_LEAVE for the current room."""
        self._send("ROOM_LEAVE", callback=self._after_leave)

    def _after_leave(self, fields):
        """Build the leave message (mentioning the 2-minute rejoin window if present)."""
        message = f"Left Room ID: {self.room_id}."
        if "closes_at_ms" in fields:
            message += " Rejoin within 2 minutes to keep your room open."
        self._left(message)

    def _left(self, message):
        """Log why the room was left, clear room state, and refresh Lobby if shown."""
        self._log(message)
        in_lobby = self.tabs.currentIndex() == 0
        self._reset_room()
        if in_lobby:
            self.refresh_rooms()

    def kick_dialog(self):
        """Ask for a target user ID (owner only) and send ROOM_KICK."""
        selected = self._selected(self.members_table, self.member_rows)
        default_uid = selected.get("id", "") if selected.get("role") != "Seller" else ""
        fields = self.ask_form("Remove member", [("target_user_id", "User ID", default_uid, False)])
        if fields:
            self._send("ROOM_KICK", fields)

    # -- auctions, timers, and live events ---------------------------------

    def refresh_items(self):
        """Request the item list for the current room and selected filter (all/current/upcoming/past)."""
        if self.room_id:
            self._send("ITEM_LIST", {"room_id": self.room_id,
                                     "status": self.item_filter.currentText()}, self._after_items)

    def _after_items(self, fields):
        """Fill the item table from the reply; sync the live auction if an item is ACTIVE."""
        if int(fields["room_id"]) != self.room_id:
            return
        rows = self._list_rows(fields, "item")
        for r in rows:
            bidder = self._int(r.get("highest_bidder_id"))
            if bidder > 0:
                self.item_bidders[self._int(r["id"])] = bidder
                if r.get("highest_bidder_name"):
                    self.usernames[bidder] = r["highest_bidder_name"]
        self._fill(self.items_table, rows, lambda r: (
            r["id"], r["name"], r["status"], self._money(r["start_price"]),
            self._money(r["current_price"]), self._money(r["buy_now_price"]),
            r["duration_sec"], self._bidder_text(r["id"])), self.item_rows)
        for i, row in enumerate(rows):
            if row["status"] == "ACTIVE":
                self._active(row["id"], row["current_price"], row.get("ends_at", self.ends_at))
                if not self._selected(self.items_table, rows):
                    self.items_table.selectRow(i)
        self._controls()

    def _active(self, item_id, amount, ends_at):
        """Show the current active item ID, latest price, and its end timestamp."""
        self.current_item = int(item_id)
        self.ends_at = int(ends_at)
        self.auction_label.setText(f"Item ID: {item_id}  ·  {self._money(amount)} VND")
        self._tick()

    def _room_deadline(self, fields):
        """Start, update, or hide the separate 2-minute seller-away countdown banner."""
        self.room_closes_at = None
        self.room_timer.hide()
        if "closes_at_ms" in fields:
            remaining = int(fields["closes_at_ms"]) - int(fields["server_time_ms"])
            self.room_closes_at = time.monotonic() + remaining / 1000
            self._tick()
            self.room_timer.show()

    def _tick(self):
        """Redraw the active item clock and seller-away countdown every 250 ms."""
        if self.room_closes_at is not None:
            left = max(0, math.ceil(self.room_closes_at - time.monotonic()))
            self.room_timer.setText(
                f"Seller away · Room closes in {left // 60:02d}:{left % 60:02d} "
                "unless the seller returns. Bids and Buy Now still count.")
        if self.ends_at:
            seconds = max(0, math.ceil(self.ends_at - time.monotonic() - self.offset))
            self.clock_label.setText(f"{seconds // 60:02d}:{seconds % 60:02d}")

    def create_item_dialog(self):
        """Open the new-item form (owner only). Empty start time defaults to 0 (start now)."""
        if not self.room_id or self.owner_id != self.user_id:
            self._log("Only the room owner can create items.")
            return
        fields = self.ask_form("New item", [
            ("name", "Name", "", False),
            ("description", "Description", "", False),
            ("start_price", "Start price (VND)", "0", False),
            ("buy_now_price", "Buy Now price (VND)", "", False),
            ("duration_sec", "Duration (seconds)", "60", False),
            ("scheduled_start", "Start time (epoch seconds, 0 for now)", "0", False),
        ])
        if fields:
            fields["scheduled_start"] = fields.get("scheduled_start") or "0"
            self._send("ITEM_CREATE", fields, lambda f: self._log(f"Queued Item ID: {f['item_id']}."))

    def delete_item(self):
        """Ask for Yes/No confirmation, then send ITEM_DELETE for the selected waiting item."""
        item = self._selected(self.items_table, self.item_rows)
        if item and QMessageBox.question(self, "Delete", f"Delete Item ID: {item['id']}?") == QMessageBox.Yes:
            self._send("ITEM_DELETE", {"item_id": item["id"]})

    def place_bid(self):
        """Check the typed amount is whole VND digits, then send BID for the selected item."""
        item = self._selected(self.items_table, self.item_rows)
        amount = self.amount_edit.text().strip()
        if not amount.isascii() or not amount.isdecimal():
            self._log("Enter a bid in whole VND.")
            return
        if item:
            self._send("BID", {"item_id": item["id"], "amount": amount}, self._after_bid)

    def _after_bid(self, fields):
        """Clear the amount box and confirm the accepted bid in Activity."""
        self.amount_edit.clear()
        self._log("Bid accepted.")

    def buy_now(self):
        """Ask for Yes/No confirmation showing the Buy Now price, then send BUY_NOW."""
        item = self._selected(self.items_table, self.item_rows)
        if not item:
            return
        price = self._money(item["buy_now_price"])
        if QMessageBox.question(self, "Buy Now", f"Buy Item ID: {item['id']} for {price} VND?") == QMessageBox.Yes:
            self._send("BUY_NOW", {"item_id": item["id"]})

    def _handle_event(self, name, fields):
        """Handle unsolicited EVT messages pushed by the server.

        Handles session end, room closure, kick, member join/leave (including
        seller-away timer), item start, new bid, 30s time warning, sold/unsold,
        and queue updates, then refreshes the matching table on screen.
        """
        if name == "SESSION_ENDED":
            self._close("Session ended")
            return
        if not self.room_id or int(fields["room_id"]) != self.room_id:
            return
        if name == "ROOM_CLOSED":
            self._left("Room closed. The seller did not return in 2 minutes. "
                       "Unfinished items were canceled. Completed sales still count.")
            return
        if name == "KICKED":
            self._left("The seller removed you from the room.")
            return
        if name in ("USER_JOINED", "USER_LEFT"):
            uid = self._int(fields.get("user_id"))
            uname = fields.get("username", "")
            if uid and uname:
                self.usernames[uid] = uname
            if uid == self.owner_id:
                self._room_deadline(fields)
            action = "joined" if name == "USER_JOINED" else "left"
            self._log(f"{uname} (UID: {fields['user_id']}) {action} the room.")
            self.refresh_rooms()
            return

        item = fields["item_id"]
        item_id = self._int(item)
        if name in ("ITEM_STARTED", "NEW_BID", "TIME_WARNING"):
            self._active(item, fields["amount"], fields["ends_at"])
            price = self._money(fields["amount"])
            if name == "ITEM_STARTED":
                self.item_bidders.pop(item_id, None)
                self._log(f"Item ID: {item} started at {price} VND.")
            elif name == "NEW_BID":
                bidder = self._int(fields.get("user_id"))
                if bidder > 0:
                    self.item_bidders[item_id] = bidder
                    if fields.get("username"):
                        self.usernames[bidder] = fields["username"]
                self._log(f"UID: {fields['user_id']} bid {price} VND on Item ID: {item}.")
            else:
                bidder = self._int(fields.get("user_id"))
                if bidder > 0:
                    self.item_bidders[item_id] = bidder
                    if fields.get("username"):
                        self.usernames[bidder] = fields["username"]
                self._log(f"Item ID: {item} has 30 seconds or less left.")
        elif name in ("ITEM_SOLD", "ITEM_UNSOLD"):
            if name == "ITEM_SOLD":
                bidder = self._int(fields.get("user_id"))
                if bidder > 0:
                    self.item_bidders[item_id] = bidder
                    if fields.get("username"):
                        self.usernames[bidder] = fields["username"]
                self._log(f"Item ID: {item} sold to UID: {fields['user_id']} "
                          f"for {self._money(fields['amount'])} VND.")
            else:
                self.item_bidders.pop(item_id, None)
                self._log(f"Item ID: {item} ended without a bid.")
            self.current_item = self.ends_at = 0
            self.amount_edit.clear()
            self._controls()
            self.auction_label.setText("No active auction")
            self.clock_label.clear()
            if self.tabs.currentIndex() == 2:
                self.refresh_history()
                self.refresh_stats()
        elif name == "QUEUE_UPDATED":
            self._log(f"Item ID: {item} · {fields['action'].lower()}")
        self.refresh_items()

    # -- history & statistics ----------------------------------------------

    def refresh_history(self):
        """Request past auction results using the selected filter (all/bid/won/sold)."""
        if self.logged_in:
            self._send("HISTORY", {"filter": self.filter_box.currentText()}, self._after_history)

    def _after_history(self, fields):
        """Fill the history table: result, final price, seller/winner flags, bid count, highest bid."""
        rows = self._list_rows(fields, "history")
        self._fill(self.history_table, rows, lambda r: (
            r["item_id"], r["name"], r["status"],
            self._money(r["final_price"]) if r["status"] == "SOLD" else "–",
            "Yes" if r["is_seller"] == "1" else "No",
            "Yes" if r["is_winner"] == "1" else "No",
            r["bid_count"], self._money(r["highest_bid"])))

    def refresh_stats(self):
        """Request personal totals (rooms joined, bids, wins, sales, spent, earned)."""
        if self.logged_in:
            self._send("STATS", callback=self._after_stats)

    def _after_stats(self, fields):
        """Show personal statistics numbers formatted with thousands separators."""
        for key, label in self.stat_labels.items():
            label.setText(self._money(fields[key]))


def main():
    """Parse command-line options (host, port, client binary, --connect), show the window, run Qt loop."""
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--host", default="127.0.0.1")
    parser.add_argument("--port", type=int, default=9000)
    parser.add_argument("--client", help="Path to the compiled auction_client")
    parser.add_argument("--connect", action="store_true", help="Connect at startup")
    args = parser.parse_args()
    app = QApplication([sys.argv[0]])
    window = App(args.host, args.port, args.client)
    window.show()
    if args.connect:
        window.connect()
    return app.exec()


if __name__ == "__main__":
    sys.exit(main())
