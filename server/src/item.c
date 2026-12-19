
#include "item.h"
#include "db.h"
#include "room.h"
#include "account.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

/* Common columns used when retrieving item information. */
#define ITEM_COLUMNS \
    "id, room_id, seller_id, name, description, " \
    "start_price, buy_now_price, current_price, " \
    "duration_sec, scheduled_start, created_at, " \
    "status, winner_id, started_at, ended_at, final_price"

/* Convert an item status to a string. */
const char *item_status_to_string(ItemStatus status)
{
    switch (status) {
        case ITEM_PENDING:
            return "PENDING";

        case ITEM_ACTIVE:
            return "ACTIVE";

        case ITEM_SOLD:
            return "SOLD";

        case ITEM_UNSOLD:
            return "UNSOLD";

        case ITEM_DELETED:
            return "DELETED";

        default:
            return "UNKNOWN";
    }
}

/* Convert a database status string to ItemStatus. */
static int item_status_from_string(
    const char *status,
    ItemStatus *result
)
{
    if (status == NULL || result == NULL)
        return 0;

    if (strcmp(status, "PENDING") == 0)
        *result = ITEM_PENDING;

    else if (strcmp(status, "ACTIVE") == 0)
        *result = ITEM_ACTIVE;

    else if (strcmp(status, "SOLD") == 0)
        *result = ITEM_SOLD;

    else if (strcmp(status, "UNSOLD") == 0)
        *result = ITEM_UNSOLD;

    else if (strcmp(status, "DELETED") == 0)
        *result = ITEM_DELETED;

    else
        return 0;

    return 1;
}

/* Validate an item name. */
static int valid_item_name(const char *name)
{
    if (name == NULL)
        return 0;

    size_t length = strlen(name);

    return length > 0 &&
           length <= ITEM_NAME_MAX;
}

/* Validate an item description. */
static int valid_item_description(
    const char *description
)
{
    if (description == NULL)
        return 0;

    return strlen(description) <=
           ITEM_DESCRIPTION_MAX;
}

/* Read a database row into an Item structure. */
static int read_item(
    sqlite3_stmt *stmt,
    Item *item
)
{
    if (stmt == NULL || item == NULL)
        return 0;

    memset(item, 0, sizeof(*item));

    item->id = sqlite3_column_int64(stmt, 0);
    item->room_id = sqlite3_column_int64(stmt, 1);
    item->seller_id = sqlite3_column_int64(stmt, 2);

    const unsigned char *name =
        sqlite3_column_text(stmt, 3);

    const unsigned char *description =
        sqlite3_column_text(stmt, 4);

    if (name == NULL || description == NULL)
        return 0;

    if (sqlite3_column_bytes(stmt, 3) > ITEM_NAME_MAX ||
        sqlite3_column_bytes(stmt, 4) > ITEM_DESCRIPTION_MAX)
        return 0;

    snprintf(
        item->name,
        sizeof(item->name),
        "%s",
        (const char *)name
    );

    snprintf(
        item->description,
        sizeof(item->description),
        "%s",
        (const char *)description
    );

    item->start_price =
        sqlite3_column_int64(stmt, 5);

    item->buy_now_price =
        sqlite3_column_int64(stmt, 6);

    item->current_price =
        sqlite3_column_int64(stmt, 7);

    item->duration_sec =
        sqlite3_column_int(stmt, 8);

    item->scheduled_start =
        sqlite3_column_int64(stmt, 9);

    item->created_at =
        sqlite3_column_int64(stmt, 10);

    const unsigned char *status =
        sqlite3_column_text(stmt, 11);

    if (!item_status_from_string(
            (const char *)status,
            &item->status))
        return 0;

    item->winner_id =
        sqlite3_column_int64(stmt, 12);

    item->started_at =
        sqlite3_column_int64(stmt, 13);

    item->ended_at =
        sqlite3_column_int64(stmt, 14);

    item->final_price =
        sqlite3_column_int64(stmt, 15);

    return 1;
}

