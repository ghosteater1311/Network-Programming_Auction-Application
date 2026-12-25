#include <limits.h>
#include "core.h"
#include "db.h"
#include "account.h"
#include <time.h>
#include "room.h"
#include "item.h"
#include "auction.h"
#include "history.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>

/* =============================================
 * AUCTION EVENT CALLBACK
 * ============================================= */

static void on_auction_event(
    const AuctionEvent *event
)
{
    if (event == NULL)
        return;

    const char *event_name = NULL;

    switch (event->type) {
        case AUCTION_EVENT_ITEM_STARTED:
            event_name = EVT_ITEM_STARTED;
            break;

        case AUCTION_EVENT_NEW_BID:
            event_name = EVT_NEW_BID;
            break;

        case AUCTION_EVENT_TIME_WARNING:
            event_name = EVT_TIME_WARNING;
            break;

        case AUCTION_EVENT_ITEM_SOLD:
            event_name = EVT_ITEM_SOLD;
            break;

        case AUCTION_EVENT_ITEM_UNSOLD:
            event_name = EVT_ITEM_UNSOLD;
            break;

        default:
            return;
    }

    buf_t ev;
    buf_init(&ev, 0);

    wr_t w = wr_evt(&ev, event_name);

    wr_kv(
        &w, F_ROOM_ID, "%lld",
        (long long)event->room_id
    );

    wr_kv(
        &w, F_ITEM_ID, "%lld",
        (long long)event->item_id
    );

    wr_kv(
        &w, "user_id", "%lld",
        (long long)event->user_id
    );

    wr_kv(
        &w, F_AMOUNT, "%lld",
        (long long)event->amount
    );

    wr_kv(
        &w, F_ENDS_AT, "%lld",
        (long long)event->ends_at
    );

    wr_kv(
        &w, F_SERVER_TIME, "%lld",
        (long long)event->server_time
    );

    if (event->user_id > 0 &&
        (event->type == AUCTION_EVENT_NEW_BID ||
         event->type == AUCTION_EVENT_TIME_WARNING ||
         event->type == AUCTION_EVENT_ITEM_SOLD)) {
        User bidder;
        if (account_get_profile(event->user_id, &bidder) == ACCOUNT_OK)
            wr_kv(&w, F_USERNAME, "%s", bidder.username);
    }

    if (wr_end(&w) == 0) {
        evt_send_room(
            event->room_id,
            &ev,
            0
        );
    }

    buf_free(&ev);
}
  /* =============================================
 * AUCTION TIMER
 * ============================================= */

#define AUCTION_TICK_INTERVAL_MS 100

static timer_id auction_timer_id = 0;

static void clear_closed_room(client_t *c, void *arg)
{
    if (c->room_id == *(int64_t *)arg)
        client_set_room(c, 0);
}

static int close_due_rooms(int64_t now_ms)
{
    for (;;) {
        int64_t id, deadline;
        if (room_close_due(now_ms, &id, &deadline) != ROOM_OK)
            return -1;
        if (!id)
            return 0;

        auction_room_closed(id, deadline);
        buf_t ev;
        buf_init(&ev, 0);
        wr_t w = wr_evt(&ev, EVT_ROOM_CLOSED);
        wr_kv(&w, F_ROOM_ID, "%lld", (long long)id);
        wr_kv(&w, F_REASON, "%s", "seller_timeout");
        if (wr_end(&w) == 0)
            evt_send_room(id, &ev, 0);
        buf_free(&ev);
        clients_foreach(clear_closed_room, &id);
        LOG_I("room_closed", "room=%lld reason=seller_timeout", (long long)id);
    }
}

static void write_room_deadline(wr_t *w, const Room *room)
{
    if (room->closes_at_ms) {
        wr_kv(w, "closes_at_ms", "%lld", (long long)room->closes_at_ms);
        wr_kv(w, "server_time_ms", "%lld", (long long)now_epoch_ms());
    }
}

/* =============================================
 * ADDITIVE UI DISPLAY FIELDS (isolated helpers)
 * Keep existing reply fields untouched so these
 * extra fields can be removed cleanly if needed.
 * ============================================= */

static void write_owner_username(
    wr_t *w,
    const char *key,
    int64_t owner_id
)
{
    User owner;
    if (owner_id > 0 && account_get_profile(owner_id, &owner) == ACCOUNT_OK)
        wr_kv(w, key, "%s", owner.username);
}

static void write_active_highest_bidder(
    wr_t *w,
    const ActiveAuction *active
)
{
    if (active != NULL && active->highest_bidder_id > 0) {
        wr_kv(
            w, "highest_bidder_id", "%lld",
            (long long)active->highest_bidder_id
        );
        write_owner_username(
            w, "highest_bidder_name",
            active->highest_bidder_id
        );
    }
}

static void write_item_highest_bidder(
    wr_t *w,
    int index,
    const Item *item
)
{
    int64_t bidder_id = 0;

    if (item->status == ITEM_ACTIVE) {
        ActiveAuction active;
        if (auction_get_active(item->room_id, &active) == AUCTION_OK &&
            active.item_id == item->id) {
            bidder_id = active.highest_bidder_id;
        }
    } else if (item->status == ITEM_SOLD) {
        bidder_id = item->winner_id;
    }

    if (bidder_id > 0) {
        char key[64];
        snprintf(key, sizeof(key), "item_%d_highest_bidder_id", index);
        wr_kv(w, key, "%lld", (long long)bidder_id);
        snprintf(key, sizeof(key), "item_%d_highest_bidder_name", index);
        write_owner_username(w, key, bidder_id);
    }
}

