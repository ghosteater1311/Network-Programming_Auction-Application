
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <limits.h>

#include "auction.h"
#include "db.h"
#include "room.h"
#include "item.h"

/* Node storing an active auction. */
typedef struct AuctionNode {
    ActiveAuction auction;
    struct AuctionNode *next;
} AuctionNode;

/* Row read while rebuilding active auctions after a restart. */
typedef struct {
    int64_t item_id;
    int64_t room_id;
    int64_t seller_id;
    int64_t start_price;
    int64_t buy_now_price;
    int64_t current_price;
    int64_t started_at;
    int64_t ends_at;
    int64_t winner_id;
} RecoveredAuction;

/* Head of the active auction linked list. */
static AuctionNode *g_auctions = NULL;

/* Callback used to notify the server. */
static AuctionEventCallback g_event_callback = NULL;

/* Check whether the engine is initialized. */
static int g_initialized = 0;

/* Initialize the auction engine. */
int auction_init(void)
{
    if (g_initialized)
        return AUCTION_OK;

    if (db_get() == NULL)
        return AUCTION_ERROR;

    g_auctions = NULL;
    g_event_callback = NULL;
    g_initialized = 1;

    return AUCTION_OK;
}

/* Close an auction that expired while the server was stopped. */
static int recover_expired_auction(
    int64_t item_id,
    int64_t winner_id,
    int64_t current_price,
    int64_t ended_at
)
{
    sqlite3 *db = db_get();

    if (db == NULL)
        return AUCTION_ERROR;

    if (db_begin() != 0)
        return AUCTION_ERROR;

    const char *sql =
        "UPDATE items "
        "SET status = ?, "
        "winner_id = ?, "
        "final_price = ?, "
        "ended_at = ? "
        "WHERE id = ? "
        "AND status = 'ACTIVE';";

    sqlite3_stmt *stmt = NULL;

    if (sqlite3_prepare_v2(
            db, sql, -1, &stmt, NULL
        ) != SQLITE_OK) {

        db_rollback();
        return AUCTION_ERROR;
    }

    int sold = winner_id > 0;

    if (sqlite3_bind_text(
            stmt, 1,
            sold ? "SOLD" : "UNSOLD",
            -1, SQLITE_STATIC
        ) != SQLITE_OK ||

        (sold
            ? sqlite3_bind_int64(stmt, 2, winner_id)
            : sqlite3_bind_null(stmt, 2)
        ) != SQLITE_OK ||

        (sold
            ? sqlite3_bind_int64(stmt, 3, current_price)
            : sqlite3_bind_null(stmt, 3)
        ) != SQLITE_OK ||

        sqlite3_bind_int64(
            stmt, 4, ended_at
        ) != SQLITE_OK ||

        sqlite3_bind_int64(
            stmt, 5, item_id
        ) != SQLITE_OK) {

        sqlite3_finalize(stmt);
        db_rollback();

        return AUCTION_ERROR;
    }

    int rc = sqlite3_step(stmt);

    sqlite3_finalize(stmt);

    if (rc != SQLITE_DONE ||
        sqlite3_changes(db) != 1) {

        db_rollback();
        return AUCTION_ERROR;
    }

    if (db_commit() != 0) {
        db_rollback();
        return AUCTION_ERROR;
    }

    return AUCTION_OK;
}

