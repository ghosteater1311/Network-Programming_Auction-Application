## Nguyen Duc Anh - 20235890

Task: GUI, C Client and full protocol for both side. The server socket loop, database and auction decisions are outside my task.
Based on allocation.png:

### My estimated points by function

| Marking guide item        | Total |        My part | What I cover                                    |
| :------------------------ | ----: | -------------: | :---------------------------------------------- |
| Stream handling           |     1 |           1.00 | Shared framing, partial reads and writes.       |
| Server socket I/O         |     2 |           0.00 | Server network loop.                            |
| Registration and accounts |     2 |           0.50 | Registration and password messages.             |
| Login and sessions        |     2 |           0.50 | Login state, heartbeat and reconnect.           |
| Room access control       |     1 |           0.25 | Password fields and access errors.              |
| Create rooms              |     1 |           0.25 | Owner ID and automatic entry.                   |
| List rooms                |     1 |           0.25 | Read room rows and details.                     |
| Create auction items      |     2 |           0.50 | Item fields and queue updates.                  |
| Delete auction items      |     1 |           0.25 | Delete request and result.                      |
| Join auction rooms        |     2 |           0.50 | Entry, role and active auction data.            |
| Bidding                   |     2 |           0.50 | Request ID, reply and live price.               |
| Buy Now                   |     1 |           0.25 | Purchase request and sale result.               |
| Activity logging          |     1 |           0.00 | Server logging is outside my task.              |
| Time warning and reset    |     2 |           0.50 | Read the server time and new deadline.          |
| Graphical user interface  |     3 |           3.00 | Qt screens, controls and link to C.             |
| **Fixed total**     |       | **8.25** | **My estimate before advanced features.** |



---

# Group allocation check

The Member C section above is kept as it was. This balanced group proposal repeats C’s numbers so the full 24-point split can be checked in one place.

## Members

| Member | Name | Main role |
|---|---|---|
| A | Phan Thanh Tuan (20236011) | Server core and selected feature integration |
| B | Bùi Quang Minh (20235971) | Database and selected business logic |
| C | Nguyen Duc Anh (20235890) | GUI, C client and application protocol |

The names are from the group slides. Member B's role is described in the [server logic report](Member_B_Server_Logic_Report.docx) and [presentation](Online-Auction-System-Member-B_-Server-Business-Logic.pptx). Member C's estimate is in the [client report](client/report.md) and [client design](client/client.tex).

## Fixed point allocation

| Marking guide item | Group points | Member A | Member B | Member C |
|---|---:|---:|---:|---:|
| Stream handling | 1 | 0.00 | 0.00 | 1.00 |
| Server socket I/O | 2 | 2.00 | 0.00 | 0.00 |
| Account registration and management | 2 | 0.75 | 0.75 | 0.50 |
| Login and session management | 2 | 0.75 | 0.75 | 0.50 |
| Access control for auction rooms | 1 | 0.25 | 0.50 | 0.25 |
| Creating auction rooms | 1 | 0.25 | 0.50 | 0.25 |
| Listing auction rooms | 1 | 0.25 | 0.50 | 0.25 |
| Creating auction items | 2 | 0.50 | 1.00 | 0.50 |
| Deleting auction items | 1 | 0.25 | 0.50 | 0.25 |
| Joining auction rooms | 2 | 0.50 | 1.00 | 0.50 |
| Bidding | 2 | 0.75 | 0.75 | 0.50 |
| Direct purchase (Buy Now) | 1 | 0.25 | 0.50 | 0.25 |
| Activity logging | 1 | 1.00 | 0.00 | 0.00 |
| Time warning and auction time reset | 2 | 0.25 | 1.25 | 0.50 |
| Graphical user interface | 3 | 0.00 | 0.00 | 3.00 |
| **Fixed total** | **24** | **7.75** | **8.00** | **8.25** |

Each row adds up to the value in the group rubric in [allocation.png](allocation.png). The member totals add up to all 24 fixed points.

