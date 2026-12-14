#include "room.h"
#include "account.h"
#include "db.h"

#include <stdio.h>
#include <string.h>

#include <openssl/evp.h>
#include <openssl/rand.h>
#include <openssl/crypto.h>

#define SALT_SIZE 16
#define HASH_SIZE 32
#define PASSWORD_RECORD_SIZE 98

static int check_user(int64_t user_id)
{
    User user;

    if (user_id <= 0)
        return ROOM_UNAUTHORIZED;

    int result = account_get_profile(user_id, &user);

    if (result == ACCOUNT_OK)
        return ROOM_OK;

    if (result == ACCOUNT_NOT_FOUND)
        return ROOM_UNAUTHORIZED;

    return ROOM_ERROR;
}

static void to_hex(
    const unsigned char *data,
    int length,
    char *output
)
{
    const char *hex = "0123456789abcdef";

    for (int i = 0; i < length; i++) {
        output[i * 2] = hex[data[i] >> 4];
        output[i * 2 + 1] = hex[data[i] & 15];
    }

    output[length * 2] = '\0';
}

static int hash_room_password(
    const char *password,
    const char *salt,
    char *output
)
{
    unsigned char hash[HASH_SIZE];
    unsigned int length = 0;

    EVP_MD_CTX *ctx = EVP_MD_CTX_new();

    if (ctx == NULL)
        return 0;

    int ok =
        EVP_DigestInit_ex(ctx, EVP_sha256(), NULL) == 1 &&
        EVP_DigestUpdate(ctx, salt, strlen(salt)) == 1 &&
        EVP_DigestUpdate(ctx, password, strlen(password)) == 1 &&
        EVP_DigestFinal_ex(ctx, hash, &length) == 1;

    EVP_MD_CTX_free(ctx);

    if (!ok || length != HASH_SIZE)
        return 0;

    to_hex(hash, HASH_SIZE, output);

    return 1;
}

static int make_password_record(
    const char *password,
    char *record
)
{
    unsigned char salt[SALT_SIZE];

    char salt_hex[SALT_SIZE * 2 + 1];
    char hash_hex[HASH_SIZE * 2 + 1];

    if (RAND_bytes(salt, SALT_SIZE) != 1)
        return 0;

    to_hex(salt, SALT_SIZE, salt_hex);

    if (!hash_room_password(password, salt_hex, hash_hex))
        return 0;

    snprintf(
        record,
        PASSWORD_RECORD_SIZE,
        "%s:%s",
        salt_hex,
        hash_hex
    );

    return 1;
}

static int verify_room_password(
    const char *password,
    const char *record
)
{
    char salt[SALT_SIZE * 2 + 1];
    char hash[HASH_SIZE * 2 + 1];

    if (password == NULL ||
        strlen(password) > ROOM_PASSWORD_MAX ||
        strlen(record) != 97 ||
        record[32] != ':')
        return 0;

    memcpy(salt, record, 32);
    salt[32] = '\0';

    if (!hash_room_password(password, salt, hash))
        return 0;

    return CRYPTO_memcmp(hash, record + 33, 64) == 0;
}

