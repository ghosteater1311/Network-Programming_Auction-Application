#include "history.h"
#include "db.h"

#include <sqlite3.h>
#include <string.h>

/* Check whether a user exists. */
static int history_check_user(int64_t user_id)
{
    if (user_id <= 0) {
        return HISTORY_BAD_REQUEST;
    }

    sqlite3 *db = db_get();

    if (db == NULL) {
        return HISTORY_ERROR;
    }

    sqlite3_stmt *stmt = NULL;

    const char *sql =
        "SELECT id FROM users WHERE id = ?;";

    if (sqlite3_prepare_v2(
            db, sql, -1, &stmt, NULL
        ) != SQLITE_OK) {
        return HISTORY_ERROR;
    }

    if (sqlite3_bind_int64(
            stmt, 1, user_id
        ) != SQLITE_OK) {
        sqlite3_finalize(stmt);
        return HISTORY_ERROR;
    }

    int rc = sqlite3_step(stmt);

    sqlite3_finalize(stmt);

    if (rc == SQLITE_ROW) {
        return HISTORY_OK;
    }

    if (rc == SQLITE_DONE) {
        return HISTORY_NOT_FOUND;
    }

    return HISTORY_ERROR;
}

/* Retrieve completed auction history. */
int history_list(
    int64_t user_id,
    const char *filter,
    HistoryEntry *entries,
    int capacity,
    int *count
)
{
    if (count == NULL) {
        return HISTORY_BAD_REQUEST;
    }

    *count = 0;

    if (entries == NULL || capacity <= 0) {
        return HISTORY_BAD_REQUEST;
    }

    if (filter == NULL || filter[0] == '\0') {
        filter = "all";
    }

    if (strcmp(filter, "all") != 0 &&
        strcmp(filter, "bid") != 0 &&
        strcmp(filter, "won") != 0 &&
        strcmp(filter, "sold") != 0) {
        return HISTORY_BAD_REQUEST;
    }

    int result = history_check_user(user_id);

    if (result != HISTORY_OK) {
        return result;
    }

    sqlite3 *db = db_get();
    sqlite3_stmt *stmt = NULL;

    const char *sql =
        "SELECT i.id, "
        "CASE WHEN i.seller_id = ?1 "
        "THEN 1 ELSE 0 END, "
        "CASE WHEN i.winner_id = ?1 "
        "THEN 1 ELSE 0 END, "
        "COUNT(b.id), "
        "COALESCE(MAX(b.amount), 0) "
        "FROM items i "
        "LEFT JOIN bids b "
        "ON b.item_id = i.id "
        "AND b.user_id = ?1 "
        "AND b.accepted = 1 "
        "WHERE i.status IN ('SOLD', 'UNSOLD') "
        "AND ("
        "i.seller_id = ?1 "
        "OR i.winner_id = ?1 "
        "OR b.id IS NOT NULL"
        ") "
        "AND ("
        "?2 = 'all' "
        "OR (?2 = 'bid' AND b.id IS NOT NULL) "
        "OR (?2 = 'won' "
        "AND i.winner_id = ?1 "
        "AND i.status = 'SOLD') "
        "OR (?2 = 'sold' "
        "AND i.seller_id = ?1 "
        "AND i.status = 'SOLD')"
        ") "
        "GROUP BY i.id "
        "ORDER BY i.ended_at DESC, i.id DESC "
        "LIMIT ?3;";

    if (sqlite3_prepare_v2(
            db, sql, -1, &stmt, NULL
        ) != SQLITE_OK) {
        return HISTORY_ERROR;
    }

    if (sqlite3_bind_int64(
            stmt, 1, user_id
        ) != SQLITE_OK ||
        sqlite3_bind_text(
            stmt, 2, filter, -1, SQLITE_TRANSIENT
        ) != SQLITE_OK ||
        sqlite3_bind_int(
            stmt, 3, capacity
        ) != SQLITE_OK) {

        sqlite3_finalize(stmt);
        return HISTORY_ERROR;
    }

    int rc;

    while ((rc = sqlite3_step(stmt)) == SQLITE_ROW) {

        HistoryEntry *entry = &entries[*count];

        memset(entry, 0, sizeof(*entry));

        int64_t item_id =
            sqlite3_column_int64(stmt, 0);

        entry->is_seller =
            sqlite3_column_int(stmt, 1);

        entry->is_winner =
            sqlite3_column_int(stmt, 2);

        entry->bid_count =
            sqlite3_column_int64(stmt, 3);

        entry->highest_bid =
            sqlite3_column_int64(stmt, 4);

        entry->has_bid =
            entry->bid_count > 0;

        if (item_get_info(
                item_id, &entry->item
            ) != HISTORY_OK) {

            sqlite3_finalize(stmt);
            *count = 0;
            return HISTORY_ERROR;
        }

        (*count)++;
    }

    sqlite3_finalize(stmt);

    if (rc != SQLITE_DONE) {
        *count = 0;
        return HISTORY_ERROR;
    }

    return HISTORY_OK;
}

/* Retrieve user activity statistics. */
int history_get_stats(
    int64_t user_id,
    UserStats *stats
)
{
    if (stats == NULL) {
        return HISTORY_BAD_REQUEST;
    }

    memset(stats, 0, sizeof(*stats));

    int result = history_check_user(user_id);

    if (result != HISTORY_OK) {
        return result;
    }

    sqlite3 *db = db_get();
    sqlite3_stmt *stmt = NULL;

    const char *sql =
        "SELECT "
        "(SELECT COUNT(DISTINCT room_id) "
        " FROM room_visits "
        " WHERE user_id = ?1), "

        "(SELECT COUNT(*) "
        " FROM bids "
        " WHERE user_id = ?1 "
        " AND accepted = 1), "

        "(SELECT COUNT(*) "
        " FROM items "
        " WHERE winner_id = ?1 "
        " AND status = 'SOLD'), "

        "(SELECT COALESCE(SUM(final_price), 0) "
        " FROM items "
        " WHERE winner_id = ?1 "
        " AND status = 'SOLD'), "

        "(SELECT COUNT(*) "
        " FROM items "
        " WHERE seller_id = ?1 "
        " AND status = 'SOLD'), "

        "(SELECT COALESCE(SUM(final_price), 0) "
        " FROM items "
        " WHERE seller_id = ?1 "
        " AND status = 'SOLD');";

    if (sqlite3_prepare_v2(
            db, sql, -1, &stmt, NULL
        ) != SQLITE_OK) {
        return HISTORY_ERROR;
    }

    if (sqlite3_bind_int64(
            stmt, 1, user_id
        ) != SQLITE_OK) {
        sqlite3_finalize(stmt);
        return HISTORY_ERROR;
    }

    int rc = sqlite3_step(stmt);

    if (rc != SQLITE_ROW) {
        sqlite3_finalize(stmt);
        return HISTORY_ERROR;
    }

    stats->rooms_joined =
        sqlite3_column_int64(stmt, 0);

    stats->bids_placed =
        sqlite3_column_int64(stmt, 1);

    stats->items_won =
        sqlite3_column_int64(stmt, 2);

    stats->total_spent =
        sqlite3_column_int64(stmt, 3);

    stats->items_sold =
        sqlite3_column_int64(stmt, 4);

    stats->total_earned =
        sqlite3_column_int64(stmt, 5);

    sqlite3_finalize(stmt);

    return HISTORY_OK;
}
