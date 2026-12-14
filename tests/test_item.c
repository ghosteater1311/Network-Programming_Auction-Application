#include <stdio.h>
#include <assert.h>
#include <string.h>
#include <stdint.h>
#include <time.h>

#include "db.h"
#include "account.h"
#include "room.h"
#include "item.h"

int main(void)
{
    int64_t member_id = 0;
    int64_t seller_id = 0;
    int64_t outsider_id = 0;

    int64_t room_id = 0;
    int64_t item_id = 0;
    int64_t temp_id = 0;

    int64_t now = (int64_t)time(NULL);

    Item item;

    printf("=== ITEM MODULE TEST ===\n\n");

    /* Initialize test database. */
    db_open(":memory:");
    assert(db_get() != NULL);

    db_init_schema("server/sql/schema.sql");

    /* Create test accounts. */
    assert(account_register(
        "member_test",
        "Password123",
        &member_id
    ) == ACCOUNT_OK);

    assert(account_register(
        "seller_test",
        "Password123",
        &seller_id
    ) == ACCOUNT_OK);

    assert(account_register(
        "outsider_test",
        "Password123",
        &outsider_id
    ) == ACCOUNT_OK);

    printf("[PASS] Create test accounts\n");

    /* Create a public auction room. */
    assert(room_create(
        seller_id,
        "Electronics Auction",
        "Test auction room",
        NULL,
        &room_id
    ) == ROOM_OK);

    assert(room_join(
        member_id,
        room_id,
        NULL
    ) == ROOM_OK);

    printf("[PASS] Create room and join room\n\n");

    /* Test 01: Create a valid item. */
    assert(item_create(
        seller_id,
        room_id,
        "MacBook Pro",
        "Apple laptop",
        1000000,
        5000000,
        120,
        now + 60,
        &item_id
    ) == ITEM_OK);

    assert(item_id > 0);

    printf("[PASS] 01 Create valid item\n");

    /* Test 02: Retrieve item information. */
    assert(item_get_info(
        item_id,
        &item
    ) == ITEM_OK);

    assert(item.id == item_id);
    assert(item.room_id == room_id);
    assert(item.seller_id == seller_id);

    assert(strcmp(
        item.name,
        "MacBook Pro"
    ) == 0);

    assert(strcmp(
        item.description,
        "Apple laptop"
    ) == 0);

    printf("[PASS] 02 Retrieve item information\n");

    /* Test 03: Default item status. */
    assert(item.status == ITEM_PENDING);

    printf("[PASS] 03 Default status is PENDING\n");

    /* Test 04: Initial current price. */
    assert(item.current_price == item.start_price);
    assert(item.current_price == 1000000);

    printf("[PASS] 04 Initial current price\n");

    /* Test 05: Reject empty item name. */
    assert(item_create(
        seller_id,
        room_id,
        "",
        "Invalid item",
        100000,
        500000,
        120,
        now + 60,
        &temp_id
    ) == ITEM_BAD_REQUEST);

    printf("[PASS] 05 Reject empty item name\n");

    /* Test 06: Reject negative starting price. */
    assert(item_create(
        seller_id,
        room_id,
        "Invalid item",
        "Negative price",
        -100000,
        500000,
        120,
        now + 60,
        &temp_id
    ) == ITEM_BAD_REQUEST);

    printf("[PASS] 06 Reject negative starting price\n");

    /* Test 07: Reject invalid Buy Now price. */
    assert(item_create(
        seller_id,
        room_id,
        "Invalid item",
        "Invalid Buy Now price",
        500000,
        500000,
        120,
        now + 60,
        &temp_id
    ) == ITEM_BAD_REQUEST);

    printf("[PASS] 07 Reject invalid Buy Now price\n");

    /* Test 08: Reject invalid duration. */
    assert(item_create(
        seller_id,
        room_id,
        "Invalid item",
        "Invalid duration",
        100000,
        500000,
        0,
        now + 60,
        &temp_id
    ) == ITEM_BAD_REQUEST);

    printf("[PASS] 08 Reject invalid duration\n");

    /* Test 09: Reject non-room member. */
    assert(item_create(
        outsider_id,
        room_id,
        "Unauthorized item",
        "Created by outsider",
        100000,
        500000,
        120,
        now + 60,
        &temp_id
    ) == ITEM_FORBIDDEN);

    printf("[PASS] 09 Reject non-room member\n");

    /* Test 10: Retrieve unknown item. */
    assert(item_get_info(
        999999,
        &item
    ) == ITEM_NOT_FOUND);

    printf("[PASS] 10 Reject unknown item\n");

    
    /* Additional variables for tests 11-25. */
    int64_t second_item_id = 0;
    int64_t third_item_id = 0;

    Item items[20];
    int count = 0;

    /* Test 11: Create a second item. */
    assert(item_create(
        seller_id,
        room_id,
        "iPhone 15",
        "Apple smartphone",
        500000,
        2000000,
        120,
        now + 120,
        &second_item_id
    ) == ITEM_OK);

    assert(second_item_id > 0);
    assert(second_item_id != item_id);

    printf("[PASS] 11 Create second item\n");

    /* Test 12: List upcoming items. */
    assert(item_list(
        room_id,
        "upcoming",
        items,
        20,
        &count
    ) == ITEM_OK);

    assert(count == 2);

    printf("[PASS] 12 List upcoming items\n");

    /* Test 13: Verify item queue order. */
    assert(items[0].id == item_id);
    assert(items[1].id == second_item_id);

    printf("[PASS] 13 Verify queue order\n");

    /* Test 14: List current items. */
    assert(item_list(
        room_id,
        "current",
        items,
        20,
        &count
    ) == ITEM_OK);

    assert(count == 0);

    printf("[PASS] 14 List current items\n");

    /* Test 15: List past items. */
    assert(item_list(
        room_id,
        "past",
        items,
        20,
        &count
    ) == ITEM_OK);

    assert(count == 0);

    printf("[PASS] 15 List past items\n");

    /* Test 16: Search by item name. */
    assert(item_search(
        room_id,
        "MacBook",
        now,
        now + 300,
        "PENDING",
        items,
        20,
        &count
    ) == ITEM_OK);

    assert(count == 1);
    assert(items[0].id == item_id);

    printf("[PASS] 16 Search by item name\n");

    /* Test 17: Search by description. */
    assert(item_search(
        room_id,
        "smartphone",
        now,
        now + 300,
        "PENDING",
        items,
        20,
        &count
    ) == ITEM_OK);

    assert(count == 1);
    assert(items[0].id == second_item_id);

    printf("[PASS] 17 Search by description\n");

    /* Test 18: Search by scheduled time. */
    assert(item_search(
        room_id,
        "Apple",
        now + 100,
        now + 150,
        "PENDING",
        items,
        20,
        &count
    ) == ITEM_OK);

    assert(count == 1);
    assert(items[0].id == second_item_id);

    printf("[PASS] 18 Search by scheduled time\n");

    /* Test 19: Search without matching items. */
    assert(item_search(
        room_id,
        "UnknownProduct",
        now,
        now + 300,
        "PENDING",
        items,
        20,
        &count
    ) == ITEM_OK);

    assert(count == 0);

    printf("[PASS] 19 Search without results\n");

    /* Test 20: No eligible pending item yet. */
    assert(item_get_next(
        room_id,
        now,
        &item
    ) == ITEM_NOT_FOUND);

    printf("[PASS] 20 No eligible pending item\n");

    /* Test 21: Retrieve next eligible item. */
    assert(item_get_next(
        room_id,
        now + 180,
        &item
    ) == ITEM_OK);

    assert(item.id == item_id);
    assert(item.status == ITEM_PENDING);

    printf("[PASS] 21 Retrieve next eligible item\n");

    /* Test 22: Reject unauthorized deletion. */
    assert(item_delete(
        outsider_id,
        item_id
    ) == ITEM_FORBIDDEN);

    printf("[PASS] 22 Reject unauthorized deletion\n");

    /* Test 23: Seller deletes own item. */
    assert(item_delete(
        seller_id,
        second_item_id
    ) == ITEM_OK);

    printf("[PASS] 23 Seller deletes own item\n");

    /* Test 24: Verify deleted item is excluded. */
    assert(item_list(
        room_id,
        "upcoming",
        items,
        20,
        &count
    ) == ITEM_OK);

    assert(count == 1);
    assert(items[0].id == item_id);

    printf("[PASS] 24 Deleted item excluded from queue\n");

    /* Test 25: Membership alone never grants listing or deletion rights. */
    assert(item_create(member_id, room_id, "Not mine", "", 1, 10, 60,
                       now + 240, &temp_id) == ITEM_FORBIDDEN);
    assert(temp_id == 0);
    assert(item_delete(member_id, item_id) == ITEM_FORBIDDEN);
    assert(item_create(
        seller_id,
        room_id,
        "iPad Air",
        "Apple tablet",
        800000,
        3000000,
        120,
        now + 240,
        &third_item_id
    ) == ITEM_OK);

    assert(item_delete(
        seller_id,
        third_item_id
    ) == ITEM_OK);

    printf("[PASS] 25 Only the owner can list and delete items\n");

    /* Test 26: Private-room items stay hidden from non-members. */
    assert(room_leave(seller_id) == ROOM_OK);
    assert(item_create(seller_id, room_id, "Away", "", 1, 10, 60,
                       now + 240, &temp_id) == ITEM_FORBIDDEN);
    int64_t private_room_id = 0;
    int64_t private_item_id = 0;

    assert(room_create(
        seller_id,
        "Private Auction",
        "Private room for search visibility",
        "secret",
        &private_room_id
    ) == ROOM_OK);

    assert(room_is_member(seller_id, private_room_id) == 1);

    assert(item_create(
        seller_id,
        private_room_id,
        "Secret Item",
        "Hidden from non-members",
        100000,
        400000,
        120,
        now + 300,
        &private_item_id
    ) == ITEM_OK);

    assert(item_search(
        room_id,
        "Secret",
        0,
        0,
        "all",
        items,
        20,
        &count
    ) == ITEM_OK);

    assert(count == 0);

    printf("[PASS] 26 Hide private-room items from non-members\n");

    /* Test 27: Members can search their own private room. */
    assert(item_search(
        private_room_id,
        "Secret",
        0,
        0,
        "all",
        items,
        20,
        &count
    ) == ITEM_OK);

    assert(count == 1);
    assert(items[0].id == private_item_id);

    printf("[PASS] 27 Include private-room items for members\n");

    /* Clean up. */
    db_close();

    printf("\n==============================\n");
    printf("ALL 27 ITEM TESTS PASSED\n");
    printf("==============================\n");

    return 0;
}