#define MODULE_MEMBER_LIST_LIMIT 64

typedef struct {
    int64_t room_id;
    wr_t   *w;
    int     count;
} MemberWriteCtx;

static void append_room_member(client_t *c, void *arg)
{
    MemberWriteCtx *ctx = arg;
    if (ctx->count >= MODULE_MEMBER_LIST_LIMIT)
        return;
    if (c->user_id <= 0 || c->room_id != ctx->room_id)
        return;

    char key[64];
    snprintf(key, sizeof(key), "member_%d_id", ctx->count);
    wr_kv(ctx->w, key, "%lld", (long long)c->user_id);

    snprintf(key, sizeof(key), "member_%d_username", ctx->count);
    wr_kv(ctx->w, key, "%s", c->username);

    ctx->count++;
}

static void write_room_members(
    wr_t *w,
    const client_t *viewer,
    int64_t room_id
)
{
    if (viewer == NULL || viewer->room_id != room_id || room_id <= 0)
        return;

    MemberWriteCtx ctx = { .room_id = room_id, .w = w, .count = 0 };
    clients_foreach(append_room_member, &ctx);
    wr_kv(w, "members_count", "%d", ctx.count);
}

static void on_auction_timer(void *arg)
{
    (void)arg;

    int64_t now_ms = now_epoch_ms();
    if (close_due_rooms(now_ms) != 0) {
        LOG_E("room_close_failed", "time_ms=%lld", (long long)now_ms);
        return;
    }
    auction_tick(now_ms / 1000);
}


/* =============================================
 * 1. MODULE INITIALIZATION
 * ============================================= */

int modules_init(const char *db_path)
{
    if (db_path == NULL)
        return -1;

    /* Open SQLite database. */
    if (db_open(db_path) != 0) {
        fprintf(stderr, "[MODULES] Database open failed.\n");
        return -1;
    }

    /* Initialize database schema. */
    if (db_init_schema("server/sql/schema.sql") != 0) {
        fprintf(stderr, "[MODULES] Schema initialization failed.\n");

        db_close();
        return -1;
    }

    /* Initialize auction engine. */
    if (auction_init() != AUCTION_OK) {
        fprintf(stderr, "[MODULES] Auction initialization failed.\n");

        db_close();
        return -1;
    }

    /* A crash can leave visits open. No TCP session survives a restart.
     * Close those visits once and keep any existing seller deadlines. */
    int64_t now_ms = now_epoch_ms();
    if (db_exec("UPDATE room_visits SET left_at=MAX(joined_at, strftime('%s','now')+0) "
                "WHERE left_at IS NULL;") != 0 ||
        close_due_rooms(now_ms) != 0 ||
        auction_recover(now_ms / 1000) != AUCTION_OK) {
        fprintf(stderr, "[MODULES] Auction recovery failed.\n");

        auction_cleanup();
        db_close();

        return -1;
    }

    /* Register auction event callback. */
auction_set_event_callback(on_auction_event);

/* Start periodic auction timer. */
auction_timer_id = timer_add_every(
    AUCTION_TICK_INTERVAL_MS,
    on_auction_timer,
    NULL
);

if (auction_timer_id == 0) {
    fprintf(
        stderr,
        "[MODULES] Auction timer initialization failed.\n"
    );

    auction_set_event_callback(NULL);
    auction_cleanup();
    db_close();

    return -1;
}

    printf("[MODULES] Initialized successfully.\n");

    return 0;
}

/* =============================================
 * 2. SESSION CLEANUP
 * ============================================= */

static void broadcast_room_member(
    const char *event_name,
    int64_t room_id,
    int64_t user_id,
    const char *username
);

static void on_session_end(
    client_t *c,
    session_end_reason why
)
{
    if (c == NULL)
        return;

    if (c->user_id > 0 && c->room_id > 0) {

        int64_t room_id = c->room_id;
        int64_t user_id = c->user_id;

        char username[MAX_USERNAME + 1];

        snprintf(
            username,
            sizeof(username),
            "%s",
            c->username
        );

        int left = room_leave(user_id) == ROOM_OK;

        client_set_room(c, 0);

        if (left && why != END_SHUTDOWN) {
            broadcast_room_member(
                EVT_USER_LEFT,
                room_id,
                user_id,
                username
            );
        }
    }
}

/* =============================================
 * 3. SERVER SHUTDOWN
 * ============================================= */

static void on_shutdown(void)
{
    /* Stop the auction timer. */
    if (auction_timer_id != 0) {
        timer_cancel(auction_timer_id);

        auction_timer_id = 0;
    }

    /* Remove the auction event callback. */
    auction_set_event_callback(NULL);

    /* Release auction resources. */
    auction_cleanup();

    /* Close the database. */
    db_close();

    printf("[MODULES] Shutdown completed.\n");
}
/* =============================================
 * CORE HOOKS
 * ============================================= */

const core_hooks_t modules_hooks = {
    .on_session_end = on_session_end,
    .on_client_close = NULL,
    .on_shutdown = on_shutdown
};

/* Convert account errors to protocol messages. */
static const char *account_error_message(int result)
{
    switch (result) {
        case ACCOUNT_BAD_REQUEST:
            return "invalid_fields";

        case ACCOUNT_UNAUTHORIZED:
            return "bad_credentials";

        case ACCOUNT_NOT_FOUND:
            return "user_not_found";

        case ACCOUNT_CONFLICT:
            return "username_exists";

        default:
            return "internal_error";
    }
}