int room_create(
    int64_t owner_id,
    const char *name,
    const char *description,
    const char *password,
    int64_t *room_id
)
{
    if (room_id == NULL || name == NULL)
        return ROOM_BAD_REQUEST;

    *room_id = 0;

    int result = check_user(owner_id);

    if (result != ROOM_OK)
        return result;

    if (strlen(name) == 0 ||
        strlen(name) > ROOM_NAME_MAX)
        return ROOM_BAD_REQUEST;

    if (description == NULL)
        description = "";

    if (strlen(description) > ROOM_DESCRIPTION_MAX)
        return ROOM_BAD_REQUEST;

    int is_private =
        password != NULL && password[0] != '\0';

    char record[PASSWORD_RECORD_SIZE];

    if (is_private) {
        if (strlen(password) > ROOM_PASSWORD_MAX)
            return ROOM_BAD_REQUEST;

        if (!make_password_record(password, record))
            return ROOM_ERROR;
    }

    sqlite3 *db = db_get();

    if (db == NULL)
        return ROOM_ERROR;

    const char *sql =
        "INSERT INTO rooms "
        "(name, description, owner_id, password_hash) "
        "VALUES (?, ?, ?, ?);";

    sqlite3_stmt *stmt = NULL;

    if (sqlite3_prepare_v2(
            db, sql, -1, &stmt, NULL
        ) != SQLITE_OK)
        return ROOM_ERROR;

    int rc = SQLITE_ERROR;

    if (sqlite3_bind_text(
            stmt, 1, name, -1, SQLITE_TRANSIENT
        ) != SQLITE_OK ||
        sqlite3_bind_text(
            stmt, 2, description, -1, SQLITE_TRANSIENT
        ) != SQLITE_OK ||
        sqlite3_bind_int64(
            stmt, 3, owner_id
        ) != SQLITE_OK)
        goto cleanup;

    if (is_private) {
        if (sqlite3_bind_text(
                stmt, 4, record, -1, SQLITE_TRANSIENT
            ) != SQLITE_OK)
            goto cleanup;
    } else {
        if (sqlite3_bind_null(stmt, 4) != SQLITE_OK)
            goto cleanup;
    }

    /* No room should survive if its owner cannot join. */
    if (db_begin() != 0)
        goto cleanup;

    rc = sqlite3_step(stmt);
    sqlite3_finalize(stmt);
    if (rc != SQLITE_DONE) {
        db_rollback();
        return ROOM_ERROR;
    }

    int64_t created = sqlite3_last_insert_rowid(db);
    result = room_join(owner_id, created, password);
    if (result != ROOM_OK || db_commit() != 0) {
        db_rollback();
        return result != ROOM_OK ? result : ROOM_ERROR;
    }

    *room_id = created;
    return ROOM_OK;

cleanup:
    sqlite3_finalize(stmt);
    return ROOM_ERROR;
}
/* Read room information from a SQLite result row. */
static void read_room(sqlite3_stmt *stmt, Room *room)
{
    memset(room, 0, sizeof(*room));

    room->id = sqlite3_column_int64(stmt, 0);
    room->owner_id = sqlite3_column_int64(stmt, 1);

    const unsigned char *name =
        sqlite3_column_text(stmt, 2);

    const unsigned char *description =
        sqlite3_column_text(stmt, 3);

    snprintf(
        room->name,
        sizeof(room->name),
        "%s",
        name ? (const char *)name : ""
    );

    snprintf(
        room->description,
        sizeof(room->description),
        "%s",
        description ? (const char *)description : ""
    );

    room->is_private = sqlite3_column_int(stmt, 4);
    room->is_open = sqlite3_column_int(stmt, 5);
    room->created_at = sqlite3_column_int64(stmt, 6);
    room->member_count = sqlite3_column_int(stmt, 7);
    room->closes_at_ms = sqlite3_column_int64(stmt, 8);
}

int room_get_info(int64_t room_id, Room *room)
{
    if (room_id <= 0 || room == NULL)
        return ROOM_BAD_REQUEST;

    sqlite3 *db = db_get();

    if (db == NULL)
        return ROOM_ERROR;

    const char *sql =
        "SELECT r.id, r.owner_id, "
        "r.name, r.description, "
        "(r.password_hash IS NOT NULL), "
        "r.is_open, r.created_at, "
        "(SELECT COUNT(*) FROM room_visits v "
        "WHERE v.room_id = r.id "
        "AND v.left_at IS NULL), d.closes_at_ms "
        "FROM rooms r LEFT JOIN room_deadlines d ON d.room_id = r.id "
        "WHERE r.id = ?;";

    sqlite3_stmt *stmt = NULL;

    if (sqlite3_prepare_v2(
            db, sql, -1, &stmt, NULL
        ) != SQLITE_OK)
        return ROOM_ERROR;

    if (sqlite3_bind_int64(
            stmt, 1, room_id
        ) != SQLITE_OK) {

        sqlite3_finalize(stmt);
        return ROOM_ERROR;
    }

    int rc = sqlite3_step(stmt);
    int result;

    if (rc == SQLITE_ROW) {
        read_room(stmt, room);
        result = ROOM_OK;
    } else if (rc == SQLITE_DONE) {
        result = ROOM_NOT_FOUND;
    } else {
        result = ROOM_ERROR;
    }

    sqlite3_finalize(stmt);

    return result;
}