/* Reload active auctions from the database after a restart. */
int auction_recover(int64_t now)
{
    if (now <= 0)
        return AUCTION_BAD_REQUEST;

    if (!g_initialized)
        return AUCTION_ERROR;

    sqlite3 *db = db_get();

    if (db == NULL)
        return AUCTION_ERROR;

    /* Read every auction that was still running when the server stopped. */
    const char *sql =
        "SELECT id, room_id, seller_id, "
        "start_price, buy_now_price, current_price, "
        "started_at, "
        "COALESCE(ends_at, started_at + duration_sec), "
        "COALESCE(winner_id, 0) "
        "FROM items "
        "WHERE status = 'ACTIVE' "
        "ORDER BY id ASC;";

    sqlite3_stmt *stmt = NULL;

    if (sqlite3_prepare_v2(
            db, sql, -1, &stmt, NULL
        ) != SQLITE_OK)
        return AUCTION_ERROR;

    RecoveredAuction *rows = NULL;

    size_t count = 0;
    size_t capacity = 0;

    int rc;

    while ((rc = sqlite3_step(stmt)) == SQLITE_ROW) {

        if (count == capacity) {

            size_t next_capacity =
                capacity == 0 ? 16 : capacity * 2;

            RecoveredAuction *grown = realloc(
                rows,
                next_capacity * sizeof(*rows)
            );

            if (grown == NULL) {
                free(rows);
                sqlite3_finalize(stmt);

                return AUCTION_ERROR;
            }

            rows = grown;
            capacity = next_capacity;
        }

        RecoveredAuction *row = &rows[count++];

        row->item_id = sqlite3_column_int64(stmt, 0);
        row->room_id = sqlite3_column_int64(stmt, 1);
        row->seller_id = sqlite3_column_int64(stmt, 2);
        row->start_price = sqlite3_column_int64(stmt, 3);
        row->buy_now_price = sqlite3_column_int64(stmt, 4);
        row->current_price = sqlite3_column_int64(stmt, 5);
        row->started_at = sqlite3_column_int64(stmt, 6);
        row->ends_at = sqlite3_column_int64(stmt, 7);
        row->winner_id = sqlite3_column_int64(stmt, 8);
    }

    sqlite3_finalize(stmt);

    if (rc != SQLITE_DONE) {
        free(rows);
        return AUCTION_ERROR;
    }

    /* Finalize expired auctions, resume the rest in memory. */
    int result = AUCTION_OK;

    for (size_t i = 0; i < count; i++) {

        RecoveredAuction *row = &rows[i];

        if (row->started_at <= 0 ||
            row->ends_at <= 0) {

            result = recover_expired_auction(
                row->item_id,
                0,
                row->current_price,
                now
            );
        }
        else if (now >= row->ends_at) {

            result = recover_expired_auction(
                row->item_id,
                row->winner_id,
                row->current_price,
                row->ends_at
            );
        }
        else {
            AuctionNode *node = calloc(
                1,
                sizeof(AuctionNode)
            );

            if (node == NULL) {
                result = AUCTION_ERROR;
            }
            else {
                node->auction.room_id = row->room_id;
                node->auction.item_id = row->item_id;
                node->auction.seller_id = row->seller_id;

                node->auction.start_price = row->start_price;
                node->auction.current_price = row->current_price;
                node->auction.buy_now_price = row->buy_now_price;

                node->auction.highest_bidder_id =
                    row->winner_id;

                node->auction.started_at = row->started_at;
                node->auction.ends_at = row->ends_at;

                node->auction.warning_sent = 0;

                node->next = g_auctions;
                g_auctions = node;
            }
        }

        if (result != AUCTION_OK)
            break;
    }

    free(rows);

    return result;
}

/* Release all auction engine resources. */
void auction_cleanup(void)
{
    AuctionNode *current = g_auctions;

    while (current != NULL) {
        AuctionNode *next = current->next;

        free(current);

        current = next;
    }

    g_auctions = NULL;
    g_event_callback = NULL;
    g_initialized = 0;
}

/* Register an event callback. */
void auction_set_event_callback(
    AuctionEventCallback callback
)
{
    g_event_callback = callback;
}

