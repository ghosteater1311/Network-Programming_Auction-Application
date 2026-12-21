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

## Bui Quang Minh - 20235971

Task: Server Business Logic, SQLite Database, Account Management, Room Management, Item Management, Auction Engine, History, Statistics and Unit Testing.

Based on allocation.png:

### My estimated points by function

| Marking guide item | Total | My part | What I cover |
| :--- | ---: | ---: | :--- |
| Stream handling | 1 | 0.00 | Outside my task. |
| Server socket I/O | 2 | 0.00 | Outside my task. |
| Registration and accounts | 2 | 1.50 | Registration, profile management and password hashing. |
| Login and sessions | 2 | 1.00 | Authentication and account verification. |
| Room access control | 1 | 0.75 | Room permissions and password validation. |
| Create rooms | 1 | 0.75 | Room creation and database persistence. |
| List rooms | 1 | 0.75 | Room queries and room information. |
| Create auction items | 2 | 1.50 | Item validation, creation and queue management. |
| Delete auction items | 1 | 0.75 | Item deletion and permission validation. |
| Join auction rooms | 2 | 1.50 | Room membership and access validation. |
| Bidding | 2 | 1.50 | Bid validation, price updates and winner determination. |
| Buy Now | 1 | 0.75 | Direct purchase and auction finalization. |
| Activity logging | 1 | 0.00 | Outside my main task. |
| Time warning and reset | 2 | 1.00 | Auction deadline extension and expiration logic. |
| Graphical user interface | 3 | 0.00 | Outside my task. |
| **Fixed total** | | **11.75** | **My estimate before advanced features.** |

### Advanced features

| Advanced feature | My part | What I cover |
| :--- | ---: | :--- |
| SQLite database integration | 1.00 | Database schema and persistent storage. |
| Auction history | 1.00 | Completed auction history and participation filters. |
| User statistics | 1.00 | User activity and financial statistics. |
| Advanced room management | 1.00 | Room ownership, membership and member removal. |
| Item search and scheduling | 1.00 | Search filters, scheduled auctions and queue management. |
| **Advanced total** | **5.00** | |
| **Total estimated contribution** | **16.75** | Subject to group confirmation. |