/* =============================================
 * REGISTER
 * ============================================= */

static void cmd_register(
    client_t *c,
    const msg_view_t *req
)
{
    const char *username =
        msg_view_get(req, F_USERNAME);

    const char *password =
        msg_view_get(req, F_PASSWORD);

    if (client_logged_in(c)) {
        reply_err(c, req, 409, "session_exists");
        return;
    }

    if (username == NULL || password == NULL) {
        reply_err(c, req, 400, "missing_fields");
        return;
    }

    int64_t user_id = 0;

    int result = account_register(
        username,
        password,
        &user_id
    );

    if (result != ACCOUNT_OK) {
        reply_err(
            c,
            req,
            result,
            account_error_message(result)
        );

        return;
    }

    wr_t w = reply_begin(c, req, 200);

    wr_kv(
        &w,
        "user_id",
        "%lld",
        (long long)user_id
    );

    wr_kv(&w, F_USERNAME, "%s", username);

    reply_end(c, &w);
}

/* =============================================
 * LOGIN
 * ============================================= */

static void cmd_login(
    client_t *c,
    const msg_view_t *req
)
{
    const char *username =
        msg_view_get(req, F_USERNAME);

    const char *password =
        msg_view_get(req, F_PASSWORD);

    if (client_logged_in(c)) {
        reply_err(c, req, 409, "session_exists");
        return;
    }

    if (username == NULL || password == NULL) {
        reply_err(c, req, 400, "missing_fields");
        return;
    }

    User user;

    int result = account_authenticate(
        username,
        password,
        &user
    );

    if (result != ACCOUNT_OK) {
        reply_err(
            c,
            req,
            result,
            account_error_message(result)
        );

        return;
    }

    int session_error = 0;

    if (session_create(
            c,
            user.id,
            user.username,
            &session_error
        ) != 0) {

        if (session_error == SESS_E_DUPLICATE) {
            reply_err(
                c, req, 409,
                "already_logged_in"
            );
        }
        else if (session_error == SESS_E_ALREADY) {
            reply_err(
                c, req, 409,
                "session_exists"
            );
        }
        else {
            reply_err(
                c, req, 500,
                "internal_error"
            );
        }

        return;
    }

    wr_t w = reply_begin(c, req, 200);

    wr_kv(
        &w,
        "user_id",
        "%lld",
        (long long)c->user_id
    );

    wr_kv(
        &w,
        F_USERNAME,
        "%s",
        c->username
    );

    wr_kv(
        &w,
        F_TOKEN,
        "%s",
        c->token
    );

    wr_kv(
        &w,
        F_SERVER_TIME,
        "%lld",
        (long long)time(NULL)
    );

    reply_end(c, &w);
}

/* =============================================
 * LOGOUT
 * ============================================= */

static void cmd_logout(
    client_t *c,
    const msg_view_t *req
)
{
    session_end(c, END_LOGOUT);

    reply_ok(c, req);
}

/* =============================================
 * CHANGE PASSWORD
 * ============================================= */

static void cmd_change_pass(
    client_t *c,
    const msg_view_t *req
)
{
    const char *old_password =
        msg_view_get(req, F_OLD_PASSWORD);

    const char *new_password =
        msg_view_get(req, F_NEW_PASSWORD);

    if (old_password == NULL ||
        new_password == NULL) {

        reply_err(c, req, 400, "missing_fields");

        return;
    }

    int result = account_change_password(
        c->user_id,
        old_password,
        new_password
    );

    if (result != ACCOUNT_OK) {
        reply_err(
            c,
            req,
            result,
            account_error_message(result)
        );

        return;
    }

    reply_ok(c, req);
}


/* =============================================
 * ROOM COMMAND HANDLERS
 * ============================================= */

#define MODULE_ROOM_LIST_LIMIT 16

static const char *room_error_message(int result)
{
    switch (result) {
        case ROOM_BAD_REQUEST:
            return "invalid_fields";

        case ROOM_UNAUTHORIZED:
            return "login_required";

        case ROOM_FORBIDDEN:
            return "room_access_denied";

        case ROOM_NOT_FOUND:
            return "room_or_member_not_found";

        case ROOM_CONFLICT:
            return "room_conflict";

        default:
            return "internal_error";
    }
}

/* Read a room identifier from a request. */
static int read_room_id(
    const msg_view_t *req,
    int64_t *room_id
)
{
    if (msg_view_get_i64(req, F_ROOM_ID, room_id) < 0)
        return 0;

    return *room_id > 0;
}

/* Broadcast room membership changes. */
static void broadcast_room_member(
    const char *event_name,
    int64_t room_id,
    int64_t user_id,
    const char *username
)
{
    buf_t ev;

    buf_init(&ev, 0);

    wr_t w = wr_evt(&ev, event_name);

    Room room;
    if (room_get_info(room_id, &room) == ROOM_OK && room.owner_id == user_id)
        write_room_deadline(&w, &room);

    wr_kv(
        &w, F_ROOM_ID, "%lld",
        (long long)room_id
    );

    wr_kv(
        &w, "user_id", "%lld",
        (long long)user_id
    );

    wr_kv(
        &w, F_USERNAME, "%s",
        username
    );

    if (wr_end(&w) == 0)
        evt_send_room(room_id, &ev, 0);

    buf_free(&ev);
}

