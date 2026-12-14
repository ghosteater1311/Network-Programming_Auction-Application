
#ifndef AUCTION_H
#define AUCTION_H

#include <stdint.h>
#include "item.h"

/* Auction configuration. */
#define AUCTION_MIN_INCREMENT 10000
#define AUCTION_WARNING_SECONDS 30
#define AUCTION_EXTENSION_SECONDS 30

/* Auction operation result codes. */
typedef enum {
    AUCTION_OK = 200,
    AUCTION_BAD_REQUEST = 400,
    AUCTION_UNAUTHORIZED = 401,
    AUCTION_FORBIDDEN = 403,
    AUCTION_NOT_FOUND = 404,
    AUCTION_CONFLICT = 409,
    AUCTION_ERROR = 500
} AuctionResult;

/* Auction event types. */
typedef enum {
    AUCTION_EVENT_ITEM_STARTED,
    AUCTION_EVENT_NEW_BID,
    AUCTION_EVENT_TIME_WARNING,
    AUCTION_EVENT_ITEM_SOLD,
    AUCTION_EVENT_ITEM_UNSOLD
} AuctionEventType;

/* Active auction information. */
typedef struct {
    int64_t room_id;
    int64_t item_id;
    int64_t seller_id;

    int64_t start_price;
    int64_t current_price;
    int64_t buy_now_price;

    int64_t highest_bidder_id;

    int64_t started_at;
    int64_t ends_at;

    int warning_sent;
} ActiveAuction;

/* Auction event information. */
typedef struct {
    AuctionEventType type;

    int64_t room_id;
    int64_t item_id;
    int64_t user_id;

    int64_t amount;
    int64_t ends_at;
    int64_t server_time;
} AuctionEvent;

/* Event callback for server integration. */
typedef void (*AuctionEventCallback)(
    const AuctionEvent *event
);

/* Initialize the auction engine. */
int auction_init(void);

/* Release auction engine resources. */
void auction_cleanup(void);

/* Reload active auctions from the database after a restart. */
int auction_recover(int64_t now);

/* Register an auction event callback. */
void auction_set_event_callback(
    AuctionEventCallback callback
);

/* Start the next eligible pending item. */
int auction_start_next(
    int64_t room_id,
    int64_t now
);

/* Retrieve the active auction in a room. */
int auction_get_active(
    int64_t room_id,
    ActiveAuction *auction
);

/* Submit a bid for an active item. */
int auction_bid(
    int64_t user_id,
    int64_t item_id,
    int64_t amount,
    int64_t now
);

/* Purchase an active item immediately. */
int auction_buy_now(
    int64_t user_id,
    int64_t item_id,
    int64_t now
);

/* Finish an expired auction. */
int auction_finish(
    int64_t room_id,
    int64_t now
);

/* Remove a closed room from the live auction list after the database commit. */
void auction_room_closed(int64_t room_id, int64_t deadline_ms);

/* Process auction timers and scheduled items. */
void auction_tick(
    int64_t now
);

/* Retrieve the next auction deadline.
 * Return -1 if no deadline exists.
 */
int64_t auction_next_deadline(void);

#endif