/* Retrieve the active auction in a room. */
int auction_get_active(
    int64_t room_id,
    ActiveAuction *auction
)
{
    if (room_id <= 0 || auction == NULL)
        return AUCTION_BAD_REQUEST;

    if (!g_initialized)
        return AUCTION_ERROR;

    AuctionNode *current = g_auctions;

    while (current != NULL) {
        if (current->auction.room_id == room_id) {
            *auction = current->auction;

            return AUCTION_OK;
        }

        current = current->next;
    }

    return AUCTION_NOT_FOUND;
}
/* Start the next eligible pending item. */
int auction_start_next(
    int64_t room_id,
    int64_t now
)
{
    /* Validate input parameters. */
    if (room_id <= 0 || now <= 0)
        return AUCTION_BAD_REQUEST;

    /* Ensure the auction engine is initialized. */
    if (!g_initialized)
        return AUCTION_ERROR;

    sqlite3 *db = db_get();

    if (db == NULL)
        return AUCTION_ERROR;

    /* Check whether the room already has an active auction. */
    ActiveAuction existing;

    int rc = auction_get_active(
        room_id,
        &existing
    );

    if (rc == AUCTION_OK)
        return AUCTION_CONFLICT;

    if (rc != AUCTION_NOT_FOUND)
        return AUCTION_ERROR;

    if (!room_is_open(room_id))
        return AUCTION_CONFLICT;

    /* Retrieve the next eligible pending item. */
    Item item;

    rc = item_get_next(
        room_id,
        now,
        &item
    );

    if (rc == ITEM_NOT_FOUND)
        return AUCTION_NOT_FOUND;

    if (rc != ITEM_OK)
        return AUCTION_ERROR;

    /* Validate auction duration and prevent overflow. */
    if (item.duration_sec <= 0 ||
        now > INT64_MAX - item.duration_sec)
        return AUCTION_ERROR;

    /* Allocate memory for the new auction. */
    AuctionNode *node = calloc(
        1,
        sizeof(AuctionNode)
    );

    if (node == NULL)
        return AUCTION_ERROR;

    /* Initialize active auction information. */
    node->auction.room_id = room_id;
    node->auction.item_id = item.id;
    node->auction.seller_id = item.seller_id;

    node->auction.start_price = item.start_price;
    node->auction.current_price = item.start_price;
    node->auction.buy_now_price = item.buy_now_price;

    node->auction.highest_bidder_id = 0;

    node->auction.started_at = now;
    node->auction.ends_at = now + item.duration_sec;

    node->auction.warning_sent = 0;

    /* Begin database transaction. */
    if (db_begin() != 0) {
        free(node);
        return AUCTION_ERROR;
    }

    /* Update item status from PENDING to ACTIVE. */
    const char *sql =
        "UPDATE items "
        "SET status = 'ACTIVE', "
        "current_price = start_price, "
        "started_at = ?, "
        "ends_at = ?, "
        "winner_id = NULL, "
        "ended_at = NULL, "
        "final_price = NULL "
        "WHERE id = ? "
        "AND status = 'PENDING';";

    sqlite3_stmt *stmt = NULL;

    if (sqlite3_prepare_v2(
            db, sql, -1, &stmt, NULL
        ) != SQLITE_OK) {

        db_rollback();
        free(node);

        return AUCTION_ERROR;
    }

    /* Bind SQL parameters. */
    if (sqlite3_bind_int64(
            stmt, 1, now
        ) != SQLITE_OK ||

        sqlite3_bind_int64(
            stmt, 2, node->auction.ends_at
        ) != SQLITE_OK ||

        sqlite3_bind_int64(
            stmt, 3, item.id
        ) != SQLITE_OK) {

        sqlite3_finalize(stmt);
        db_rollback();
        free(node);

        return AUCTION_ERROR;
    }

    /* Execute the UPDATE statement. */
    rc = sqlite3_step(stmt);

    sqlite3_finalize(stmt);

    if (rc != SQLITE_DONE) {

        db_rollback();
        free(node);

        return AUCTION_ERROR;
    }

    /* Ensure exactly one item was updated. */
    if (sqlite3_changes(db) != 1) {

        db_rollback();
        free(node);

        return AUCTION_CONFLICT;
    }

    /* Commit database transaction. */
    if (db_commit() != 0) {

        db_rollback();
        free(node);

        return AUCTION_ERROR;
    }

    /* Insert the new auction into the linked list. */
    node->next = g_auctions;
    g_auctions = node;

    /* Notify the server about the new auction. */
    if (g_event_callback != NULL) {

        AuctionEvent event = {0};

        event.type = AUCTION_EVENT_ITEM_STARTED;
        event.room_id = room_id;
        event.item_id = item.id;
        event.user_id = item.seller_id;
        event.amount = item.start_price;
        event.ends_at = node->auction.ends_at;
        event.server_time = now;

        g_event_callback(&event);
    }

    return AUCTION_OK;
}
/* Submit a bid for an active item. */
int auction_bid(
    int64_t user_id,
    int64_t item_id,
    int64_t amount,
    int64_t now
)
{
    /* Validate input parameters. */
    if (user_id <= 0 ||
        item_id <= 0 ||
        amount <= 0 ||
        now <= 0)
        return AUCTION_BAD_REQUEST;

    if (!g_initialized)
        return AUCTION_ERROR;

    sqlite3 *db = db_get();

    if (db == NULL)
        return AUCTION_ERROR;

    /* Find the active auction. */
    AuctionNode *node = g_auctions;

    while (node != NULL) {
        if (node->auction.item_id == item_id)
            break;

        node = node->next;
    }

    if (node == NULL)
        return AUCTION_NOT_FOUND;

    ActiveAuction *auction = &node->auction;

    /* Reject bids after the deadline. */
    if (now >= auction->ends_at)
        return AUCTION_CONFLICT;

    /* Prevent sellers from bidding on their own items. */
    if (user_id == auction->seller_id)
        return AUCTION_FORBIDDEN;

    /* Reject requests at the room deadline, even before the next timer tick. */
    if (!room_is_open(auction->room_id))
        return AUCTION_CONFLICT;

    /* Verify room membership. */
    if (room_is_member(
            user_id,
            auction->room_id
        ) != 1)
        return AUCTION_FORBIDDEN;

    /* Prevent integer overflow. */
    if (auction->current_price >
        INT64_MAX - AUCTION_MIN_INCREMENT)
        return AUCTION_CONFLICT;

    /* Validate the minimum bid amount. */
    if (amount <
        auction->current_price + AUCTION_MIN_INCREMENT)
        return AUCTION_CONFLICT;

    /* Treat bids reaching Buy Now as an immediate purchase. */
    if (amount >= auction->buy_now_price)
        return auction_buy_now(
            user_id,
            item_id,
            now
        );

    /* Calculate the new auction deadline. */
    int64_t new_ends_at = auction->ends_at;
    int extended = 0;

    if (auction->ends_at - now <
        AUCTION_EXTENSION_SECONDS) {

        if (now > INT64_MAX - AUCTION_EXTENSION_SECONDS)
            return AUCTION_ERROR;

        new_ends_at =
            now + AUCTION_EXTENSION_SECONDS;

        extended = 1;
    }

    /* Begin an atomic database transaction. */
    if (db_begin() != 0)
        return AUCTION_ERROR;

    sqlite3_stmt *stmt = NULL;

    const char *update_sql =
        "UPDATE items "
        "SET current_price = ?, "
        "winner_id = ?, "
        "ends_at = ? "
        "WHERE id = ? "
        "AND status = 'ACTIVE' "
        "AND current_price = ?;";

    /* Update the current price and highest bidder. */
    if (sqlite3_prepare_v2(
            db,
            update_sql,
            -1,
            &stmt,
            NULL
        ) != SQLITE_OK)
        goto fail;

    if (sqlite3_bind_int64(stmt, 1, amount)
            != SQLITE_OK ||
        sqlite3_bind_int64(stmt, 2, user_id)
            != SQLITE_OK ||
        sqlite3_bind_int64(stmt, 3, new_ends_at)
            != SQLITE_OK ||
        sqlite3_bind_int64(stmt, 4, item_id)
            != SQLITE_OK ||
        sqlite3_bind_int64(
            stmt, 5, auction->current_price
        ) != SQLITE_OK)
        goto fail;

    if (sqlite3_step(stmt) != SQLITE_DONE)
        goto fail;

    sqlite3_finalize(stmt);
    stmt = NULL;

    if (sqlite3_changes(db) != 1) {
        db_rollback();
        return AUCTION_CONFLICT;
    }

    /* Insert the accepted bid into bid history. */
    const char *insert_sql =
        "INSERT INTO bids "
        "(item_id, user_id, amount, created_at, accepted) "
        "VALUES (?, ?, ?, ?, 1);";

    if (sqlite3_prepare_v2(
            db,
            insert_sql,
            -1,
            &stmt,
            NULL
        ) != SQLITE_OK)
        goto fail;

    if (sqlite3_bind_int64(stmt, 1, item_id)
            != SQLITE_OK ||
        sqlite3_bind_int64(stmt, 2, user_id)
            != SQLITE_OK ||
        sqlite3_bind_int64(stmt, 3, amount)
            != SQLITE_OK ||
        sqlite3_bind_int64(stmt, 4, now)
            != SQLITE_OK)
        goto fail;

    if (sqlite3_step(stmt) != SQLITE_DONE)
        goto fail;

    sqlite3_finalize(stmt);
    stmt = NULL;

    /* Commit the transaction. */
    if (db_commit() != 0)
        goto fail;

    /* Update the in-memory auction state. */
    auction->current_price = amount;
    auction->highest_bidder_id = user_id;
    auction->ends_at = new_ends_at;

    if (extended)
        auction->warning_sent = 0;

    /* Notify the server about the accepted bid. */
    if (g_event_callback != NULL) {

        AuctionEvent event = {0};

        event.type = AUCTION_EVENT_NEW_BID;
        event.room_id = auction->room_id;
        event.item_id = item_id;
        event.user_id = user_id;
        event.amount = amount;
        event.ends_at = auction->ends_at;
        event.server_time = now;

        g_event_callback(&event);
    }

    return AUCTION_OK;

fail:

    if (stmt != NULL)
        sqlite3_finalize(stmt);

    db_rollback();

    return AUCTION_ERROR;
}
/* Purchase an active item immediately. */
int auction_buy_now(
    int64_t user_id,
    int64_t item_id,
    int64_t now
)
{
    /* Validate input parameters. */
    if (user_id <= 0 ||
        item_id <= 0 ||
        now <= 0)
        return AUCTION_BAD_REQUEST;

    if (!g_initialized)
        return AUCTION_ERROR;

    sqlite3 *db = db_get();

    if (db == NULL)
        return AUCTION_ERROR;

    /* Find the active auction and its previous node. */
    AuctionNode *previous = NULL;
    AuctionNode *node = g_auctions;

    while (node != NULL) {
        if (node->auction.item_id == item_id)
            break;

        previous = node;
        node = node->next;
    }

    if (node == NULL)
        return AUCTION_NOT_FOUND;

    ActiveAuction *auction = &node->auction;

    /* Reject purchases after the deadline. */
    if (now >= auction->ends_at)
        return AUCTION_CONFLICT;

    /* Prevent sellers from purchasing their own items. */
    if (user_id == auction->seller_id)
        return AUCTION_FORBIDDEN;

    /* Reject requests at the room deadline, even before the next timer tick. */
    if (!room_is_open(auction->room_id))
        return AUCTION_CONFLICT;

    /* Verify room membership. */
    if (room_is_member(
            user_id,
            auction->room_id
        ) != 1)
        return AUCTION_FORBIDDEN;

    /* Save auction information before removing the node. */
    int64_t room_id = auction->room_id;
    int64_t final_price = auction->buy_now_price;

    /* Validate the final price. */
    if (final_price <= 0 ||
        final_price < auction->current_price)
        return AUCTION_CONFLICT;

    /* Begin an atomic database transaction. */
    if (db_begin() != 0)
        return AUCTION_ERROR;

    sqlite3_stmt *stmt = NULL;

    const char *update_sql =
        "UPDATE items "
        "SET status = 'SOLD', "
        "current_price = ?, "
        "winner_id = ?, "
        "final_price = ?, "
        "ended_at = ? "
        "WHERE id = ? "
        "AND status = 'ACTIVE' "
        "AND current_price = ?;";

    /* Prepare the item update statement. */
    if (sqlite3_prepare_v2(
            db,
            update_sql,
            -1,
            &stmt,
            NULL
        ) != SQLITE_OK)
        goto fail;

    /* Bind item update parameters. */
    if (sqlite3_bind_int64(stmt, 1, final_price)
            != SQLITE_OK ||
        sqlite3_bind_int64(stmt, 2, user_id)
            != SQLITE_OK ||
        sqlite3_bind_int64(stmt, 3, final_price)
            != SQLITE_OK ||
        sqlite3_bind_int64(stmt, 4, now)
            != SQLITE_OK ||
        sqlite3_bind_int64(stmt, 5, item_id)
            != SQLITE_OK ||
        sqlite3_bind_int64(
            stmt, 6, auction->current_price
        ) != SQLITE_OK)
        goto fail;

    /* Execute the item update. */
    if (sqlite3_step(stmt) != SQLITE_DONE)
        goto fail;

    sqlite3_finalize(stmt);
    stmt = NULL;

    /* Ensure exactly one item was updated. */
    if (sqlite3_changes(db) != 1) {
        db_rollback();
        return AUCTION_CONFLICT;
    }

    /* Record the Buy Now purchase in bid history. */
    const char *insert_sql =
        "INSERT INTO bids "
        "(item_id, user_id, amount, created_at, accepted) "
        "VALUES (?, ?, ?, ?, 1);";

    if (sqlite3_prepare_v2(
            db,
            insert_sql,
            -1,
            &stmt,
            NULL
        ) != SQLITE_OK)
        goto fail;

    /* Bind bid history parameters. */
    if (sqlite3_bind_int64(stmt, 1, item_id)
            != SQLITE_OK ||
        sqlite3_bind_int64(stmt, 2, user_id)
            != SQLITE_OK ||
        sqlite3_bind_int64(stmt, 3, final_price)
            != SQLITE_OK ||
        sqlite3_bind_int64(stmt, 4, now)
            != SQLITE_OK)
        goto fail;

    if (sqlite3_step(stmt) != SQLITE_DONE)
        goto fail;

    sqlite3_finalize(stmt);
    stmt = NULL;

    /* Commit all database changes. */
    if (db_commit() != 0)
        goto fail;

    /* Remove the completed auction from the linked list. */
    if (previous == NULL)
        g_auctions = node->next;
    else
        previous->next = node->next;

    /* Release the completed auction node. */
    free(node);

    /* Notify the server that the item has been sold. */
    if (g_event_callback != NULL) {

        AuctionEvent event = {0};

        event.type = AUCTION_EVENT_ITEM_SOLD;
        event.room_id = room_id;
        event.item_id = item_id;
        event.user_id = user_id;
        event.amount = final_price;
        event.ends_at = now;
        event.server_time = now;

        g_event_callback(&event);
    }

    /* Attempt to start the next eligible item. */
    int next_result = auction_start_next(room_id, now);

    if (next_result == AUCTION_ERROR) {
        fprintf(
            stderr,
            "[AUCTION] Failed to start next item.\n"
        );
    }

    return AUCTION_OK;

fail:

    if (stmt != NULL)
        sqlite3_finalize(stmt);

    db_rollback();

    return AUCTION_ERROR;
}