/* =============================================
 * ROOM_CREATE
 * ============================================= */

static void cmd_room_create(
    client_t *c,
    const msg_view_t *req
)
{
    if (c->room_id != 0) {
        reply_err(c, req, 409, "already_in_room");
        return;
    }

    const char *name =
        msg_view_get(req, F_NAME);

    const char *description =
        msg_view_get(req, "description");

    const char *password =
        msg_view_get(req, F_PASSWORD);

    if (name == NULL) {
        reply_err(c, req, 400, "missing_name");
        return;
    }

    if (description == NULL)
        description = "";

    int64_t room_id = 0;

    int result = room_create(
        c->user_id,
        name,
        description,
        password,
        &room_id
    );

    if (result != ROOM_OK) {
        reply_err(
            c, req, result,
            room_error_message(result)
        );

        return;
    }

    client_set_room(c, room_id);
    wr_t w = reply_begin(c, req, 200);
    wr_kv(&w, "owner_id", "%lld", (long long)c->user_id);

    wr_kv(
        &w, F_ROOM_ID, "%lld",
        (long long)room_id
    );

    reply_end(c, &w);
}

/* =============================================
 * ROOM_LIST
 * ============================================= */

static void cmd_room_list(
    client_t *c,
    const msg_view_t *req
)
{
    Room rooms[MODULE_ROOM_LIST_LIMIT];

    int count = 0;

    int result = room_list(
        rooms,
        MODULE_ROOM_LIST_LIMIT,
        &count
    );

    if (result != ROOM_OK) {
        reply_err(
            c, req, result,
            room_error_message(result)
        );

        return;
    }

    wr_t w = reply_begin(c, req, 200);

    wr_kv(&w, F_COUNT, "%d", count);

    for (int i = 0; i < count; i++) {

        char key[64];

        snprintf(
            key, sizeof(key),
            "room_%d_id", i
        );

        wr_kv(
            &w, key, "%lld",
            (long long)rooms[i].id
        );

        snprintf(
            key, sizeof(key),
            "room_%d_name", i
        );

        wr_kv(&w, key, "%s", rooms[i].name);

        snprintf(
            key, sizeof(key),
            "room_%d_owner_id", i
        );

        wr_kv(
            &w, key, "%lld",
            (long long)rooms[i].owner_id
        );

        snprintf(
            key, sizeof(key),
            "room_%d_is_private", i
        );

        wr_kv(
            &w, key, "%d",
            rooms[i].is_private
        );

        snprintf(
            key, sizeof(key),
            "room_%d_member_count", i
        );

        wr_kv(
            &w, key, "%d",
            rooms[i].member_count
        );

        snprintf(
            key, sizeof(key),
            "room_%d_owner_username", i
        );
        write_owner_username(&w, key, rooms[i].owner_id);
    }

    reply_end(c, &w);
}

/* =============================================
 * ROOM_INFO
 * ============================================= */

static void cmd_room_info(
    client_t *c,
    const msg_view_t *req
)
{
    int64_t room_id;

    if (!read_room_id(req, &room_id)) {
        reply_err(c, req, 400, "invalid_room_id");
        return;
    }

    Room room;

    int result = room_get_info(
        room_id,
        &room
    );

    if (result != ROOM_OK) {
        reply_err(
            c, req, result,
            room_error_message(result)
        );

        return;
    }

    wr_t w = reply_begin(c, req, 200);

    wr_kv(
        &w, F_ROOM_ID, "%lld",
        (long long)room.id
    );

    write_room_deadline(&w, &room);
    wr_kv(&w, F_NAME, "%s", room.name);

    wr_kv(
        &w, "description", "%s",
        room.description
    );

    wr_kv(
        &w, "owner_id", "%lld",
        (long long)room.owner_id
    );

    wr_kv(
        &w, "is_private", "%d",
        room.is_private
    );

    wr_kv(
        &w, "is_open", "%d",
        room.is_open
    );

    wr_kv(
        &w, "member_count", "%d",
        room.member_count
    );

    wr_kv(
        &w, "created_at", "%lld",
        (long long)room.created_at
    );

    write_owner_username(&w, "owner_username", room.owner_id);
    write_room_members(&w, c, room.id);

    reply_end(c, &w);
}

/* =============================================
 * ROOM_JOIN
 * ============================================= */

static void cmd_room_join(
    client_t *c,
    const msg_view_t *req
)
{
    int64_t room_id;

    if (!read_room_id(req, &room_id)) {
        reply_err(c, req, 400, "invalid_room_id");
        return;
    }

    if (c->room_id != 0) {
        reply_err(c, req, 409, "already_in_room");
        return;
    }

    const char *password =
        msg_view_get(req, F_PASSWORD);

    int result = room_join(
        c->user_id,
        room_id,
        password
    );

    if (result != ROOM_OK) {
        reply_err(
            c, req, result,
            room_error_message(result)
        );

        return;
    }

    /* Synchronize the core session. */
    client_set_room(c, room_id);

    wr_t w = reply_begin(c, req, 200);

    Room room;
    if (room_get_info(room_id, &room) == ROOM_OK) {
        wr_kv(&w, "owner_id", "%lld", (long long)room.owner_id);
        write_room_deadline(&w, &room);
    }

    ActiveAuction active;
    if (auction_get_active(room_id, &active) == AUCTION_OK) {
        wr_kv(&w, F_ITEM_ID, "%lld", (long long)active.item_id);
        wr_kv(&w, F_AMOUNT, "%lld", (long long)active.current_price);
        wr_kv(&w, F_ENDS_AT, "%lld", (long long)active.ends_at);
        wr_kv(&w, F_SERVER_TIME, "%lld", (long long)time(NULL));
        write_active_highest_bidder(&w, &active);
    }

    wr_kv(
        &w, F_ROOM_ID, "%lld",
        (long long)room_id
    );

    reply_end(c, &w);

    broadcast_room_member(
        EVT_USER_JOINED,
        room_id,
        c->user_id,
        c->username
    );
}