/* Retrieve an item by its ID. */
int item_get_info(
    int64_t item_id,
    Item *item
)
{
    if (item_id <= 0 || item == NULL)
        return ITEM_BAD_REQUEST;

    sqlite3 *db = db_get();

    if (db == NULL)
        return ITEM_ERROR;

    const char *sql =
        "SELECT " ITEM_COLUMNS " "
        "FROM items "
        "WHERE id = ?;";

    sqlite3_stmt *stmt = NULL;

    if (sqlite3_prepare_v2(
            db, sql, -1, &stmt, NULL
        ) != SQLITE_OK)
        return ITEM_ERROR;

    if (sqlite3_bind_int64(
            stmt, 1, item_id
        ) != SQLITE_OK) {

        sqlite3_finalize(stmt);
        return ITEM_ERROR;
    }

    int rc = sqlite3_step(stmt);
    int result;

    if (rc == SQLITE_ROW) {
        result = read_item(stmt, item)
            ? ITEM_OK
            : ITEM_ERROR;
    }
    else if (rc == SQLITE_DONE) {
        result = ITEM_NOT_FOUND;
    }
    else {
        result = ITEM_ERROR;
    }

    sqlite3_finalize(stmt);

    return result;
}

/* Create a new auction item. */
int item_create(
    int64_t seller_id,
    int64_t room_id,
    const char *name,
    const char *description,
    int64_t start_price,
    int64_t buy_now_price,
    int duration_sec,
    int64_t scheduled_start,
    int64_t *item_id
)
{
    if (seller_id <= 0 ||
        room_id <= 0 ||
        item_id == NULL)
        return ITEM_BAD_REQUEST;

    *item_id = 0;

    if (description == NULL)
        description = "";

    if (!valid_item_name(name) ||
        !valid_item_description(description))
        return ITEM_BAD_REQUEST;

    if (start_price < 0 ||
        buy_now_price <= start_price ||
        duration_sec <= 0 ||
        scheduled_start < 0)
        return ITEM_BAD_REQUEST;

    sqlite3 *db = db_get();

    if (db == NULL)
        return ITEM_ERROR;

    /* Check whether the seller exists. */
    User seller;

    int result = account_get_profile(
        seller_id,
        &seller
    );

    if (result != ACCOUNT_OK)
        return result;

    /* Check whether the room exists and is open. */
    const char *room_sql =
        "SELECT is_open, owner_id FROM rooms WHERE id = ?;";

    sqlite3_stmt *stmt = NULL;

    if (sqlite3_prepare_v2(
            db, room_sql, -1, &stmt, NULL
        ) != SQLITE_OK)
        return ITEM_ERROR;

    if (sqlite3_bind_int64(
            stmt, 1, room_id
        ) != SQLITE_OK) {

        sqlite3_finalize(stmt);
        return ITEM_ERROR;
    }

    int rc = sqlite3_step(stmt);

    if (rc != SQLITE_ROW) {
        sqlite3_finalize(stmt);

        return rc == SQLITE_DONE
            ? ITEM_NOT_FOUND
            : ITEM_ERROR;
    }

    int is_open = sqlite3_column_int(stmt, 0);
    int64_t owner_id = sqlite3_column_int64(stmt, 1);

    sqlite3_finalize(stmt);
    stmt = NULL;

    if (!is_open)
        return ITEM_CONFLICT;

    /* The seller must own this room and still be in it. */
    if (seller_id != owner_id || room_is_member(seller_id, room_id) != 1)
        return ITEM_FORBIDDEN;

    /* Insert the new item into the database. */
    const char *sql =
        "INSERT INTO items ("
        "room_id, seller_id, name, description, "
        "start_price, buy_now_price, duration_sec, "
        "scheduled_start, current_price, status"
        ") VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, 'PENDING');";

    if (sqlite3_prepare_v2(
            db, sql, -1, &stmt, NULL
        ) != SQLITE_OK)
        return ITEM_ERROR;

    if (sqlite3_bind_int64(
            stmt, 1, room_id
        ) != SQLITE_OK ||

        sqlite3_bind_int64(
            stmt, 2, seller_id
        ) != SQLITE_OK ||

        sqlite3_bind_text(
            stmt, 3, name, -1, SQLITE_TRANSIENT
        ) != SQLITE_OK ||

        sqlite3_bind_text(
            stmt, 4, description, -1, SQLITE_TRANSIENT
        ) != SQLITE_OK ||

        sqlite3_bind_int64(
            stmt, 5, start_price
        ) != SQLITE_OK ||

        sqlite3_bind_int64(
            stmt, 6, buy_now_price
        ) != SQLITE_OK ||

        sqlite3_bind_int(
            stmt, 7, duration_sec
        ) != SQLITE_OK ||

        sqlite3_bind_int64(
            stmt, 8, scheduled_start
        ) != SQLITE_OK ||

        sqlite3_bind_int64(
            stmt, 9, start_price
        ) != SQLITE_OK) {

        sqlite3_finalize(stmt);
        return ITEM_ERROR;
    }

    rc = sqlite3_step(stmt);

    sqlite3_finalize(stmt);

    if (rc != SQLITE_DONE)
        return ITEM_ERROR;

    *item_id = sqlite3_last_insert_rowid(db);

    return ITEM_OK;
}

