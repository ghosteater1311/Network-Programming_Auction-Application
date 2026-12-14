#include <stdio.h>
#include <assert.h>
#include <stdint.h>

#include "db.h"
#include "account.h"
#include "room.h"

int main(void)
{
    int64_t owner_id = 0;
    int64_t member_id = 0;

    int64_t public_room_id = 0;
    int64_t private_room_id = 0;
    int64_t temp_id = 0;
    int64_t current_room_id = 0;

    Room rooms[100];
    int count = 0;

    printf("=== ROOM MODULE TEST ===\n\n");

    /* Initialize test database. */

    assert(db_open(":memory:") == 0);

    assert(
        db_init_schema("server/sql/schema.sql") == 0
    );

    printf("[PASS] Initialize database\n");

    /* Create test accounts. */

    assert(
        account_register(
            "owner",
            "auction123",
            &owner_id
        ) == ACCOUNT_OK
    );

    assert(
        account_register(
            "member",
            "auction123",
            &member_id
        ) == ACCOUNT_OK
    );

    printf("[PASS] Create test accounts\n\n");

    /* Test 01: Create public room. */

    assert(
        room_create(
            owner_id,
            "Public Auction",
            "Public auction room",
            NULL,
            &public_room_id
        ) == ROOM_OK
    );

    assert(public_room_id > 0);
    assert(room_is_member(owner_id, public_room_id) == 1);
    assert(room_get_member_count(public_room_id, &count) == ROOM_OK && count == 1);
    assert(room_create(owner_id, "Blocked", "", NULL, &temp_id) == ROOM_CONFLICT);
    assert(temp_id == 0);
    assert(room_list(rooms, 100, &count) == ROOM_OK && count == 1);
    assert(room_is_member(owner_id, public_room_id) == 1);
    assert(room_leave(owner_id) == ROOM_OK);

    printf("[PASS] 01 Create public room\n");

    /* Test 02: Create private room. */

    assert(
        room_create(
            owner_id,
            "Private Auction",
            "Private auction room",
            "room1234",
            &private_room_id
        ) == ROOM_OK
    );

    assert(private_room_id > 0);
    assert(room_is_member(owner_id, private_room_id) == 1);
    assert(room_leave(owner_id) == ROOM_OK);

    printf("[PASS] 02 Create private room\n");

    /* Test 03: Reject empty room name. */

    assert(
        room_create(
            owner_id,
            "",
            "Invalid room",
            NULL,
            &temp_id
        ) == ROOM_BAD_REQUEST
    );

    printf("[PASS] 03 Reject empty room name\n");

    /* Test 04: List rooms. */

    assert(
        room_list(
            rooms,
            100,
            &count
        ) == ROOM_OK
    );

    assert(count == 2);

    printf("[PASS] 04 List rooms\n");

    /* Test 05: Join public room. */

    assert(
        room_join(
            member_id,
            public_room_id,
            NULL
        ) == ROOM_OK
    );

    printf("[PASS] 05 Join public room\n");

    /* Test 06: Check membership. */

    assert(
        room_is_member(
            member_id,
            public_room_id
        ) == 1
    );

    printf("[PASS] 06 Check membership\n");

    /* Test 07: Get current room. */

    assert(
        room_get_user_room(
            member_id,
            &current_room_id
        ) == ROOM_OK
    );

    assert(current_room_id == public_room_id);

    printf("[PASS] 07 Get current room\n");

    /* Test 08: Count room members. */

    assert(
        room_get_member_count(
            public_room_id,
            &count
        ) == ROOM_OK
    );

    assert(count == 1);

    printf("[PASS] 08 Count room members\n");

    /* Test 09: Reject joining another room. */

    assert(
        room_join(
            member_id,
            private_room_id,
            "room1234"
        ) == ROOM_CONFLICT
    );

    printf("[PASS] 09 Reject joining two rooms\n");

    /* Test 10: Leave room. */

    assert(
        room_leave(member_id) == ROOM_OK
    );

    printf("[PASS] 10 Leave room\n");

    /* Test 11: Check membership after leaving. */

    assert(
        room_is_member(
            member_id,
            public_room_id
        ) == 0
    );

    printf("[PASS] 11 Check membership after leaving\n");

    /* Test 12: Reject wrong room password. */

    assert(
        room_join(
            member_id,
            private_room_id,
            "wrongpassword"
        ) == ROOM_FORBIDDEN
    );

    printf("[PASS] 12 Reject wrong room password\n");

    /* Test 13: Join private room. */

    assert(
        room_join(
            member_id,
            private_room_id,
            "room1234"
        ) == ROOM_OK
    );

    printf("[PASS] 13 Join private room\n");

    assert(room_leave(member_id) == ROOM_OK);

    /* Test 14: Reject unknown room. */

    assert(
        room_join(
            member_id,
            999999,
            NULL
        ) == ROOM_NOT_FOUND
    );

    printf("[PASS] 14 Reject unknown room\n");

    /* Test 15: Owner joins room. */

    assert(
        room_join(
            owner_id,
            public_room_id,
            NULL
        ) == ROOM_OK
    );

    printf("[PASS] 15 Owner joins room\n");

    /* Test 16: Member joins room. */

    assert(
        room_join(
            member_id,
            public_room_id,
            NULL
        ) == ROOM_OK
    );

    printf("[PASS] 16 Member joins room\n");

    /* Test 17: Non-owner cannot kick. */

    assert(
        room_kick(
            member_id,
            public_room_id,
            owner_id
        ) == ROOM_FORBIDDEN
    );

    printf("[PASS] 17 Reject unauthorized kick\n");

    /* Test 18: Owner kicks member. */

    assert(
        room_kick(
            owner_id,
            public_room_id,
            member_id
        ) == ROOM_OK
    );

    printf("[PASS] 18 Owner kicks member\n");

    /* Test 19: Check kicked membership. */

    assert(
        room_is_member(
            member_id,
            public_room_id
        ) == 0
    );

    printf("[PASS] 19 Check kicked membership\n");

    /* Test 20: Count remaining members. */

    assert(
        room_get_member_count(
            public_room_id,
            &count
        ) == ROOM_OK
    );

    assert(count == 1);

    printf("[PASS] 20 Count remaining members\n");

    /* Clean up. */

    assert(room_leave(owner_id) == ROOM_OK);

    db_close();

    printf("\n============================\n");
    printf("ALL 20 ROOM TESTS PASSED\n");
    printf("============================\n");

    return 0;
}