/* =============================================
 * ROOM_LEAVE
 * ============================================= */

static void cmd_room_leave(
    client_t *c,
    const msg_view_t *req
)
{
    int64_t room_id = c->room_id;

    if (room_id <= 0) {
        reply_err(c, req, 409, "not_in_room");
        return;
    }

    int result = room_leave(c->user_id);

    if (result != ROOM_OK) {
        reply_err(
            c, req, result,
            room_error_message(result)
        );

        return;
    }

    /* Clear the room in the core session. */
    client_set_room(c, 0);

    wr_t w = reply_begin(c, req, 200);
    Room room;
    if (room_get_info(room_id, &room) == ROOM_OK && room.owner_id == c->user_id)
        write_room_deadline(&w, &room);
    reply_end(c, &w);

    broadcast_room_member(
        EVT_USER_LEFT,
        room_id,
        c->user_id,
        c->username
    );
}

/* =============================================
 * ROOM_KICK
 * ============================================= */

static void cmd_room_kick(
    client_t *c,
    const msg_view_t *req
)
{
    int64_t target_user_id;

    if (msg_view_get_i64(
            req,
            "target_user_id",
            &target_user_id
        ) < 0 || target_user_id <= 0) {

        reply_err(
            c, req, 400,
            "invalid_target_user_id"
        );

        return;
    }

    int64_t room_id = c->room_id;

    if (room_id <= 0) {
        reply_err(c, req, 409, "not_in_room");
        return;
    }

    int result = room_kick(
        c->user_id,
        room_id,
        target_user_id
    );

    if (result != ROOM_OK) {
        reply_err(
            c, req, result,
            room_error_message(result)
        );

        return;
    }

    client_t *target =
        client_by_user(target_user_id);

    char username[MAX_USERNAME + 1] = "";

    if (target != NULL) {

        snprintf(
            username,
            sizeof(username),
            "%s",
            target->username
        );

        client_set_room(target, 0);

        buf_t ev;

        buf_init(&ev, 0);

        wr_t w = wr_evt(&ev, EVT_KICKED);

        wr_kv(
            &w, F_ROOM_ID, "%lld",
            (long long)room_id
        );

        if (wr_end(&w) == 0)
            evt_send(target, &ev);

        buf_free(&ev);
    }

    reply_ok(c, req);

    broadcast_room_member(
        EVT_USER_LEFT,
        room_id,
        target_user_id,
        username
    );
}


/* =============================================
 * ITEM COMMAND HANDLERS
 * ============================================= */

#define MODULE_ITEM_LIST_LIMIT 4

static const char *item_error_message(int result)
{
    switch (result) {
        case ITEM_BAD_REQUEST:
            return "invalid_item_fields";

        case ITEM_UNAUTHORIZED:
            return "login_required";

        case ITEM_FORBIDDEN:
            return "item_access_denied";

        case ITEM_NOT_FOUND:
            return "item_or_room_not_found";

        case ITEM_CONFLICT:
            return "item_conflict";

        default:
            return "internal_error";
    }
}

/* Broadcast an auction queue update. */
static void broadcast_queue_updated(
    int64_t room_id,
    int64_t item_id,
    const char *action
)
{
    buf_t ev;

    buf_init(&ev, 0);

    wr_t w = wr_evt(&ev, EVT_QUEUE_UPDATED);

    wr_kv(
        &w, F_ROOM_ID, "%lld",
        (long long)room_id
    );

    wr_kv(
        &w, F_ITEM_ID, "%lld",
        (long long)item_id
    );

    wr_kv(&w, "action", "%s", action);

    if (wr_end(&w) == 0)
        evt_send_room(room_id, &ev, 0);

    buf_free(&ev);
}

/* =============================================
 * ITEM_CREATE
 * ============================================= */

static void cmd_item_create(
    client_t *c,
    const msg_view_t *req
)
{
    const char *name =
        msg_view_get(req, F_NAME);

    const char *description =
        msg_view_get(req, "description");

    int64_t start_price;
    int64_t buy_now_price;
    int64_t duration_sec;
    int64_t scheduled_start;

    if (name == NULL ||

        msg_view_get_i64(
            req, F_START_PRICE,
            &start_price
        ) < 0 ||

        msg_view_get_i64(
            req, "buy_now_price",
            &buy_now_price
        ) < 0 ||

        msg_view_get_i64(
            req, "duration_sec",
            &duration_sec
        ) < 0 ||

        msg_view_get_i64(
            req, "scheduled_start",
            &scheduled_start
        ) < 0) {

        reply_err(
            c, req, 400,
            "missing_or_invalid_fields"
        );

        return;
    }

    if (duration_sec <= 0 ||
        duration_sec > INT_MAX) {

        reply_err(
            c, req, 400,
            "invalid_duration"
        );

        return;
    }

    if (description == NULL)
        description = "";

    int64_t room_id = c->room_id;
    int64_t item_id = 0;

    int result = item_create(
        c->user_id,
        room_id,
        name,
        description,
        start_price,
        buy_now_price,
        (int)duration_sec,
        scheduled_start,
        &item_id
    );

    if (result != ITEM_OK) {
        reply_err(
            c, req, result,
            item_error_message(result)
        );

        return;
    }

    wr_t w = reply_begin(c, req, 200);

    wr_kv(
        &w, F_ITEM_ID, "%lld",
        (long long)item_id
    );

    wr_kv(
        &w, F_ROOM_ID, "%lld",
        (long long)room_id
    );

    wr_kv(&w, "status", "%s", "PENDING");

    reply_end(c, &w);

    broadcast_queue_updated(
        room_id,
        item_id,
        "CREATED"
    );
}