int room_list(
    Room *rooms,
    int capacity,
    int *count
)
{
    if (rooms == NULL ||
        count == NULL ||
        capacity <= 0)
        return ROOM_BAD_REQUEST;

    *count = 0;

    sqlite3 *db = db_get();

    if (db == NULL)
        return ROOM_ERROR;

    const char *sql =
        "SELECT r.id, r.owner_id, "
        "r.name, r.description, "
        "(r.password_hash IS NOT NULL), "
        "r.is_open, r.created_at, "
        "(SELECT COUNT(*) FROM room_visits v "
        "WHERE v.room_id = r.id "
        "AND v.left_at IS NULL), r.closes_at_ms "
        "FROM open_rooms r "
        "ORDER BY r.created_at DESC, r.id DESC "
        "LIMIT ?;";

    sqlite3_stmt *stmt = NULL;

    if (sqlite3_prepare_v2(
            db, sql, -1, &stmt, NULL
        ) != SQLITE_OK)
        return ROOM_ERROR;

    if (sqlite3_bind_int(
            stmt, 1, capacity
        ) != SQLITE_OK) {

        sqlite3_finalize(stmt);
        return ROOM_ERROR;
    }

    int rc;

    while ((rc = sqlite3_step(stmt)) == SQLITE_ROW) {
        read_room(stmt, &rooms[*count]);
        (*count)++;
    }

    sqlite3_finalize(stmt);

    if (rc != SQLITE_DONE) {
        *count = 0;
        return ROOM_ERROR;
    }

    return ROOM_OK;
}



int room_get_user_room(
    int64_t user_id,
    int64_t *room_id
)
{
    if (user_id <= 0 || room_id == NULL)
        return ROOM_BAD_REQUEST;

    *room_id = 0;

    sqlite3 *db = db_get();

    if (db == NULL)
        return ROOM_ERROR;

    const char *sql =
        "SELECT room_id "
        "FROM room_visits "
        "WHERE user_id = ? "
        "AND left_at IS NULL "
        "ORDER BY id DESC "
        "LIMIT 1;";

    sqlite3_stmt *stmt = NULL;

    if (sqlite3_prepare_v2(
            db, sql, -1, &stmt, NULL
        ) != SQLITE_OK)
        return ROOM_ERROR;

    if (sqlite3_bind_int64(
            stmt, 1, user_id
        ) != SQLITE_OK) {

        sqlite3_finalize(stmt);
        return ROOM_ERROR;
    }

    int rc = sqlite3_step(stmt);

    if (rc == SQLITE_ROW)
        *room_id = sqlite3_column_int64(stmt, 0);

    sqlite3_finalize(stmt);

    if (rc == SQLITE_ROW || rc == SQLITE_DONE)
        return ROOM_OK;

    return ROOM_ERROR;
}

int room_is_member(
    int64_t user_id,
    int64_t room_id
)
{
    if (user_id <= 0 || room_id <= 0)
        return 0;

    int64_t current_room_id = 0;

    int result = room_get_user_room(
        user_id,
        &current_room_id
    );

    if (result != ROOM_OK)
        return 0;

    return current_room_id == room_id;
}


int room_get_member_count(
    int64_t room_id,
    int *count
)
{
    if (room_id <= 0 || count == NULL)
        return ROOM_BAD_REQUEST;

    *count = 0;

    Room room;

    int result = room_get_info(room_id, &room);

    if (result != ROOM_OK)
        return result;

    *count = room.member_count;

    return ROOM_OK;
}

