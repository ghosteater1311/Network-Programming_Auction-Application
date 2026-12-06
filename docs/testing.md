
# Online Auction System — Testing and Validation

## 1. Overview

This document describes the server-side testing strategy and recorded results for the Online Auction System, a Network Programming capstone project at SoICT, HUST. Testing covers the networking core, business logic, database integrity, protocol integration, concurrent bidding, and memory safety.

## 2. Testing Environment

| Component | Configuration |
|---|---|
| Operating system | Ubuntu 24.04.5 LTS (Docker) |
| Architecture | ARM64 (aarch64) |
| Kernel | 6.10.14-linuxkit |
| Compiler | GCC 13.3.0 |
| Language standard | C11 |
| Python | 3.12.3 |
| Valgrind | 3.22.0 |
| Libraries | SQLite3, OpenSSL libcrypto |
| Working directory | `/app` |

## 3. Build and Test Instructions

Run all commands from the repository root in the Linux environment. Required tools include a C compiler, Make, Python 3, SQLite3 and OpenSSL development libraries, and Valgrind for memory analysis.

```bash
make clean
make -j4
make test
make itest-stub
make stress
make stress100
```

| Target | Purpose |
|---|---|
| `make` | Build the real server |
| `make unit` | Core unit tests |
| `make unit-business` | Business logic unit tests |
| `make itest` | Real server integration tests |
| `make itest-stub` | Network core integration tests using stub modules |
| `make test` | Core and business unit tests plus real integration tests |
| `make stress` | Stress test with 50 test clients by default |
| `make stress CLIENTS=100` | Configure the stress client count |
| `make stress100` | Stress test with 100 test clients |
| `make clean` | Remove build and build-san directories |

Normal binaries are generated in `build/`; sanitizer binaries are generated in `build-san/`. Compilation uses strict warnings, including `-Wall`, `-Wextra`, `-Wshadow`, `-Wconversion`, and `-Werror`.

## 4. Core Unit Testing

Source files are located in `tests/unit/`.

| Module | Checks | Failed |
|---|---:|---:|
| Buffer (`test_buf.c`) | 6,654 | 0 |
| Frame (`test_frame.c`) | 35 | 0 |
| Protocol (`test_proto.c`) | 112,861 | 0 |
| Timer (`test_timer.c`) | 44,334 | 0 |
| **Total** | **163,884** | **0** |

Protocol fuzz testing processed 400,000 inputs: 33,150 accepted and 366,850 rejected, with no crash reported. Fuzz inputs and assertion checks are separate metrics and should not be added as independent test cases.

## 5. Business Logic Unit Testing

| Module / source | Numbered tests | Passed |
|---|---:|---:|
| Database — `tests/test_db.c` | 8 | 8 |
| Account — `tests/test_account.c` | 15 | 15 |
| Room — `tests/test_room.c` | 20 | 20 |
| Item — `tests/test_item.c` | 25 | 25 |
| Auction — `tests/test_auction.c` | 26 | 26 |
| History — `tests/test_history.c` | 31 | 31 |
| **Total** | **125** | **125** |

Coverage includes:

- **Database:** connection, schema initialization, uniqueness, foreign keys, transaction commit and rollback.
- **Account:** registration, duplicate usernames, credential validation, login, profile retrieval and password changes.
- **Room:** public/private rooms, password validation, membership, single-room restriction, owner permissions and kicking.
- **Item:** creation, input validation, queue ordering, listing, keyword/time search, and authorized deletion.
- **Auction:** scheduled start, minimum bid validation, seller/outsider rejection, highest bidder updates, event generation, warning deadlines, 30-second extension, single active item, automatic next item, Buy Now, sold and unsold outcomes.
- **History:** buyer/seller history, filters, accepted bids, distinct room counts, wins, spending, sales and earnings.

The UNIQUE and FOREIGN KEY constraint errors printed by the database test are expected negative-test outcomes, not test failures.

## 6. Integration Testing

### 6.1 Real Server Integration

Script: `tests/integration/real_integration_test.py`

```bash
make itest
```

| ID | Scenario | Result |
|---:|---|---|
| 01 | Server connection | PASS |
| 02 | Access control | PASS |
| 03 | Register and login | PASS |
| 04 | Duplicate username | PASS |
| 05 | Create room | PASS |
| 06 | List rooms | PASS |
| 07 | Join room | PASS |
| 08 | Room information | PASS |
| 09 | Create item | PASS |
| 10 | Auction started | PASS |
| 11 | Reject seller bidding | PASS |
| 12 | Reject insufficient bid | PASS |
| 13 | Accept valid bid | PASS |
| 14 | Broadcast NEW_BID | PASS |
| 15 | Buy Now | PASS |
| 16 | Broadcast ITEM_SOLD | PASS |
| 17 | Buyer history | PASS |
| 18 | Buyer statistics | PASS |
| 19 | Seller statistics | PASS |
| 20 | Leave room and logout | PASS |

**Result: 20/20 passed.** The test exercises the real TCP server, business modules and SQLite database together.

### 6.2 Stub Integration

Script: `tests/integration/integration_test.py`

```bash
make itest-stub
```

**Result: 30/30 passed.** Coverage includes fragmented and combined TCP frames, malformed requests, frame limits, escaping, session handling, duplicate login, heartbeat and login deadlines, room event isolation, slow consumers, client limits, disconnects, log handling, port conflicts and graceful shutdown. Stub tests isolate the networking core; they do not replace real business logic integration tests.

## 7. Stress Testing

Script: `tools/stress_test.py`

```bash
make stress
make stress100
```