/* =============================================
 * ITEM_DELETE
 * ============================================= */

static void cmd_item_delete(
    client_t *c,
    const msg_view_t *req
)
{
    int64_t item_id;

    if (msg_view_get_i64(
            req, F_ITEM_ID,
            &item_id
        ) < 0 || item_id <= 0) {

        reply_err(
            c, req, 400,
            "invalid_item_id"
        );

        return;
    }

    Item item;

    int result = item_get_info(
        item_id,
        &item
    );

    if (result != ITEM_OK) {
        reply_err(
            c, req, result,
            item_error_message(result)
        );

        return;
    }

    result = item_delete(
        c->user_id,
        item_id
    );

    if (result != ITEM_OK) {
        reply_err(
            c, req, result,
            item_error_message(result)
        );

        return;
    }

    reply_ok(c, req);

    broadcast_queue_updated(
        item.room_id,
        item_id,
        "DELETED"
    );
}

/* =============================================
 * ITEM RESPONSE SERIALIZATION
 * ============================================= */

static void write_item_summary(
    wr_t *w,
    const Item *item,
    int index
)
{
    char key[64];

    snprintf(
        key, sizeof(key),
        "item_%d_id", index
    );

    wr_kv(
        w, key, "%lld",
        (long long)item->id
    );

    snprintf(
        key, sizeof(key),
        "item_%d_room_id", index
    );

    wr_kv(
        w, key, "%lld",
        (long long)item->room_id
    );

    snprintf(
        key, sizeof(key),
        "item_%d_seller_id", index
    );

    wr_kv(
        w, key, "%lld",
        (long long)item->seller_id
    );

    snprintf(
        key, sizeof(key),
        "item_%d_name", index
    );

    wr_kv(w, key, "%s", item->name);

    snprintf(
        key, sizeof(key),
        "item_%d_description", index
    );

    wr_kv(w, key, "%s", item->description);

    snprintf(
        key, sizeof(key),
        "item_%d_start_price", index
    );

    wr_kv(
        w, key, "%lld",
        (long long)item->start_price
    );

    snprintf(
        key, sizeof(key),
        "item_%d_current_price", index
    );

    wr_kv(
        w, key, "%lld",
        (long long)item->current_price
    );

    snprintf(
        key, sizeof(key),
        "item_%d_buy_now_price", index
    );

    wr_kv(
        w, key, "%lld",
        (long long)item->buy_now_price
    );

    snprintf(
        key, sizeof(key),
        "item_%d_duration_sec", index
    );

    wr_kv(
        w, key, "%d",
        item->duration_sec
    );

    snprintf(
        key, sizeof(key),
        "item_%d_scheduled_start", index
    );

    wr_kv(
        w, key, "%lld",
        (long long)item->scheduled_start
    );

    snprintf(
        key, sizeof(key),
        "item_%d_status", index
    );

    wr_kv(
        w, key, "%s",
        item_status_to_string(item->status)
    );

    ActiveAuction active;
    if (item->status == ITEM_ACTIVE &&
        auction_get_active(item->room_id, &active) == AUCTION_OK &&
        active.item_id == item->id) {
        snprintf(key, sizeof(key), "item_%d_ends_at", index);
        wr_kv(w, key, "%lld", (long long)active.ends_at);
    }

    write_item_highest_bidder(w, index, item);
}

/* =============================================
 * ITEM_LIST
 * ============================================= */

static void cmd_item_list(
    client_t *c,
    const msg_view_t *req
)
{
    int64_t room_id = c->room_id;

    if (msg_view_get(req, F_ROOM_ID) != NULL) {

        if (!read_room_id(req, &room_id)) {
            reply_err(
                c, req, 400,
                "invalid_room_id"
            );

            return;
        }
    }

    if (room_id <= 0) {
        reply_err(
            c, req, 400,
            "missing_room_id"
        );

        return;
    }

    Room room;

    int room_result = room_get_info(room_id, &room);

    if (room_result == ROOM_NOT_FOUND) {
        reply_err(
            c, req, 404,
            "item_or_room_not_found"
        );

        return;
    }

    if (room_result != ROOM_OK) {
        reply_err(c, req, 500, "internal_error");
        return;
    }

    if (room.is_private &&
        !room_is_member(c->user_id, room_id)) {

        reply_err(c, req, 403, "item_access_denied");
        return;
    }

    const char *filter =
        msg_view_get(req, "status");

    if (filter == NULL)
        filter = "all";

    Item items[MODULE_ITEM_LIST_LIMIT];

    int count = 0;

    int result = item_list(
        room_id,
        filter,
        items,
        MODULE_ITEM_LIST_LIMIT,
        &count
    );

    if (result != ITEM_OK) {
        reply_err(
            c, req, result,
            item_error_message(result)
        );

        return;
    }

    wr_t w = reply_begin(c, req, 200);

    wr_kv(
        &w, F_ROOM_ID, "%lld",
        (long long)room_id
    );

    wr_kv(&w, F_COUNT, "%d", count);
    wr_kv(&w, F_SERVER_TIME, "%lld", (long long)time(NULL));

    for (int i = 0; i < count; i++) {
        write_item_summary(
            &w,
            &items[i],
            i
        );
    }

    reply_end(c, &w);
}