/* Finish an expired auction. */
int auction_finish(
    int64_t room_id,
    int64_t now
)
{
    if (room_id <= 0 || now <= 0)
        return AUCTION_BAD_REQUEST;

    if (!g_initialized)
        return AUCTION_ERROR;

    AuctionNode *current = g_auctions;
    AuctionNode *previous = NULL;

    /* Find the active auction. */
    while (current != NULL) {
        if (current->auction.room_id == room_id)
            break;

        previous = current;
        current = current->next;
    }

    if (current == NULL)
        return AUCTION_NOT_FOUND;

    ActiveAuction auction = current->auction;

    /* Reject finishing before the deadline. */
    if (now < auction.ends_at)
        return AUCTION_CONFLICT;

    sqlite3 *db = db_get();

    if (db == NULL)
        return AUCTION_ERROR;

    int sold = auction.highest_bidder_id > 0;

    sqlite3_stmt *stmt = NULL;

    /* Begin database transaction. */
    if (db_begin() != 0)
        return AUCTION_ERROR;

    const char *sql =
        "UPDATE items "
        "SET status = ?, "
        "winner_id = ?, "
        "final_price = ?, "
        "ended_at = ? "
        "WHERE id = ? "
        "AND status = 'ACTIVE';";

    if (sqlite3_prepare_v2(
        db, sql, -1, &stmt, NULL
    ) != SQLITE_OK)
        goto fail;

    if (sqlite3_bind_text(
        stmt, 1,
        sold ? "SOLD" : "UNSOLD",
        -1, SQLITE_STATIC
    ) != SQLITE_OK)
        goto fail;

    if (sold) {
        if (sqlite3_bind_int64(
            stmt, 2,
            auction.highest_bidder_id
        ) != SQLITE_OK)
            goto fail;

        if (sqlite3_bind_int64(
            stmt, 3,
            auction.current_price
        ) != SQLITE_OK)
            goto fail;
    } else {
        if (sqlite3_bind_null(
            stmt, 2
        ) != SQLITE_OK)
            goto fail;

        if (sqlite3_bind_null(
            stmt, 3
        ) != SQLITE_OK)
            goto fail;
    }

    if (sqlite3_bind_int64(
        stmt, 4, now
    ) != SQLITE_OK)
        goto fail;

    if (sqlite3_bind_int64(
        stmt, 5, auction.item_id
    ) != SQLITE_OK)
        goto fail;

    if (sqlite3_step(stmt) != SQLITE_DONE)
        goto fail;

    if (sqlite3_changes(db) != 1) {
        sqlite3_finalize(stmt);
        db_rollback();

        return AUCTION_CONFLICT;
    }

    sqlite3_finalize(stmt);
    stmt = NULL;

    /* Commit before changing memory state. */
    if (db_commit() != 0)
        goto fail;

    /* Remove the completed auction. */
    if (previous == NULL)
        g_auctions = current->next;
    else
        previous->next = current->next;

    free(current);

    /* Notify the server about the result. */
    if (g_event_callback != NULL) {
        AuctionEvent event = {0};

        event.type = sold
            ? AUCTION_EVENT_ITEM_SOLD
            : AUCTION_EVENT_ITEM_UNSOLD;

        event.room_id = auction.room_id;
        event.item_id = auction.item_id;
        event.user_id = auction.highest_bidder_id;

        event.amount = sold
            ? auction.current_price
            : 0;

        event.ends_at = auction.ends_at;
        event.server_time = now;

        g_event_callback(&event);
    }

    /* Start the next eligible item. */
    auction_start_next(room_id, now);

    return AUCTION_OK;

fail:

    if (stmt != NULL)
        sqlite3_finalize(stmt);

    db_rollback();

    return AUCTION_ERROR;
}