### How I calculated the split

Member C's table assigns 1 point for stream handling, 3 points for the GUI and one quarter of the 17 points across the shared features. This gives C 4.25 shared points: 0.50 for each 2-point rubric item and 0.25 for each 1-point item. C's fixed total is 1 + 3 + 4.25 = 8.25 points.

Member C has 8.25 fixed points, which leaves 15.75 for A and B. An equal split is 7.875 points each. Using quarter-point steps, this proposal gives A 7.75 and B 8.00, a difference of 0.25 points. A covers the network and logging core plus selected request-handling work. B covers database and business rules plus selected request-handling work.

Member B's report gives an earlier estimate of 11.75 fixed points and 5.00 advanced points, with estimates for individual marking-guide items and five advanced features. This balanced proposal changes that estimate. The report does not propose a split of those points between A and B, so the row split for A and B is a proposal based on their roles. The group should confirm it before submission.

The arithmetic is 7.75 for A, plus 8.00 for B, plus 8.25 for C, which equals 24.00 fixed points.

## Advanced points

The marking guide lists 2 to 10 points for advanced features, separate from the 24 fixed points above. This proposal splits B's 5.00 proposed advanced points evenly between A and B.

| Advanced feature | Member A | Member B | Proposed total |
|---|---:|---:|---:|
| Server restart recovery and seller return timer | 2.50 | 0.00 | 2.50 |
| Concurrent bid handling and private-room rules | 0.00 | 2.50 | 2.50 |
| **Advanced total** | **2.50** | **2.50** | **5.00** |

Member B's report lists five advanced features at 1.00 point each: SQLite database integration, auction history, user statistics, advanced room management, and item search and scheduling. The feature split above is a different proposal for the group to confirm.

With these advanced points, A has 7.75 + 2.50 = 10.25 proposed points. B has 8.00 + 2.50 = 10.50. C's advanced points are not assigned here.

## Member A — proposed work

| Task | Proposed fixed points | Evidence or source area |
|---|---:|---|
| Server socket I/O and `epoll` network loop | 2.00 | `server/src/net.c` |
| Activity logging | 1.00 | `server/src/log.c` |
| Registration and login request handling | 1.50 | `server/src/dispatch.c`, `server/src/session.c`, shared work with B |
| Room access, create, list and join integration | 1.25 | `server/src/modules.c`, shared work with B |
| Item create/delete and bid/Buy Now integration | 1.75 | `server/src/modules.c`, shared work with B |
| Auction time warning/reset integration | 0.25 | `server/src/timer.c`, shared work with B |
| **Fixed total** | **7.75** | **Proposed** |

This gives A the network, dispatch and event integration tasks. B can work on the database and business rules at the same time. The documents do not include an individual report for A, so the work and point values need group confirmation.

## Member B — proposed work

| Task | Proposed fixed points | Evidence or source area |
|---|---:|---|
| Registration and login data and rules | 1.50 | `server/src/account.c`, `server/src/db.c` |
| Room access, creation, listing and membership rules | 2.50 | `server/src/room.c`, `server/src/db.c` |
| Item creation, deletion and queue rules | 1.50 | `server/src/item.c`, `server/src/db.c` |
| Bid, Buy Now and auction timer rules | 2.50 | `server/src/auction.c`, `server/src/timer.c` |
| **Fixed total** | **8.00** | **Proposed** |

The feature slices above are B's business-rule and database work. A's dispatch and event integration can be developed in parallel against the shared server interfaces. B's report describes the wider server business layer; the balanced point split above is a new proposal.

### Main responsibilities described in Member B's report

### Main responsibilities

