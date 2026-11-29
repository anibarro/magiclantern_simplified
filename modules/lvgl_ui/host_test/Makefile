# Host (PC) build of the lvgl_ui module, for testing rendering
# without a cam or qemu.  See host_test.c.
#
# Usage, from this dir:  make && ./build/host_test build
# Needs a native gcc; LVGL must be fetched first (../fetch_lvgl.sh).

HOST_CC ?= gcc
BUILD ?= build
LVGL_DIR = ../lvgl

ifeq (,$(wildcard $(LVGL_DIR)/lvgl.h))
    $(error LVGL not found in $(LVGL_DIR), run ../fetch_lvgl.sh first)
endif

# stub/ comes first, so the module gets stubbed ML headers;
# stub/menu.h pulls in the real one, it only needs stdint / stdbool.
INCLUDES = -Istub -I.. -I$(LVGL_DIR)
# make LVGL_UI_L8=y BUILD=build_l8: the 8 bit direct rendering prototype
CFLAGS = -O2 -g -DLV_CONF_INCLUDE_SIMPLE $(INCLUDES)
ifeq ($(LVGL_UI_L8),y)
    CFLAGS += -DLVGL_UI_L8
endif
WARN = -Wall -Wextra -Wno-unused-parameter

LVGL_SRCS = $(shell find $(LVGL_DIR)/src -name '*.c')
LVGL_OBJS = $(patsubst $(LVGL_DIR)/%.c,$(BUILD)/lvgl/%.o,$(LVGL_SRCS))
OBJS = $(BUILD)/host_test.o $(BUILD)/lvgl_menu.o $(BUILD)/lvgl_port.o $(LVGL_OBJS)

$(BUILD)/host_test: $(OBJS)
	$(HOST_CC) -o $@ $^

$(BUILD)/lvgl/%.o: $(LVGL_DIR)/%.c
	@mkdir -p $(dir $@)
	$(HOST_CC) $(CFLAGS) -w -c -o $@ $<

$(BUILD)/%.o: ../%.c
	@mkdir -p $(dir $@)
	$(HOST_CC) $(CFLAGS) $(WARN) -c -o $@ $<

$(BUILD)/host_test.o: host_test.c
	@mkdir -p $(dir $@)
	$(HOST_CC) $(CFLAGS) $(WARN) -c -o $@ $<

clean:
	rm -rf $(BUILD)

.PHONY: clean