void auction_room_closed(int64_t room_id, int64_t deadline_ms)
{
    AuctionNode **link = &g_auctions;
    while (*link && (*link)->auction.room_id != room_id)
        link = &(*link)->next;
    if (!*link)
        return;

    AuctionNode *node = *link;
    ActiveAuction active = node->auction;
    *link = node->next;
    free(node);

    /* The last item may have ended naturally before the room closed. */
    if (g_event_callback && active.ends_at * 1000 < deadline_ms) {
        AuctionEvent event = {
            .type = active.highest_bidder_id ? AUCTION_EVENT_ITEM_SOLD : AUCTION_EVENT_ITEM_UNSOLD,
            .room_id = room_id,
            .item_id = active.item_id,
            .user_id = active.highest_bidder_id,
            .amount = active.highest_bidder_id ? active.current_price : 0,
            .ends_at = active.ends_at,
            .server_time = deadline_ms / 1000
        };
        g_event_callback(&event);
    }
}

/* Process auction timers and scheduled items. */
void auction_tick(int64_t now)
{
    if (!g_initialized || now <= 0)
        return;

    AuctionNode *current = g_auctions;

    /* Process all active auctions. */
    while (current != NULL) {

        AuctionNode *next = current->next;

        ActiveAuction *auction =
            &current->auction;

        /* Finish expired auctions. */
        if (now >= auction->ends_at) {

            auction_finish(
                auction->room_id,
                now
            );

            current = next;
            continue;
        }

        /* Calculate remaining time. */
        int64_t remaining =
            auction->ends_at - now;

        /* Send the 30-second warning once. */
        if (remaining <= AUCTION_WARNING_SECONDS &&
            !auction->warning_sent) {

            auction->warning_sent = 1;

            if (g_event_callback != NULL) {

                AuctionEvent event = {0};

                event.type =
                    AUCTION_EVENT_TIME_WARNING;

                event.room_id =
                    auction->room_id;

                event.item_id =
                    auction->item_id;

                event.user_id =
                    auction->highest_bidder_id;

                event.amount =
                    auction->current_price;

                event.ends_at =
                    auction->ends_at;

                event.server_time = now;

                g_event_callback(&event);
            }
        }

        current = next;
    }

    /* Find rooms with eligible pending items. */
    sqlite3 *db = db_get();

    if (db == NULL)
        return;

    int64_t last_room_id = 0;

    const char *sql =
        "SELECT r.id "
        "FROM rooms r "
        "WHERE r.id > ? "
        "AND r.is_open = 1 "
        "AND EXISTS ("
        "    SELECT 1 FROM items i "
        "    WHERE i.room_id = r.id "
        "    AND i.status = 'PENDING' "
        "    AND i.scheduled_start <= ?"
        ") "
        "AND NOT EXISTS ("
        "    SELECT 1 FROM items i "
        "    WHERE i.room_id = r.id "
        "    AND i.status = 'ACTIVE'"
        ") "
        "ORDER BY r.id ASC "
        "LIMIT 1;";

    while (1) {

        sqlite3_stmt *stmt = NULL;

        if (sqlite3_prepare_v2(
            db, sql, -1, &stmt, NULL
        ) != SQLITE_OK) {

            sqlite3_finalize(stmt);
            return;
        }

        if (sqlite3_bind_int64(
            stmt, 1, last_room_id
        ) != SQLITE_OK ||

            sqlite3_bind_int64(
                stmt, 2, now
            ) != SQLITE_OK) {

            sqlite3_finalize(stmt);
            return;
        }

        int rc = sqlite3_step(stmt);

        if (rc != SQLITE_ROW) {

            sqlite3_finalize(stmt);
            break;
        }

        int64_t room_id =
            sqlite3_column_int64(stmt, 0);

        sqlite3_finalize(stmt);

        last_room_id = room_id;

        /* Start the next eligible item. */
        auction_start_next(
            room_id,
            now
        );
    }
}

