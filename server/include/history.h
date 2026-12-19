#ifndef HISTORY_H
#define HISTORY_H

#include <stdint.h>
#include "item.h"

/* History operation result codes. */
typedef enum {
    HISTORY_OK = 200,
    HISTORY_BAD_REQUEST = 400,
    HISTORY_UNAUTHORIZED = 401,
    HISTORY_FORBIDDEN = 403,
    HISTORY_NOT_FOUND = 404,
    HISTORY_ERROR = 500
} HistoryResult;

/* User participation in a completed auction. */
typedef struct {
    Item item;

    int is_seller;
    int is_winner;
    int has_bid;

    int64_t bid_count;
    int64_t highest_bid;
} HistoryEntry;

/* User activity statistics. */
typedef struct {
    int64_t rooms_joined;
    int64_t bids_placed;
    int64_t items_won;
    int64_t total_spent;
    int64_t items_sold;
    int64_t total_earned;
} UserStats;

/* Retrieve completed auction history.
 * filter: all, bid, won, sold
 */
int history_list(
    int64_t user_id,
    const char *filter,
    HistoryEntry *entries,
    int capacity,
    int *count
);

/* Retrieve user activity statistics. */
int history_get_stats(
    int64_t user_id,
    UserStats *stats
);

#endif
