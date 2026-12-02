#include <stdio.h>
#include <stdint.h>
#include <assert.h>
#include <time.h>

#include "db.h"
#include "account.h"
#include "room.h"
#include "item.h"
#include "auction.h"

static int started_events = 0;
static int bid_events = 0;
static int warning_events = 0;
static int sold_events = 0;
static int unsold_events = 0;

/* Record auction events. */
static void on_auction_event(
    const AuctionEvent *event
)
{
    assert(event != NULL);

    switch (event->type) {
        case AUCTION_EVENT_ITEM_STARTED:
            started_events++;
            break;

        case AUCTION_EVENT_NEW_BID:
            bid_events++;
            break;

        case AUCTION_EVENT_TIME_WARNING:
            warning_events++;
            break;

        case AUCTION_EVENT_ITEM_SOLD:
            sold_events++;
            break;

        case AUCTION_EVENT_ITEM_UNSOLD:
            unsold_events++;
            break;

        default:
            break;
    }
}

int main(void)
{
    int64_t seller_id = 0;
    int64_t bidder_id = 0;
    int64_t outsider_id = 0;
    int64_t room_id = 0;
    int64_t item_id = 0;
    int64_t second_item_id = 0;

    int64_t now = (int64_t)time(NULL);

    ActiveAuction active;

    /* Initialize test database. */
    assert(db_open(":memory:") == 0);

    assert(
        db_init_schema("server/sql/schema.sql") == 0
    );

    /* Initialize auction engine. */
    assert(auction_init() == AUCTION_OK);

    auction_set_event_callback(on_auction_event);

    printf("[PASS] 01 Initialize auction engine\n");

    /* No auction deadline initially. */
    assert(auction_next_deadline() == -1);

    printf("[PASS] 02 No initial deadline\n");

    /* Create test accounts. */
    assert(account_register(
        "seller_test",
        "Password123",
        &seller_id
    ) == ACCOUNT_OK);

    assert(account_register(
        "bidder_test",
        "Password123",
        &bidder_id
    ) == ACCOUNT_OK);

    assert(account_register(
        "outsider_test",
        "Password123",
        &outsider_id
    ) == ACCOUNT_OK);

    /* Create auction room. */
    assert(room_create(
        seller_id,
        "Auction Test Room",
        "Room for auction unit tests",
        NULL,
        &room_id
    ) == ROOM_OK);

    if (!room_is_member(seller_id, room_id)) {
        assert(room_join(
            seller_id,
            room_id,
            NULL
        ) == ROOM_OK);
    }

    assert(room_join(
        bidder_id,
        room_id,
        NULL
    ) == ROOM_OK);

    printf("[PASS] Create test accounts and room\n");

    /* Create first auction item. */
    assert(item_create(
        seller_id,
        room_id,
        "Test Laptop",
        "Laptop for auction testing",
        100000,
        500000,
        120,
        now + 10,
        &item_id
    ) == ITEM_OK);

    /* Scheduled item deadline. */
    assert(auction_next_deadline() == now + 10);

    printf("[PASS] 03 Scheduled item deadline\n");

    /* Item cannot start before scheduled time. */
    auction_tick(now);

    assert(
        auction_get_active(room_id, &active)
        == AUCTION_NOT_FOUND
    );

    printf("[PASS] 04 Reject early auction start\n");

    /* Start auction at scheduled time. */
    auction_tick(now + 10);

    assert(
        auction_get_active(room_id, &active)
        == AUCTION_OK
    );

    assert(active.item_id == item_id);

    printf("[PASS] 05 Start scheduled auction\n");

    assert(active.current_price == 100000);

    printf("[PASS] 06 Initial auction price\n");

    assert(active.ends_at == now + 130);

    printf("[PASS] 07 Initial auction duration\n");

    assert(started_events == 1);

    printf("[PASS] 08 ITEM_STARTED event\n");

    /* Reject seller bidding. */
    assert(auction_bid(
        seller_id,
        item_id,
        110000,
        now + 20
    ) == AUCTION_FORBIDDEN);

    printf("[PASS] 09 Reject seller bidding\n");

    /* Reject outsider bidding. */
    assert(auction_bid(
        outsider_id,
        item_id,
        110000,
        now + 20
    ) == AUCTION_FORBIDDEN);

    printf("[PASS] 10 Reject outsider bidding\n");

    /* Reject insufficient bid increment. */
    assert(auction_bid(
        bidder_id,
        item_id,
        109999,
        now + 20
    ) == AUCTION_CONFLICT);

    printf("[PASS] 11 Reject insufficient bid\n");

    /* Accept valid bid. */
    assert(auction_bid(
        bidder_id,
        item_id,
        110000,
        now + 20
    ) == AUCTION_OK);

    printf("[PASS] 12 Accept valid bid\n");

    assert(
        auction_get_active(room_id, &active)
        == AUCTION_OK
    );

    assert(active.current_price == 110000);

    printf("[PASS] 13 Update current price\n");

    assert(active.highest_bidder_id == bidder_id);

    printf("[PASS] 14 Update highest bidder\n");

    assert(bid_events == 1);

    printf("[PASS] 15 NEW_BID event\n");

    /* Warning deadline: ends_at - 30 seconds. */
    assert(auction_next_deadline() == now + 100);

    printf("[PASS] 16 Warning deadline\n");

    /* Trigger warning. */
    auction_tick(now + 100);

    assert(warning_events == 1);

    printf("[PASS] 17 TIME_WARNING event\n");

    /* Do not repeat warning without extension. */
    auction_tick(now + 101);

    assert(warning_events == 1);

    printf("[PASS] 18 No duplicate warning\n");

    /* Bid during the final 30 seconds. */
    assert(auction_bid(
        bidder_id,
        item_id,
        120000,
        now + 120
    ) == AUCTION_OK);

    assert(
        auction_get_active(room_id, &active)
        == AUCTION_OK
    );

    assert(active.ends_at == now + 150);

    printf("[PASS] 19 Extend auction by 30 seconds from bid\n");

    /* Create second item while first is active. */
    assert(item_create(
        seller_id,
        room_id,
        "Test Phone",
        "Second auction item",
        200000,
        800000,
        120,
        now + 140,
        &second_item_id
    ) == ITEM_OK);

    auction_tick(now + 140);

    assert(
        auction_get_active(room_id, &active)
        == AUCTION_OK
    );

    assert(active.item_id == item_id);

    printf("[PASS] 20 Only one active item per room\n");

    /* Finish first auction. */
    auction_tick(now + 150);

    assert(sold_events == 1);

    printf("[PASS] 21 Finish auction with winner\n");

    /* Verify automatic start of second item. */
    assert(
        auction_get_active(room_id, &active)
        == AUCTION_OK
    );

    assert(active.item_id == second_item_id);

    printf("[PASS] 22 Automatically start next item\n");

    /* Buy second item immediately. */
    assert(auction_buy_now(
        bidder_id,
        second_item_id,
        now + 160
    ) == AUCTION_OK);

    assert(sold_events == 2);

    printf("[PASS] 23 Buy Now\n");

    assert(
        auction_get_active(room_id, &active)
        == AUCTION_NOT_FOUND
    );

    printf("[PASS] 24 Remove completed auction\n");

    /* Create item without bidders. */
    int64_t third_item_id = 0;

    assert(item_create(
        seller_id,
        room_id,
        "Test Camera",
        "Item without bidders",
        100000,
        400000,
        120,
        now + 170,
        &third_item_id
    ) == ITEM_OK);

    auction_tick(now + 170);
    auction_tick(now + 290);

    assert(unsold_events == 1);

    printf("[PASS] 25 Finish auction without bidders\n");

    assert(auction_next_deadline() == -1);

    printf("[PASS] 26 No remaining deadline\n");

    /* Release all resources. */
    auction_cleanup();
    db_close();

    printf("\n");
    printf("================================\n");
    printf("ALL 26 AUCTION TESTS PASSED\n");
    printf("================================\n");

    return 0;
}
