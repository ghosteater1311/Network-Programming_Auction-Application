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
