#include <stdio.h>
#include <stdlib.h>

#include "db.h"
#include "history.h"

static int passed = 0;

static void check(int condition, const char *name)
{
    if (!condition) {
        printf("[FAIL] %s\n", name);
        db_close();
        exit(EXIT_FAILURE);
    }

    passed++;
    printf("[PASS] %02d %s\n", passed, name);
}

int main(void)
{
    HistoryEntry entries[10];
    UserStats stats;
    int count = 0;

    check(
        db_open(":memory:") == 0,
        "Open test database"
    );

    check(
        db_init_schema("server/sql/schema.sql") == 0,
        "Initialize database schema"
    );

    const char *seed =
        "INSERT INTO users "
        "(id, username, pass_hash, salt) VALUES "
        "(1, 'seller', 'test', 'test'), "
        "(2, 'buyer', 'test', 'test'), "
        "(3, 'bidder', 'test', 'test'), "
        "(4, 'newuser', 'test', 'test');"

        "INSERT INTO rooms "
        "(id, name, owner_id) VALUES "
        "(1, 'Room A', 1), "
        "(2, 'Room B', 1);"

        "INSERT INTO items "
        "(id, room_id, seller_id, name, "
        "start_price, buy_now_price, "
        "duration_sec, scheduled_start, "
        "status, current_price, winner_id, "
        "started_at, ended_at, final_price) VALUES "

        "(1, 1, 1, 'Laptop', "
        "100000, 500000, 60, 1000, "
        "'SOLD', 150000, 2, "
        "1000, 1060, 150000), "

        "(2, 1, 1, 'Phone', "
        "100000, 500000, 60, 2000, "
        "'UNSOLD', 100000, NULL, "
        "2000, 2060, NULL), "

        "(3, 2, 1, 'Keyboard', "
        "50000, 200000, 60, 3000, "
        "'PENDING', 50000, NULL, "
        "NULL, NULL, NULL);"

        "INSERT INTO bids "
        "(item_id, user_id, amount, accepted) VALUES "
        "(1, 2, 110000, 1), "
        "(1, 3, 120000, 1), "
        "(1, 2, 150000, 1), "
        "(1, 2, 140000, 0);"

        "INSERT INTO room_visits "
        "(room_id, user_id, joined_at, left_at) VALUES "
        "(1, 2, 1000, 1100), "
        "(1, 2, 1200, 1300), "
        "(2, 2, 2000, 2100);";

    check(
        db_exec(seed) == 0,
        "Insert test data"
    );

    check(
        history_list(
            2, "all", entries, 10, &count
        ) == HISTORY_OK,
        "Retrieve buyer history"
    );

    check(
        count == 1,
        "No duplicate history entries"
    );

    check(
        entries[0].is_winner == 1,
        "Identify auction winner"
    );

    check(
        entries[0].has_bid == 1,
        "Identify bidding participation"
    );

    check(
        entries[0].bid_count == 2,
        "Count accepted bids only"
    );

    check(
        entries[0].highest_bid == 150000,
        "Retrieve highest bid"
    );

    check(
        entries[0].item.final_price == 150000,
        "Retrieve final auction price"
    );

    check(
        history_list(
            2, "won", entries, 10, &count
        ) == HISTORY_OK && count == 1,
        "Filter won items"
    );

    check(
        history_list(
            3, "bid", entries, 10, &count
        ) == HISTORY_OK && count == 1,
        "Filter bid history"
    );

    check(
        entries[0].is_winner == 0,
        "Identify losing bidder"
    );

    check(
        history_list(
            1, "all", entries, 10, &count
        ) == HISTORY_OK && count == 2,
        "Seller history excludes pending items"
    );

    check(
        history_list(
            1, "sold", entries, 10, &count
        ) == HISTORY_OK && count == 1,
        "Filter sold items"
    );

    check(
        entries[0].is_seller == 1,
        "Identify seller"
    );

    check(
        history_list(
            4, "all", entries, 10, &count
        ) == HISTORY_OK && count == 0,
        "Empty user history"
    );

    check(
        history_list(
            2, "invalid", entries, 10, &count
        ) == HISTORY_BAD_REQUEST,
        "Reject invalid filter"
    );

    check(
        history_list(
            999, "all", entries, 10, &count
        ) == HISTORY_NOT_FOUND,
        "Reject unknown user"
    );

    check(
        history_get_stats(2, &stats) == HISTORY_OK,
        "Retrieve buyer statistics"
    );

    check(
        stats.rooms_joined == 2,
        "Count distinct rooms"
    );

    check(
        stats.bids_placed == 2,
        "Count valid bids"
    );

    check(
        stats.items_won == 1,
        "Count won items"
    );

    check(
        stats.total_spent == 150000,
        "Calculate total spending"
    );

    check(
        history_get_stats(1, &stats) == HISTORY_OK,
        "Retrieve seller statistics"
    );

    check(
        stats.items_sold == 1,
        "Count sold items"
    );

    check(
        stats.total_earned == 150000,
        "Calculate total earnings"
    );

    check(
        history_get_stats(4, &stats) == HISTORY_OK,
        "Retrieve new user statistics"
    );

    check(
        stats.rooms_joined == 0 &&
        stats.bids_placed == 0 &&
        stats.items_won == 0 &&
        stats.total_spent == 0 &&
        stats.items_sold == 0 &&
        stats.total_earned == 0,
        "New user has zero statistics"
    );

    check(
        history_get_stats(999, &stats)
            == HISTORY_NOT_FOUND,
        "Reject statistics for unknown user"
    );

    check(
        history_get_stats(2, NULL)
            == HISTORY_BAD_REQUEST,
        "Reject null statistics pointer"
    );

    db_close();

    printf("\n================================\n");
    printf("ALL %d HISTORY TESTS PASSED\n", passed);
    printf("================================\n");

    return EXIT_SUCCESS;
}