/* Retrieve the nearest auction deadline. */
int64_t auction_next_deadline(void)
{
    if (!g_initialized)
        return -1;

    int64_t deadline = -1;

    AuctionNode *current = g_auctions;

    /* Check all active auctions. */
    while (current != NULL) {

        ActiveAuction *auction =
            &current->auction;

        int64_t candidate =
            auction->ends_at;

        /* Consider the warning deadline. */
        if (!auction->warning_sent) {

            candidate =
                auction->ends_at -
                AUCTION_WARNING_SECONDS;

            /* Warning cannot precede auction start. */
            if (candidate < auction->started_at)
                candidate = auction->started_at;
        }

        /* Keep the earliest deadline. */
        if (deadline == -1 ||
            candidate < deadline) {

            deadline = candidate;
        }

        current = current->next;
    }

    /* Check scheduled pending items. */
    sqlite3 *db = db_get();

    if (db == NULL)
        return deadline;

    const char *sql =
        "SELECT MIN(i.scheduled_start) "
        "FROM items i "
        "JOIN rooms r ON r.id = i.room_id "
        "WHERE i.status = 'PENDING' "
        "AND r.is_open = 1 "
        "AND NOT EXISTS ("
        "    SELECT 1 FROM items a "
        "    WHERE a.room_id = i.room_id "
        "    AND a.status = 'ACTIVE'"
        ");";

    sqlite3_stmt *stmt = NULL;

    if (sqlite3_prepare_v2(
        db, sql, -1, &stmt, NULL
    ) != SQLITE_OK) {

        sqlite3_finalize(stmt);

        return deadline;
    }

    int rc = sqlite3_step(stmt);

    if (rc == SQLITE_ROW &&
        sqlite3_column_type(stmt, 0)
            != SQLITE_NULL) {

        int64_t scheduled_start =
            sqlite3_column_int64(stmt, 0);

        if (deadline == -1 ||
            scheduled_start < deadline) {

            deadline = scheduled_start;
        }
    }

    sqlite3_finalize(stmt);

    return deadline;
}
