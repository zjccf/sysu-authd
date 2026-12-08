CC ?= cc
AR ?= ar

TARGET := sysu-authd
BUILD_DIR := build
SRC_DIR := src

SRCS := \
	$(SRC_DIR)/main.c \
	$(SRC_DIR)/daemon.c \
	$(SRC_DIR)/state_machine.c \
	$(SRC_DIR)/config.c \
	$(SRC_DIR)/netif.c \
	$(SRC_DIR)/raw_socket.c \
	$(SRC_DIR)/eapol.c \
	$(SRC_DIR)/eap.c \
	$(SRC_DIR)/auth_backend.c \
	$(SRC_DIR)/backend_eapol.c \
	$(SRC_DIR)/backend_ruijie.c \
	$(SRC_DIR)/profile.c \
	$(SRC_DIR)/dhcp.c \
	$(SRC_DIR)/watchdog.c \
	$(SRC_DIR)/status.c \
	$(SRC_DIR)/md5.c \
	$(SRC_DIR)/log.c \
	$(SRC_DIR)/utils.c

OBJS := $(SRCS:$(SRC_DIR)/%.c=$(BUILD_DIR)/%.o)
DEPS := $(OBJS:.o=.d)
STATE_TEST := $(BUILD_DIR)/test-state-machine
STATE_TEST_OBJS := $(BUILD_DIR)/tests/state_machine.o \
	$(addprefix $(BUILD_DIR)/,state_machine.o watchdog.o utils.o log.o)

CPPFLAGS ?=
CFLAGS ?= -O2 -g
CFLAGS += -std=c11 -Wall -Wextra -Wpedantic -Werror -MMD -MP
LDFLAGS ?=
LDLIBS ?=

.PHONY: all clean install uninstall check

all: $(TARGET)

$(TARGET): $(OBJS)
	$(CC) $(LDFLAGS) -o $@ $^ $(LDLIBS)

$(BUILD_DIR)/%.o: $(SRC_DIR)/%.c
	@mkdir -p $(dir $@)
	$(CC) $(CPPFLAGS) $(CFLAGS) -c -o $@ $<

install: $(TARGET)
	install -d $(DESTDIR)/usr/sbin
	install -m 0755 $(TARGET) $(DESTDIR)/usr/sbin/$(TARGET)

uninstall:
	rm -f $(DESTDIR)/usr/sbin/$(TARGET)

$(BUILD_DIR)/tests/%.o: tests/%.c
	@mkdir -p $(dir $@)
	$(CC) $(CPPFLAGS) $(CFLAGS) -I$(SRC_DIR) -c -o $@ $<

$(STATE_TEST): $(STATE_TEST_OBJS)
	$(CC) $(LDFLAGS) -o $@ $^ $(LDLIBS)

check: all $(STATE_TEST)
	$(STATE_TEST)
	@set -eu; \
	cfg=$$(mktemp); \
	trap 'rm -f "$$cfg"' EXIT; \
	printf '%s\n' 'profile=standard' 'identity_format="%u#campus" # "quoted" comment' 'tick_interval_msec=20' >"$$cfg"; \
	output=$$("$(abspath $(TARGET))" --config "$$cfg" --dry-run 2>&1) || { printf '%s\n' "$$output" >&2; exit 1; }; \
	printf '%s\n' "$$output"; \
	printf '%s\n' "$$output" | grep -q 'backend=standard_eapol'; \
	printf '%s\n' "$$output" | grep -q ' -> ONLINE'; \
	printf '%s\n' 'tick_interval_msec=0' >>"$$cfg"; \
	if "$(abspath $(TARGET))" --config "$$cfg" --dry-run; then echo 'invalid tick interval accepted' >&2; exit 1; fi

clean:
	rm -rf $(BUILD_DIR) $(TARGET)

-include $(DEPS) $(BUILD_DIR)/tests/state_machine.d