int room_join(
    int64_t user_id,
    int64_t room_id,
    const char *password
)
{
    if (room_id <= 0)
        return ROOM_BAD_REQUEST;

    int result = check_user(user_id);

    if (result != ROOM_OK)
        return result;

    int64_t current_room_id = 0;

    result = room_get_user_room(
        user_id,
        &current_room_id
    );

    if (result != ROOM_OK)
        return result;

    if (current_room_id != 0)
        return ROOM_CONFLICT;

    sqlite3 *db = db_get();

    if (db == NULL)
        return ROOM_ERROR;

    const char *sql =
        "SELECT is_open, password_hash "
        "FROM rooms WHERE id = ?;";

    sqlite3_stmt *stmt = NULL;

    if (sqlite3_prepare_v2(
            db, sql, -1, &stmt, NULL
        ) != SQLITE_OK)
        return ROOM_ERROR;

    if (sqlite3_bind_int64(
            stmt, 1, room_id
        ) != SQLITE_OK) {

        sqlite3_finalize(stmt);
        return ROOM_ERROR;
    }

    int rc = sqlite3_step(stmt);

    if (rc != SQLITE_ROW) {
        sqlite3_finalize(stmt);

        return rc == SQLITE_DONE
            ? ROOM_NOT_FOUND
            : ROOM_ERROR;
    }

    int is_open = sqlite3_column_int(stmt, 0);

    if (!is_open) {
        sqlite3_finalize(stmt);
        return ROOM_FORBIDDEN;
    }

    /* Verify private room password. */
    if (sqlite3_column_type(stmt, 1) != SQLITE_NULL) {

        const unsigned char *record =
            sqlite3_column_text(stmt, 1);

        if (record == NULL) {
            sqlite3_finalize(stmt);
            return ROOM_ERROR;
        }

        if (!verify_room_password(
                password,
                (const char *)record
            )) {

            sqlite3_finalize(stmt);
            return ROOM_FORBIDDEN;
        }
    }

    sqlite3_finalize(stmt);
    stmt = NULL;

    /* Record room membership. */
    const char *insert_sql =
        "INSERT INTO room_visits "
        "(room_id, user_id) "
        "SELECT id, ?2 FROM open_rooms WHERE id = ?1;";

    if (sqlite3_prepare_v2(
            db, insert_sql, -1, &stmt, NULL
        ) != SQLITE_OK)
        return ROOM_ERROR;

    if (sqlite3_bind_int64(
            stmt, 1, room_id
        ) != SQLITE_OK ||

        sqlite3_bind_int64(
            stmt, 2, user_id
        ) != SQLITE_OK) {

        sqlite3_finalize(stmt);
        return ROOM_ERROR;
    }

    rc = sqlite3_step(stmt);

    sqlite3_finalize(stmt);

    if (rc != SQLITE_DONE)
        return ROOM_ERROR;
    return sqlite3_changes(db) == 1 ? ROOM_OK : ROOM_FORBIDDEN;
}

int room_leave(int64_t user_id)
{
    int result = check_user(user_id);

    if (result != ROOM_OK)
        return result;

    sqlite3 *db = db_get();

    if (db == NULL)
        return ROOM_ERROR;

    const char *sql =
        "UPDATE room_visits "
        "SET left_at = MAX("
        "joined_at, "
        "CAST(strftime('%s', 'now') AS INTEGER)) "
        "WHERE user_id = ? "
        "AND left_at IS NULL;";

    sqlite3_stmt *stmt = NULL;

    if (sqlite3_prepare_v2(
            db, sql, -1, &stmt, NULL
        ) != SQLITE_OK)
        return ROOM_ERROR;

    if (sqlite3_bind_int64(
            stmt, 1, user_id
        ) != SQLITE_OK) {

        sqlite3_finalize(stmt);
        return ROOM_ERROR;
    }

    int rc = sqlite3_step(stmt);

    int changed = sqlite3_changes(db);

    sqlite3_finalize(stmt);

    if (rc != SQLITE_DONE)
        return ROOM_ERROR;

    if (changed == 0)
        return ROOM_CONFLICT;

    return ROOM_OK;
}