Each run uses an additional seller connection, a temporary test database, and 20 concurrent bidders. The eleven stages are:

1. Server connection.
2. Concurrent client connections.
3. Concurrent registration and login.
4. Room creation.
5. Concurrent room joining.
6. Concurrent PING requests.
7. Auction item creation.
8. Concurrent identical bids.
9. Buy Now.
10. Server responsiveness after load.
11. Room departure and logout.

### 7.1 Representative Normal-Build Results

| Metric | 50 clients | 100 clients |
|---|---:|---:|
| Room members including seller | 51 | 101 |
| PING requests | 500 | 1,000 |
| Failed PING requests | 0 | 0 |
| Mean PING latency (ms) | 1.145 | 1.572 |
| Maximum PING latency (ms) | 6.716 | 11.142 |
| PING throughput (requests/s) | 16,858.41 | 18,983.63 |
| Concurrent bidders | 20 | 20 |
| Accepted identical bids | 1 | 1 |
| Rejected identical bids | 19 | 19 |
| Total runtime (s) | 4.371 | 4.637 |
| Stages passed | 11/11 | 11/11 |

These are representative recorded runs, not averages across repeated experiments.

### 7.2 Concurrent Bidding Correctness

Twenty clients submit the same bid of 110,000 VND against an initial price of 100,000 VND. Exactly one bid is accepted; the remaining nineteen are rejected because the price has already increased. No unexpected responses were reported. Buy Now succeeds, the server remains responsive, and room membership is cleaned up after logout.

## 8. Valgrind Memory Analysis

Build the normal server before running Valgrind. For example, the following wrapper enables memory checks while allowing the integration and stress scripts to launch the server with their own arguments.

```bash
cat > /tmp/auction-valgrind <<'SH'
#!/bin/sh
exec valgrind --leak-check=full --show-leak-kinds=all \
    --track-origins=yes --error-exitcode=1 \
    --log-file=/tmp/auction-valgrind-%p.log \
    /app/build/auction_server "$@"
SH
chmod +x /tmp/auction-valgrind
python3 tests/integration/real_integration_test.py /tmp/auction-valgrind
python3 -u tools/stress_test.py /tmp/auction-valgrind 50
python3 -u tools/stress_test.py /tmp/auction-valgrind 100
```

For business unit binaries, run the following after `make unit-business`:

```bash
for t in db account room item auction history; do
    valgrind --leak-check=full --show-leak-kinds=all \
        --track-origins=yes --error-exitcode=1 "build/test_$t" || break
done
```

Recorded business unit tests and real integration tests completed without reported Valgrind errors or remaining heap allocations. The recorded 50-client stress run also passed all eleven stages:

| Metric | Real integration | 50-client stress |
|---|---:|---:|
| Heap allocations | 9,569 | 10,847 |
| Heap frees | 9,569 | 10,847 |
| Bytes in use at exit | 0 | 0 |
| Valgrind errors | 0 | 0 |

The 100-client Valgrind command is provided for reproducibility; its detailed memory counters are not included because they are not available in the evidence used for this document.

## 9. AddressSanitizer and UndefinedBehaviorSanitizer

```bash
make SAN=1 test
make SAN=1 itest-stub
make SAN=1 stress
make SAN=1 stress100
```

The Makefile enables:

```text
-fsanitize=address,undefined
-fno-sanitize-recover=undefined
-fno-omit-frame-pointer
```

All four commands completed successfully in the recorded terminal output, with no sanitizer diagnostics reported.

| Metric | 50 clients | 100 clients |
|---|---:|---:|
| PING requests | 500 | 1,000 |
| Failed PING requests | 0 | 0 |
| Mean PING latency (ms) | 1.270 | 1.496 |
| Maximum PING latency (ms) | 6.122 | 9.979 |
| PING throughput (requests/s) | 15,339.01 | 18,086.78 |
| Accepted / rejected identical bids | 1 / 19 | 1 / 19 |
| Total runtime (s) | 4.379 | 4.630 |
| Stages passed | 11/11 | 11/11 |

## 10. Test Results Summary

| Test suite | Recorded result |
|---|---|
| Core unit tests | 163,884 checks, 0 failed |
| Protocol fuzz testing | 400,000 inputs, no crash |
| Business logic unit tests | 125/125 passed |
| Real integration | 20/20 passed |
| Stub integration | 30/30 passed |
| Normal stress, 50 and 100 clients | 11/11 stages each |
| Valgrind business unit and real integration | No reported memory errors |
| Valgrind stress, 50 clients | 11/11 stages; zero bytes at exit, zero errors |
| ASan/UBSan main, stub and stress suites | All four commands passed |

Checks, numbered tests, fuzz inputs and stress stages are different measurement units. Repeated runs and sanitizer runs are not counted as additional unique test cases.

## 11. Known Limitations and Future Validation

- Stress results measure local TCP PING performance inside Docker, not internet latency or auction transaction throughput.
- The tested load is limited to 50 and 100 test clients plus a seller, with 20 simultaneous bidders. Maximum server capacity and long-duration stability have not been established.
- The identical-bid scenario validates one concurrency case, not every possible ordering of bids, Buy Now and timer events.
- Valgrind and sanitizers only detect issues encountered during executed paths; successful tests do not prove the absence of all defects.
- GUI and C client-core end-to-end validation, remote-network testing, and any additional advanced features require separate evidence before being marked complete.

## 12. Conclusion

The recorded tests support the correctness of the implemented server workflows, protocol handling, database operations and tested auction concurrency rules. The server passed the documented normal and sanitizer test suites, and the available Valgrind results show clean shutdown and memory release. These results provide a baseline for client integration and further system-level validation.