| Area | Work described in Member B's report | Main files |
|---|---|---|
| Database | Set up SQLite, create the schema, use transactions and save auction data. | `server/src/db.c`, `server/sql/schema.sql` |
| Accounts | Register users, check credentials, return account details and change passwords. Store salted password hashes. | `server/src/account.c` |
| Rooms | Create rooms, check public and private access, manage membership, check owner rights and remove members. Create the room and add its owner in one transaction. | `server/src/room.c` |
| Items | Add and remove items, list and search them, and choose the next item in the queue. | `server/src/item.c` |
| Auction rules | Check bids, process Buy Now, update prices, manage auction timers, and record winners or unsold items. | `server/src/auction.c`, `server/include/auction.h` |
| History and statistics | Show completed auctions and each user's auction activity. | `server/src/history.c` |
| Server handlers | Connect business operations to command handlers and send auction events to room members. | `server/src/modules.c` |

### Design and implementation details

The database has six tables for users, rooms, items, bids, room visits and seller return deadlines. Foreign keys and checks protect stored data. A partial unique index allows only one active item in each room. SQL statements bind user values instead of adding them directly to SQL text.

Account passwords use a random salt and a SHA-256 hash. The report says a production system should use a slower password-hashing method and encrypted network traffic.

Each user can be in one room at a time. A private room needs its password. When the server creates a room, it also enters the owner into the room. Only the owner who is in the room can add items. The owner can remove other members.

Each room runs one active auction. Items move through `PENDING`, `ACTIVE`, `SOLD`, `UNSOLD` or `DELETED`. A bid must be at least 10,000 VND above the current price. A bid at or above the Buy Now price ends the item at that price.

The server uses a database transaction when it accepts a bid. It checks that the item is active and its price has not changed before saving the bid. The server sends `NEW_BID` after it commits the change.

The auction sends one warning when 30 seconds or less remain. A valid late bid can reset the item timer to 30 seconds. It does not extend the seller's separate two-minute return time. If the seller does not return, the room closes and unfinished items are canceled. Completed sales stay in history.

Users can view finished auctions and filter by all items, items they bid on, won or sold. Statistics include rooms joined, accepted bids, items won, money spent, items sold and money earned.

### Testing evidence in Member B's report

The report separates earlier test results from checks on the supplied final snapshot. The results below describe B's reported code snapshot. They do not confirm that this new balanced task split has been accepted by the group.

| Check | Result | Note |
|---|---|---|
| Earlier business unit tests | 125 / 125 passed | Recorded on 4 December 2026 for an earlier server build. |
| Earlier real server integration | 20 / 20 passed | Earlier build. |
| Earlier stress tests with 50 and 100 clients | 11 / 11 stages each | Earlier build. |
| Earlier test with 20 identical bids | 1 accepted and 19 rejected | Earlier build. |
| Earlier 50-client Valgrind stress test | 0 errors and 0 bytes at exit | Earlier build. |
| Earlier AddressSanitizer and UndefinedBehaviorSanitizer suites | Passed | The report does not list separate totals. |
| Final snapshot `make unit` | 143,541 checks, 0 failures | Checked on the supplied snapshot. |
| Final snapshot `make itest-stub` | 30 tests, 0 failures | Checked on the supplied snapshot. |
| Final schema check | Six tables, integrity check passed | Checked with Python SQLite. |
| Final full `make test` | Blocked by missing `sqlite3.h` | The report recommends a Linux environment with SQLite development files. |

The earlier stress and timing results are not results from the final snapshot. Member B's report recommends running `make test`, `make stress100` and `make SAN=1 test` in the project Linux environment before submission.

## Sources and limits

- [Group allocation image](allocation.png)
- [Member B server logic report](Member_B_Server_Logic_Report.docx)
- [Member B presentation](Online-Auction-System-Member-B_-Server-Business-Logic.pptx)
- [Member C client report](client/report.md)
- [Member C client design](client/client.tex)
- [Group checkpoint slides](slide_template/slide.pdf)

Member B's report uses final snapshot `b8ee8d7d6aaa07b45ce86ce165f248147a15bbc4` as its baseline. It says that snapshot has no Git history to prove who made every later integrated change. Confirm the balanced A/B task split and point estimates with the group before submission.
