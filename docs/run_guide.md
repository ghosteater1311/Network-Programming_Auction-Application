# Online Auction System - Run Guide and Demonstration

## Server start
docker --context kiri exec -it auction-workspace bash
make BUILD=build-linux all
demo_dir=$(mktemp -d)
./build-linux/auction_server --port 9000 --db "$demo_dir/auction.db" --login-deadline-ms 180000

## Client 
make BUILD=build-macos client
./build-macos/auction_client 127.0.0.1 9000

## Terminal Seller
REGISTER username=demoseller password=DemoSeller123
LOGIN username=demoseller password=DemoSeller123
ROOM_CREATE name=CheckpointDemo
ROOM_JOIN room_id=1

## Terminal Buyer
REGISTER username=demobuyer password=DemoBuyer123
LOGIN username=demobuyer password=DemoBuyer123
ROOM_JOIN room_id=1

## Terminal Seller
ITEM_CREATE name="Demo Camera" start_price=100000 buy_now_price=500000 duration_sec=60

## Terminal Buyer
BID item_id=1 amount=150000
BID item_id=1 amount=120000
ITEM_LIST room_id=1 status=current

## Watch for EVT ITEM_SOLD naming the buyer as winner.
HISTORY filter=won
ROOM_INFO room_id=1