/* =============================================
 * ITEM_SEARCH
 * ============================================= */

static void cmd_item_search(
    client_t *c,
    const msg_view_t *req
)
{
    const char *keyword =
        msg_view_get(req, "q");

    const char *status =
        msg_view_get(req, "status");

    int64_t from_time = 0;
    int64_t to_time = 0;

    if (msg_view_get(req, F_FROM) != NULL &&

        msg_view_get_i64(
            req, F_FROM,
            &from_time
        ) < 0) {

        reply_err(
            c, req, 400,
            "invalid_from_time"
        );

        return;
    }

    if (msg_view_get(req, F_TO) != NULL &&

        msg_view_get_i64(
            req, F_TO,
            &to_time
        ) < 0) {

        reply_err(
            c, req, 400,
            "invalid_to_time"
        );

        return;
    }

    if (keyword == NULL)
        keyword = "";

    if (status == NULL)
        status = "all";

    Item items[MODULE_ITEM_LIST_LIMIT];

    int count = 0;

    int result = item_search(
        c->room_id,
        keyword,
        from_time,
        to_time,
        status,
        items,
        MODULE_ITEM_LIST_LIMIT,
        &count
    );

    if (result != ITEM_OK) {
        reply_err(
            c, req, result,
            item_error_message(result)
        );

        return;
    }

    wr_t w = reply_begin(c, req, 200);

    wr_kv(&w, F_COUNT, "%d", count);

    for (int i = 0; i < count; i++) {
        write_item_summary(
            &w,
            &items[i],
            i
        );
    }

    reply_end(c, &w);
}


/* =============================================
 * AUCTION ERROR MESSAGE
 * ============================================= */

static const char *auction_error_message(int result)
{
    switch (result) {
        case AUCTION_BAD_REQUEST:
            return "invalid_auction_request";

        case AUCTION_UNAUTHORIZED:
            return "login_required";

        case AUCTION_FORBIDDEN:
            return "auction_access_denied";

        case AUCTION_NOT_FOUND:
            return "auction_not_found";

        case AUCTION_CONFLICT:
            return "auction_conflict";

        default:
            return "auction_internal_error";
    }
}

/* =============================================
 * BID
 * ============================================= */

static void cmd_bid(
    client_t *c,
    const msg_view_t *req
)
{
    int64_t item_id;
    int64_t amount;

    if (
        msg_view_get_i64(req, F_ITEM_ID, &item_id) < 0 ||
        msg_view_get_i64(req, F_AMOUNT, &amount) < 0 ||
        item_id <= 0 ||
        amount <= 0
    ) {
        reply_err(
            c, req, 400,
            "missing_or_invalid_fields"
        );

        return;
    }

    ActiveAuction active;

    if (
        auction_get_active(c->room_id, &active)
            != AUCTION_OK ||
        active.item_id != item_id
    ) {
        reply_err(
            c, req, 409,
            "item_not_active_in_room"
        );

        return;
    }

    int result = auction_bid(
        c->user_id,
        item_id,
        amount,
        (int64_t)time(NULL)
    );

    if (result != AUCTION_OK) {
        reply_err(
            c,
            req,
            result,
            auction_error_message(result)
        );

        return;
    }

    reply_ok(c, req);
}

/* =============================================
 * BUY_NOW
 * ============================================= */

static void cmd_buy_now(
    client_t *c,
    const msg_view_t *req
)
{
    int64_t item_id;

    if (
        msg_view_get_i64(req, F_ITEM_ID, &item_id) < 0 ||
        item_id <= 0
    ) {
        reply_err(
            c, req, 400,
            "invalid_item_id"
        );

        return;
    }

    ActiveAuction active;

    if (
        auction_get_active(c->room_id, &active)
            != AUCTION_OK ||
        active.item_id != item_id
    ) {
        reply_err(
            c, req, 409,
            "item_not_active_in_room"
        );

        return;
    }

    int result = auction_buy_now(
        c->user_id,
        item_id,
        (int64_t)time(NULL)
    );

    if (result != AUCTION_OK) {
        reply_err(
            c,
            req,
            result,
            auction_error_message(result)
        );

        return;
    }

    reply_ok(c, req);
}

/* ==================================================
 * HISTORY
 * ================================================== */