int room_kick(
    int64_t owner_id,
    int64_t room_id,
    int64_t target_user_id
)
{
    if (room_id <= 0 || target_user_id <= 0)
        return ROOM_BAD_REQUEST;

    int result = check_user(owner_id);

    if (result != ROOM_OK)
        return result;

    Room room;

    result = room_get_info(room_id, &room);

    if (result != ROOM_OK)
        return result;

    /* Only the room owner can kick members. */
    if (room.owner_id != owner_id)
        return ROOM_FORBIDDEN;

    /* The owner cannot kick themselves. */
    if (owner_id == target_user_id)
        return ROOM_BAD_REQUEST;

    int64_t current_room_id = 0;

    result = room_get_user_room(
        target_user_id,
        &current_room_id
    );

    if (result != ROOM_OK)
        return result;

    if (current_room_id != room_id)
        return ROOM_NOT_FOUND;

    return room_leave(target_user_id);
}
int room_is_open(int64_t room_id)
{
    sqlite3_stmt *stmt = NULL;
    if (sqlite3_prepare_v2(db_get(), "SELECT 1 FROM open_rooms WHERE id = ?;",
                           -1, &stmt, NULL) != SQLITE_OK)
        return 0;
    int open = sqlite3_bind_int64(stmt, 1, room_id) == SQLITE_OK &&
               sqlite3_step(stmt) == SQLITE_ROW;
    sqlite3_finalize(stmt);
    return open;
}

/* Statements use ?1 for the room and ?2 for its deadline in milliseconds. */
static int close_step(const char *sql, int64_t room_id, int64_t deadline)
{
    sqlite3_stmt *stmt = NULL;
    if (sqlite3_prepare_v2(db_get(), sql, -1, &stmt, NULL) != SQLITE_OK)
        return 0;
    int ok = sqlite3_bind_int64(stmt, 1, room_id) == SQLITE_OK &&
             (sqlite3_bind_parameter_count(stmt) == 1 ||
              sqlite3_bind_int64(stmt, 2, deadline) == SQLITE_OK) &&
             sqlite3_step(stmt) == SQLITE_DONE;
    sqlite3_finalize(stmt);
    return ok;
}

int room_close_due(int64_t now_ms, int64_t *room_id, int64_t *deadline_ms)
{
    *room_id = 0;
    *deadline_ms = 0;
    sqlite3_stmt *stmt = NULL;
    const char *sql = "SELECT room_id, closes_at_ms FROM room_deadlines "
                      "WHERE closes_at_ms <= ? ORDER BY closes_at_ms LIMIT 1;";
    if (sqlite3_prepare_v2(db_get(), sql, -1, &stmt, NULL) != SQLITE_OK)
        return ROOM_ERROR;
    int rc = sqlite3_bind_int64(stmt, 1, now_ms);
    if (rc == SQLITE_OK)
        rc = sqlite3_step(stmt);
    int64_t id = rc == SQLITE_ROW ? sqlite3_column_int64(stmt, 0) : 0;
    int64_t deadline = rc == SQLITE_ROW ? sqlite3_column_int64(stmt, 1) : 0;
    sqlite3_finalize(stmt);
    if (rc == SQLITE_DONE)
        return ROOM_OK;
    if (rc != SQLITE_ROW || db_begin() != 0)
        return ROOM_ERROR;

    /* A slow tick or a restart can cross both deadlines. Honor the earlier one.
     * Keep bids for statistics. DELETED hides canceled items without erasing rows. */
    const char *steps[] = {
        "UPDATE rooms SET is_open=0 WHERE id=?1;",
        "UPDATE items SET status=CASE WHEN winner_id IS NULL THEN 'UNSOLD' ELSE 'SOLD' END, "
        "final_price=CASE WHEN winner_id IS NOT NULL THEN current_price END, "
        "ended_at=COALESCE(ends_at, started_at + duration_sec) "
        "WHERE room_id=?1 AND status='ACTIVE' AND COALESCE(ends_at, started_at + duration_sec)*1000 < ?2;",
        "UPDATE items SET status='DELETED', winner_id=NULL, final_price=NULL, ended_at=?2/1000 "
        "WHERE room_id=?1 AND status IN ('PENDING','ACTIVE');",
        "UPDATE room_visits SET left_at=MAX(joined_at, ?2/1000) WHERE room_id=?1 AND left_at IS NULL;",
        "DELETE FROM room_deadlines WHERE room_id=?1;"
    };
    for (size_t i = 0; i < sizeof(steps) / sizeof(steps[0]); ++i) {
        if (!close_step(steps[i], id, deadline)) {
            db_rollback();
            return ROOM_ERROR;
        }
    }
    if (db_commit() != 0) {
        db_rollback();
        return ROOM_ERROR;
    }
    *room_id = id;
    *deadline_ms = deadline;
    return ROOM_OK;
}
