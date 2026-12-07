# Online Auction System - Run Guide and Demonstration

## Server start
docker --context kiri exec -it auction-workspace bash
make BUILD=build-linux all
demo_dir=$(mktemp -d)
./build-linux/auction_server --port 9000 --db "$demo_dir/auction.db"

## Client 