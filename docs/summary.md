
1. Title and checkpoint goal
   Team members and roles. In one sentence: “Our system lets multiple clients join an auction room, bid in real time, and see the winner.” Say upfront that the live demo uses the C CLI.
2. Requirements and auction rules
   Show the main flow: register → log in → join room → list item → bid → see result. Distinguish room owner, item seller, and bidder. Say that self-bidding is blocked. If your team agrees on owner-only listing, label it as an intended rule that is not enforced yet.
3. System architecture
   Draw two native macOS C clients connecting over TCP to a C server in Ubuntu/Kiri. Show SQLite behind the server. Add the PySide6 GUI with a dashed arrow to the C client and label it in progress. Mark TCP port 9000 and show which parts run on which OS.
4. Network protocol: one bid
   Move the bid slide we drafted here. Show the four-byte big-endian payload length, a BID request, the matching RES, and the separate EVT NEW_BID broadcast. Explain why TCP reads can split a message or contain more than one.
5. Server design and auction lifecycle
   Show TCP/epoll → frame parser → command handler → auction logic → SQLite + events. Add a small state diagram: PENDING → ACTIVE → SOLD / UNSOLD. The server controls the timer, checks bids, and announces the winner. Ending an item does not close the room.
6. Data design: what survives an auction
   Use a small diagram: users → rooms → items → bids. Label rooms.owner_id, items.seller_id, items.winner_id, items.final_price, and bids.item_id/user_id/amount. Show how HISTORY filter=won finds finished wins. Keep full SQL in the appendix.
7. Client design: how the live update appears
   Show terminal input → CLI parser → C client core → TCP. In the other direction, the core reads replies and events and prints them. Explain that the GUI is intended to reuse the same C client in machine mode; don’t show it as working yet.
8. Implementation status and team contributions
   Use a table: Feature / Teammate / Status / Evidence. Mark the rehearsed Linux server + two Mac CLI clients, room flow, bid broadcast, low-bid rejection, self-bid rejection, and sale result. Mark the GUI and any agreed owner-only listing change as pending. If you report 70–80%, show which agreed milestones you counted; don’t use it as an unsupported estimate.
9. Live demo (switch to the terminals)
   Pre-start the server and log in both clients. Start an item, place a valid bid, and show it appear in the other client. Try a lower bid: show 409 and the unchanged price. Then show ITEM_SOLD, the winner’s history, and optionally ROOM_INFO with two members still in the room. Keep the 403 kick or self-bid test ready for questions.
10. Remaining work and next checkpoint
    Repair and retest the GUI with the working C client. Agree on who can list items, enforce the rule on the server if needed, and add a regression test. Close with what already works today, not what you hope to claim later.

Optional appendix: full message and error-code table, SQLite schema, test logs you can reproduce, and the CLI run commands. I’d split speaking by ownership: server/data, protocol/client, and live demo. Fill in the actual team names rather than making the deck about one person.