/* Soft-delete a pending auction item. */
int item_delete(
    int64_t user_id,
    int64_t item_id
)
{
    if (user_id <= 0 || item_id <= 0)
        return ITEM_BAD_REQUEST;

    sqlite3 *db = db_get();

    if (db == NULL)
        return ITEM_ERROR;

    /* Retrieve the item. */
    Item item;

    int result = item_get_info(
        item_id,
        &item
    );

    if (result != ITEM_OK)
        return result;

    /* Retrieve the room owner. */
    const char *owner_sql =
        "SELECT owner_id "
        "FROM rooms "
        "WHERE id = ?;";

    sqlite3_stmt *stmt = NULL;

    if (sqlite3_prepare_v2(
            db, owner_sql, -1, &stmt, NULL
        ) != SQLITE_OK)
        return ITEM_ERROR;

    if (sqlite3_bind_int64(
            stmt, 1, item.room_id
        ) != SQLITE_OK) {

        sqlite3_finalize(stmt);
        return ITEM_ERROR;
    }

    int rc = sqlite3_step(stmt);

    if (rc != SQLITE_ROW) {
        sqlite3_finalize(stmt);

        return rc == SQLITE_DONE
            ? ITEM_NOT_FOUND
            : ITEM_ERROR;
    }

    int64_t owner_id =
        sqlite3_column_int64(stmt, 0);

    sqlite3_finalize(stmt);
    stmt = NULL;

    /* Only the seller or room owner can delete. */
    if (user_id != item.seller_id &&
        user_id != owner_id)
        return ITEM_FORBIDDEN;

    /* Only pending items can be deleted. */
    if (item.status != ITEM_PENDING)
        return ITEM_CONFLICT;

    /* Perform soft deletion. */
    const char *sql =
        "UPDATE items "
        "SET status = 'DELETED' "
        "WHERE id = ? "
        "AND status = 'PENDING';";

    if (sqlite3_prepare_v2(
            db, sql, -1, &stmt, NULL
        ) != SQLITE_OK)
        return ITEM_ERROR;

    if (sqlite3_bind_int64(
            stmt, 1, item_id
        ) != SQLITE_OK) {

        sqlite3_finalize(stmt);
        return ITEM_ERROR;
    }

    rc = sqlite3_step(stmt);

    sqlite3_finalize(stmt);

    if (rc != SQLITE_DONE)
        return ITEM_ERROR;

    if (sqlite3_changes(db) != 1)
        return ITEM_CONFLICT;

    return ITEM_OK;
}

