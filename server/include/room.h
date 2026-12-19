#ifndef ROOM_H
#define ROOM_H

#include <stdint.h>

#define ROOM_NAME_MAX 100
#define ROOM_DESCRIPTION_MAX 1024
#define ROOM_PASSWORD_MAX 128

typedef enum {
    ROOM_OK = 200,
    ROOM_BAD_REQUEST = 400,
    ROOM_UNAUTHORIZED = 401,
    ROOM_FORBIDDEN = 403,
    ROOM_NOT_FOUND = 404,
    ROOM_CONFLICT = 409,
    ROOM_ERROR = 500
} RoomResult;

typedef struct {
    int64_t id;
    int64_t owner_id;

    char name[ROOM_NAME_MAX + 1];
    char description[ROOM_DESCRIPTION_MAX + 1];

    int is_private;
    int is_open;
    int member_count;

    int64_t created_at;
    int64_t closes_at_ms;   /* 0 while the owner is present */
} Room;

/* Create a room and join its owner in a single transaction. */
int room_create(
    int64_t owner_id,
    const char *name,
    const char *description,
    const char *password,
    int64_t *room_id
);

/* Check the deadline even between timer ticks. */
int room_is_open(int64_t room_id);

/* Close the next due room atomically. Zero id means none are due. */
int room_close_due(int64_t now_ms, int64_t *room_id, int64_t *deadline_ms);

/* Retrieve room information. */
int room_get_info(
    int64_t room_id,
    Room *room
);

/* Retrieve a list of rooms. */
int room_list(
    Room *rooms,
    int capacity,
    int *count
);

/* Join an auction room. */
int room_join(
    int64_t user_id,
    int64_t room_id,
    const char *password
);

/* Leave the current room. */
int room_leave(
    int64_t user_id
);

/* Remove a member from a room. */
int room_kick(
    int64_t owner_id,
    int64_t room_id,
    int64_t target_user_id
);

/* Check room membership. */
int room_is_member(
    int64_t user_id,
    int64_t room_id
);

/* Count current room members. */
int room_get_member_count(
    int64_t room_id,
    int *count
);

/* Retrieve the user's current room.
 * room_id = 0 means no current room.
 */
int room_get_user_room(
    int64_t user_id,
    int64_t *room_id
);

#endif