static void cmd_history(
    client_t *c,
    const msg_view_t *req
)
{
    const char *filter = msg_view_get(req, "filter");

    if (filter == NULL)
        filter = "all";

    HistoryEntry entries[20];
    int count = 0;

    int result = history_list(
        c->user_id,
        filter,
        entries,
        20,
        &count
    );

    if (result != HISTORY_OK) {
        reply_err(
            c,
            req,
            result,
            "history_list_failed"
        );

        return;
    }

    wr_t w = reply_begin(c, req, 200);

    wr_kv(&w, F_COUNT, "%d", count);

    for (int i = 0; i < count; i++) {
        char key[64];
        const Item *item = &entries[i].item;
        snprintf(key, sizeof(key), "history_%d_item_id", i);
        wr_kv(&w, key, "%lld", (long long)item->id);
        snprintf(key, sizeof(key), "history_%d_name", i);
        wr_kv(&w, key, "%s", item->name);
        snprintf(key, sizeof(key), "history_%d_status", i);
        wr_kv(&w, key, "%s", item_status_to_string(item->status));
        snprintf(key, sizeof(key), "history_%d_final_price", i);
        wr_kv(&w, key, "%lld", (long long)item->final_price);

        snprintf(
            key, sizeof(key),
            "history_%d_is_seller", i
        );

        wr_kv(&w, key, "%d", entries[i].is_seller);

        snprintf(
            key, sizeof(key),
            "history_%d_is_winner", i
        );

        wr_kv(&w, key, "%d", entries[i].is_winner);

        snprintf(
            key, sizeof(key),
            "history_%d_has_bid", i
        );

        wr_kv(&w, key, "%d", entries[i].has_bid);

        snprintf(
            key, sizeof(key),
            "history_%d_bid_count", i
        );

        wr_kv(
            &w, key, "%lld",
            (long long)entries[i].bid_count
        );

        snprintf(
            key, sizeof(key),
            "history_%d_highest_bid", i
        );

        wr_kv(
            &w, key, "%lld",
            (long long)entries[i].highest_bid
        );
    }

    reply_end(c, &w);
}

/* ==================================================
 * STATS
 * ================================================== */

static void cmd_stats(
    client_t *c,
    const msg_view_t *req
)
{
    UserStats stats = {0};

    int result = history_get_stats(
        c->user_id,
        &stats
    );

    if (result != HISTORY_OK) {
        reply_err(
            c,
            req,
            result,
            "history_stats_failed"
        );

        return;
    }

    wr_t w = reply_begin(c, req, 200);

    wr_kv(
        &w, "rooms_joined", "%lld",
        (long long)stats.rooms_joined
    );

    wr_kv(
        &w, "bids_placed", "%lld",
        (long long)stats.bids_placed
    );

    wr_kv(
        &w, "items_won", "%lld",
        (long long)stats.items_won
    );

    wr_kv(
        &w, "total_spent", "%lld",
        (long long)stats.total_spent
    );

    wr_kv(
        &w, "items_sold", "%lld",
        (long long)stats.items_sold
    );

    wr_kv(
        &w, "total_earned", "%lld",
        (long long)stats.total_earned
    );

    reply_end(c, &w);
}





/* =============================================
 * 6. COMMAND REGISTRATION
 * ============================================= */


void modules_register(void)
{
    /* Account commands. */

    dispatch_register(
        CMD_REGISTER, 0, cmd_register
    );

    dispatch_register(
        CMD_LOGIN, 0, cmd_login
    );

    dispatch_register(
        CMD_LOGOUT,
        CMD_NEEDS_LOGIN,
        cmd_logout
    );

    dispatch_register(
        CMD_CHANGE_PASS,
        CMD_NEEDS_LOGIN,
        cmd_change_pass
    );

    /* Room commands. */

    dispatch_register(
        CMD_ROOM_CREATE,
        CMD_NEEDS_LOGIN,
        cmd_room_create
    );

    dispatch_register(
        CMD_ROOM_LIST,
        CMD_NEEDS_LOGIN,
        cmd_room_list
    );

    dispatch_register(
        CMD_ROOM_INFO,
        CMD_NEEDS_LOGIN,
        cmd_room_info
    );

    dispatch_register(
        CMD_ROOM_JOIN,
        CMD_NEEDS_LOGIN,
        cmd_room_join
    );

    dispatch_register(
        CMD_ROOM_LEAVE,
        CMD_NEEDS_LOGIN | CMD_NEEDS_ROOM,
        cmd_room_leave
    );

    dispatch_register(
        CMD_ROOM_KICK,
        CMD_NEEDS_LOGIN | CMD_NEEDS_ROOM,
        cmd_room_kick
    );



    /* Item commands. */

    dispatch_register(
        CMD_ITEM_CREATE,
        CMD_NEEDS_LOGIN | CMD_NEEDS_ROOM,
        cmd_item_create
    );

    dispatch_register(
        CMD_ITEM_DELETE,
        CMD_NEEDS_LOGIN,
        cmd_item_delete
    );

    dispatch_register(
        CMD_ITEM_LIST,
        CMD_NEEDS_LOGIN,
        cmd_item_list
    );

        dispatch_register(
        CMD_ITEM_SEARCH,
        CMD_NEEDS_LOGIN,
        cmd_item_search
    );

    /* Auction commands. */

    dispatch_register(
        CMD_BID,
        CMD_NEEDS_LOGIN | CMD_NEEDS_ROOM,
        cmd_bid
    );

    dispatch_register(
        CMD_BUY_NOW,
        CMD_NEEDS_LOGIN | CMD_NEEDS_ROOM,
        cmd_buy_now
    );

        /* History commands. */

    dispatch_register(
        CMD_HISTORY,
        CMD_NEEDS_LOGIN,
        cmd_history
    );

    dispatch_register(
        CMD_STATS,
        CMD_NEEDS_LOGIN,
        cmd_stats
    );
}