/* List auction items in a room. */
int item_list(
    int64_t room_id,
    const char *filter,
    Item *items,
    int capacity,
    int *count
)
{
    if (room_id <= 0 ||
        items == NULL ||
        capacity <= 0 ||
        count == NULL)
        return ITEM_BAD_REQUEST;

    *count = 0;

    if (filter == NULL)
        filter = "all";

    const char *condition = NULL;

    /* Determine the requested item filter. */
    if (strcmp(filter, "all") == 0) {
        condition =
            "status != 'DELETED'";
    }
    else if (strcmp(filter, "past") == 0) {
        condition =
            "status IN ('SOLD', 'UNSOLD')";
    }
    else if (strcmp(filter, "current") == 0) {
        condition =
            "status = 'ACTIVE'";
    }
    else if (strcmp(filter, "upcoming") == 0) {
        condition =
            "status = 'PENDING'";
    }
    else {
        return ITEM_BAD_REQUEST;
    }

    sqlite3 *db = db_get();

    if (db == NULL)
        return ITEM_ERROR;

    /* Check whether the room exists. */
    sqlite3_stmt *stmt = NULL;

    const char *room_sql =
        "SELECT id FROM rooms WHERE id = ?;";

    if (sqlite3_prepare_v2(
            db, room_sql, -1, &stmt, NULL
        ) != SQLITE_OK)
        return ITEM_ERROR;

    if (sqlite3_bind_int64(
            stmt, 1, room_id
        ) != SQLITE_OK) {

        sqlite3_finalize(stmt);
        return ITEM_ERROR;
    }

    int rc = sqlite3_step(stmt);

    sqlite3_finalize(stmt);
    stmt = NULL;

    if (rc == SQLITE_DONE)
        return ITEM_NOT_FOUND;

    if (rc != SQLITE_ROW)
        return ITEM_ERROR;

    /* Build the item query. */
    char sql[1024];

    int length = snprintf(
        sql,
        sizeof(sql),
        "SELECT " ITEM_COLUMNS " "
        "FROM items "
        "WHERE room_id = ? AND %s "
        /* Keep the live item visible even if older items fill the list. */
        "ORDER BY (status = 'ACTIVE') DESC, (status = 'PENDING') DESC, scheduled_start ASC, "
        "created_at ASC, id ASC "
        "LIMIT ?;",
        condition
    );

    if (length < 0 ||
        (size_t)length >= sizeof(sql))
        return ITEM_ERROR;

    if (sqlite3_prepare_v2(
            db, sql, -1, &stmt, NULL
        ) != SQLITE_OK)
        return ITEM_ERROR;

    if (sqlite3_bind_int64(
            stmt, 1, room_id
        ) != SQLITE_OK ||

        sqlite3_bind_int(
            stmt, 2, capacity
        ) != SQLITE_OK) {

        sqlite3_finalize(stmt);
        return ITEM_ERROR;
    }

    /* Read items into the output array. */
    while ((rc = sqlite3_step(stmt))
            == SQLITE_ROW) {

        if (*count >= capacity ||
            !read_item(stmt, &items[*count])) {

            sqlite3_finalize(stmt);
            *count = 0;

            return ITEM_ERROR;
        }

        (*count)++;
    }

    sqlite3_finalize(stmt);

    if (rc != SQLITE_DONE) {
        *count = 0;
        return ITEM_ERROR;
    }

    return ITEM_OK;
}
/* Search items the viewer may see across all rooms. */
int item_search(
    int64_t viewer_room_id,
    const char *keyword,
    int64_t from_time,
    int64_t to_time,
    const char *status,
    Item *items,
    int capacity,
    int *count
)
{
    if (items == NULL ||
        count == NULL ||
        capacity <= 0 ||
        viewer_room_id < 0)
        return ITEM_BAD_REQUEST;

    *count = 0;

    /* Validate the requested time range. */
    if (from_time < 0 || to_time < 0)
        return ITEM_BAD_REQUEST;

    if (from_time > 0 &&
        to_time > 0 &&
        from_time > to_time)
        return ITEM_BAD_REQUEST;

    /* Empty keyword means no keyword filter. */
    if (keyword == NULL)
        keyword = "";

    /* Empty status means all visible statuses. */
    if (status == NULL)
        status = "";

    /* Validate the requested status. */
    if (strcmp(status, "") != 0 &&
        strcmp(status, "all") != 0 &&
        strcmp(status, "PENDING") != 0 &&
        strcmp(status, "ACTIVE") != 0 &&
        strcmp(status, "SOLD") != 0 &&
        strcmp(status, "UNSOLD") != 0)
        return ITEM_BAD_REQUEST;

    if (strcmp(status, "all") == 0)
        status = "";

    sqlite3 *db = db_get();

    if (db == NULL)
        return ITEM_ERROR;

    const char *sql =
        "SELECT "
        "i.id, i.room_id, i.seller_id, "
        "i.name, i.description, "
        "i.start_price, i.buy_now_price, "
        "i.current_price, i.duration_sec, "
        "i.scheduled_start, i.created_at, "
        "i.status, i.winner_id, "
        "i.started_at, i.ended_at, i.final_price "
        "FROM items i "
        "JOIN rooms r ON r.id = i.room_id "
        "WHERE i.status != 'DELETED' "
        "AND (r.password_hash IS NULL OR r.id = ?6) "
        "AND ("
        "    ?1 = '' "
        "    OR instr(lower(i.name), lower(?1)) > 0 "
        "    OR instr(lower(i.description), lower(?1)) > 0"
        ") "
        "AND (?2 = 0 OR i.scheduled_start >= ?2) "
        "AND (?3 = 0 OR i.scheduled_start <= ?3) "
        "AND (?4 = '' OR i.status = ?4) "
        "ORDER BY i.scheduled_start ASC, "
        "i.created_at ASC, i.id ASC "
        "LIMIT ?5;";

    sqlite3_stmt *stmt = NULL;

    if (sqlite3_prepare_v2(
            db, sql, -1, &stmt, NULL
        ) != SQLITE_OK)
        return ITEM_ERROR;

    if (sqlite3_bind_text(
            stmt, 1, keyword, -1, SQLITE_TRANSIENT
        ) != SQLITE_OK ||

        sqlite3_bind_int64(
            stmt, 2, from_time
        ) != SQLITE_OK ||

        sqlite3_bind_int64(
            stmt, 3, to_time
        ) != SQLITE_OK ||

        sqlite3_bind_text(
            stmt, 4, status, -1, SQLITE_TRANSIENT
        ) != SQLITE_OK ||

        sqlite3_bind_int(
            stmt, 5, capacity
        ) != SQLITE_OK ||

        sqlite3_bind_int64(
            stmt, 6, viewer_room_id
        ) != SQLITE_OK) {

        sqlite3_finalize(stmt);
        return ITEM_ERROR;
    }

    int rc;

    /* Read matching items. */
    while ((rc = sqlite3_step(stmt))
           == SQLITE_ROW) {

        if (*count >= capacity ||
            !read_item(stmt, &items[*count])) {

            sqlite3_finalize(stmt);
            *count = 0;

            return ITEM_ERROR;
        }

        (*count)++;
    }

    sqlite3_finalize(stmt);

    if (rc != SQLITE_DONE) {
        *count = 0;
        return ITEM_ERROR;
    }

    return ITEM_OK;
}
/* Retrieve the next eligible pending item. */
int item_get_next(
    int64_t room_id,
    int64_t now,
    Item *item
)
{
    /* Validate input parameters. */
    if (room_id <= 0 ||
        now <= 0 ||
        item == NULL)
        return ITEM_BAD_REQUEST;

    sqlite3 *db = db_get();

    if (db == NULL)
        return ITEM_ERROR;

    /* Find the earliest eligible pending item. */
    const char *sql =
        "SELECT "
        "id, room_id, seller_id, "
        "name, description, "
        "start_price, buy_now_price, "
        "current_price, duration_sec, "
        "scheduled_start, created_at, "
        "status, winner_id, "
        "started_at, ended_at, final_price "
        "FROM items "
        "WHERE room_id = ? "
        "AND status = 'PENDING' "
        "AND scheduled_start <= ? "
        "ORDER BY scheduled_start ASC, "
        "created_at ASC, id ASC "
        "LIMIT 1;";

    sqlite3_stmt *stmt = NULL;

    /* Prepare the SQL statement. */
    if (sqlite3_prepare_v2(
            db, sql, -1, &stmt, NULL
        ) != SQLITE_OK)
        return ITEM_ERROR;

    /* Bind query parameters. */
    if (sqlite3_bind_int64(
            stmt, 1, room_id
        ) != SQLITE_OK ||

        sqlite3_bind_int64(
            stmt, 2, now
        ) != SQLITE_OK) {

        sqlite3_finalize(stmt);
        return ITEM_ERROR;
    }

    int rc = sqlite3_step(stmt);

    /* No eligible pending item exists. */
    if (rc == SQLITE_DONE) {
        sqlite3_finalize(stmt);
        return ITEM_NOT_FOUND;
    }

    /* Handle database errors. */
    if (rc != SQLITE_ROW) {
        sqlite3_finalize(stmt);
        return ITEM_ERROR;
    }

    /* Convert the database row into an Item. */
    if (!read_item(stmt, item)) {
        sqlite3_finalize(stmt);
        return ITEM_ERROR;
    }

    sqlite3_finalize(stmt);

    return ITEM_OK;
}