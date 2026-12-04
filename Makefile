# Online Auction System - build file.
#   make            build everything into build/
#   make test       build, then run unit tests and integration tests
#   make SAN=1 test same, with AddressSanitizer + UBSan (build-san/)
#   make unit | make itest   only one of the two
#   make clean
CC      ?= cc
SAN     ?= 0
ifeq ($(SAN),1)
BUILD   := build-san
SANFLAGS := -fsanitize=address,undefined -fno-sanitize-recover=undefined -fno-omit-frame-pointer
else
BUILD   := build
SANFLAGS :=
endif

CFLAGS  ?= -O2 -g
CFLAGS  += -std=c11 -D_GNU_SOURCE -Wall -Wextra -Wshadow -Wconversion -Wno-sign-conversion -Werror \
           -Icommon -Iserver/include $(SANFLAGS)
LDFLAGS += $(SANFLAGS)

COMMON_SRC := $(wildcard common/*.c)
COMMON_OBJ := $(COMMON_SRC:%.c=$(BUILD)/%.o)

SERVER_SRC := $(wildcard server/src/*.c)
SERVER_OBJ := $(SERVER_SRC:%.c=$(BUILD)/%.o)
STUB_OBJ   := $(BUILD)/server/stub/modules_stub.o

UNIT_SRC   := $(wildcard tests/unit/test_*.c)
UNIT_BIN   := $(UNIT_SRC:tests/unit/%.c=$(BUILD)/%)

.PHONY: all test unit itest clean
all: $(BUILD)/auction_server

$(BUILD)/%.o: %.c
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -MMD -MP -c $< -o $@

# server: core + (stub for now; B's modules replace the stub later)
$(BUILD)/auction_server: $(SERVER_OBJ) $(COMMON_OBJ) $(STUB_OBJ)
	$(CC) $^ -o $@ $(LDFLAGS)

# unit tests: each tests/unit/test_X.c links against common/ and (for test_timer) server/src/timer.c
$(BUILD)/test_timer: $(BUILD)/tests/unit/test_timer.o $(BUILD)/server/src/timer.o $(BUILD)/server/src/clock.o
	$(CC) $^ -o $@ $(LDFLAGS)
$(BUILD)/test_%: $(BUILD)/tests/unit/test_%.o $(COMMON_OBJ)
	$(CC) $^ -o $@ $(LDFLAGS)

unit: $(UNIT_BIN)
	@set -e; for t in $(UNIT_BIN); do ./$$t; done

# integration tests: real sockets against the server built with the stub modules
itest: $(BUILD)/auction_server
	python3 tests/integration/integration_test.py $(BUILD)/auction_server

test: unit itest

clean:
	rm -rf build build-san

-include $(shell find $(BUILD) -name '*.d' 2>/dev/null)
