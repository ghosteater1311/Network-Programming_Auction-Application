
# Online Auction System - Build and Testing

CC      ?= cc
SAN     ?= 0
CLIENTS ?= 50

ifeq ($(SAN),1)
BUILD ?= build-san
SANFLAGS := -fsanitize=address,undefined \
            -fno-sanitize-recover=undefined \
            -fno-omit-frame-pointer
else
BUILD ?= build
SANFLAGS :=
endif

CFLAGS ?= -O2 -g
CFLAGS += -std=c11 -D_GNU_SOURCE \
          -Wall -Wextra -Wshadow \
          -Wconversion -Wno-sign-conversion -Werror \
          -Icommon -Iserver/include $(SANFLAGS)

LDFLAGS += $(SANFLAGS)
LDLIBS  += -lsqlite3 -lcrypto

# Common modules
COMMON_SRC := common/common.c
COMMON_OBJ := $(COMMON_SRC:%.c=$(BUILD)/%.o)

# Terminal client
CLIENT_OBJ := $(BUILD)/client/client.o $(BUILD)/client/gui/cli.o

# Real server
SERVER_SRC := $(wildcard server/src/*.c)
SERVER_OBJ := $(SERVER_SRC:%.c=$(BUILD)/%.o)

# Business logic modules
BUSINESS_NAMES := db account room item auction history

BUSINESS_SRC := $(addprefix server/src/, \
                $(addsuffix .c,$(BUSINESS_NAMES)))

BUSINESS_OBJ := $(BUSINESS_SRC:%.c=$(BUILD)/%.o)

# Core server for stub integration tests
CORE_SRC := $(filter-out $(BUSINESS_SRC) \
            server/src/modules.c,$(SERVER_SRC))

CORE_OBJ := $(CORE_SRC:%.c=$(BUILD)/%.o)
STUB_OBJ := $(BUILD)/server/stub/modules_stub.o

# Core unit tests
UNIT_SRC := $(wildcard tests/unit/test_*.c)
UNIT_BIN := $(UNIT_SRC:tests/unit/%.c=$(BUILD)/%)

# Business logic unit tests
BUSINESS_TEST_SRC := $(wildcard tests/test_*.c)

BUSINESS_TEST_BIN := \
    $(BUSINESS_TEST_SRC:tests/%.c=$(BUILD)/%)

.PHONY: all test unit unit-business itest \
        itest-stub itest-client itest-ui itest-qt itest-regression \
        client stress stress100 clean

# Default target
all: $(BUILD)/auction_server

client: $(BUILD)/auction_client

$(BUILD)/auction_client: $(CLIENT_OBJ) $(COMMON_OBJ)
	$(CC) $^ -o $@ $(LDFLAGS)

# Compile source files
$(BUILD)/%.o: %.c
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -MMD -MP -c $< -o $@

# Real auction server
$(BUILD)/auction_server: $(SERVER_OBJ) $(COMMON_OBJ)
	$(CC) $^ -o $@ $(LDFLAGS) $(LDLIBS)

# Stub server
$(BUILD)/auction_server_stub: $(CORE_OBJ) $(COMMON_OBJ) $(STUB_OBJ)
	$(CC) $^ -o $@ $(LDFLAGS)

# Timer unit test
$(BUILD)/test_timer: $(BUILD)/tests/unit/test_timer.o \
                     $(BUILD)/server/src/timer.o \
                     $(BUILD)/server/src/clock.o
	$(CC) $^ -o $@ $(LDFLAGS)

# Other core unit tests
$(filter-out $(BUILD)/test_timer,$(UNIT_BIN)): $(BUILD)/%: $(BUILD)/tests/unit/%.o $(COMMON_OBJ)
	$(CC) $^ -o $@ $(LDFLAGS)

# Business logic unit tests
$(BUSINESS_TEST_BIN): $(BUILD)/%: $(BUILD)/tests/%.o $(BUSINESS_OBJ) $(COMMON_OBJ)
	$(CC) $^ -o $@ $(LDFLAGS) $(LDLIBS)

# Run core unit tests
unit: $(UNIT_BIN)
	@set -e; for t in $(UNIT_BIN); do ./$$t; done

# Run business logic unit tests
unit-business: $(BUSINESS_TEST_BIN)
	@set -e; for t in $(BUSINESS_TEST_BIN); do ./$$t; done

# Real server integration tests
itest: $(BUILD)/auction_server
	python3 tests/integration/real_integration_test.py $(BUILD)/auction_server

itest-client: $(BUILD)/auction_server $(BUILD)/auction_client
	python3 tests/integration/client_integration_test.py $^

# Python GUI transport (no display needed)
itest-ui: $(BUILD)/auction_server $(BUILD)/auction_client
	python3 tests/integration/ui_integration_test.py $^

# PySide6 window (offscreen; skips when PySide6 is not installed)
itest-qt: $(BUILD)/auction_server $(BUILD)/auction_client
	python3 tests/integration/qt_gui_test.py $^

# Private-room visibility, USER_LEFT and restart recovery
itest-regression: $(BUILD)/auction_server
	python3 tests/integration/regression_test.py $(BUILD)/auction_server

# Original stub integration tests
itest-stub: $(BUILD)/auction_server_stub
	python3 tests/integration/integration_test.py $(BUILD)/auction_server_stub

# Stress testing
stress: $(BUILD)/auction_server
	python3 -u tools/stress_test.py $(BUILD)/auction_server $(CLIENTS)

stress100: $(BUILD)/auction_server
	python3 -u tools/stress_test.py $(BUILD)/auction_server 100

# Main test suite: shared core, business logic, server core (stub),
# real server integration, C client core, GUI transport/window and
# regression coverage for the fixed defects.
test: unit unit-business itest-stub itest itest-client itest-ui itest-qt itest-regression

# Remove generated build files
clean:
	rm -rf build build-san

# Include dependency files
-include $(shell find $(BUILD) -name '*.d' 2>/dev/null)
