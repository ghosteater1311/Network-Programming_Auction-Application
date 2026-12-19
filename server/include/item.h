
#ifndef ITEM_H
#define ITEM_H

#include <stdint.h>

/* Item validation limits. */
#define ITEM_NAME_MAX 100
#define ITEM_DESCRIPTION_MAX 1024

/* Item operation result codes. */
typedef enum {
    ITEM_OK = 200,
    ITEM_BAD_REQUEST = 400,
    ITEM_UNAUTHORIZED = 401,
    ITEM_FORBIDDEN = 403,
    ITEM_NOT_FOUND = 404,
    ITEM_CONFLICT = 409,
    ITEM_ERROR = 500
} ItemResult;

/* Item lifecycle states. */
typedef enum {
    ITEM_PENDING,
    ITEM_ACTIVE,
    ITEM_SOLD,
    ITEM_UNSOLD,
    ITEM_DELETED
} ItemStatus;

/* Item information. */
typedef struct {
    int64_t id;
    int64_t room_id;
    int64_t seller_id;

    char name[ITEM_NAME_MAX + 1];
    char description[ITEM_DESCRIPTION_MAX + 1];

    int64_t start_price;
    int64_t buy_now_price;
    int64_t current_price;

    int duration_sec;

    int64_t scheduled_start;
    int64_t created_at;

    ItemStatus status;

    int64_t winner_id;
    int64_t started_at;
    int64_t ended_at;
    int64_t final_price;
} Item;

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
);

/* Retrieve item information. */
int item_get_info(
    int64_t item_id,
    Item *item
);

/* Soft-delete a pending item. */
int item_delete(
    int64_t user_id,
    int64_t item_id
);

/* List items in a room. */
int item_list(
    int64_t room_id,
    const char *filter,
    Item *items,
    int capacity,
    int *count
);

/* Search visible items across rooms. */
int item_search(
    int64_t viewer_room_id,
    const char *keyword,
    int64_t from_time,
    int64_t to_time,
    const char *status,
    Item *items,
    int capacity,
    int *count
);

/* Retrieve the next eligible pending item. */
int item_get_next(
    int64_t room_id,
    int64_t now,
    Item *item
);

/* Convert an item status to a string. */
const char *item_status_to_string(
    ItemStatus status
);

#endif
