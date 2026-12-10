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
CFLAGS = -O2 -g -DLV_CONF_INCLUDE_SIMPLE $(INCLUDES)
WARN = -Wall -Wextra -Wno-unused-parameter

LVGL_SRCS = $(shell find $(LVGL_DIR)/src -name '*.c')
LVGL_OBJS = $(patsubst $(LVGL_DIR)/%.c,$(BUILD)/lvgl/%.o,$(LVGL_SRCS))
# ML's fonts, made as in ../Makefile
FONT_SIZES = 20 24 28
FONT_BPP = 2
TTF_DIR = $(LVGL_DIR)/scripts/generators/built_in_font
TTFS = $(TTF_DIR)/Montserrat-Medium.ttf $(TTF_DIR)/DejaVuSans.ttf        $(TTF_DIR)/FontAwesome5-Solid+Brands+Regular.woff
FONT_OBJS = $(patsubst %,$(BUILD)/ml_font_sans_%.o,$(FONT_SIZES))

OBJS = $(BUILD)/host_test.o $(BUILD)/lvgl_menu.o $(BUILD)/lvgl_port.o \
       $(BUILD)/lvgl_font.o $(BUILD)/lvgl_trim.o $(FONT_OBJS) $(LVGL_OBJS)

# the same draw types cut as in ../Makefile, so the test sees if one is used
UNUSED_DRAWS = lv_draw_sw_box_shadow lv_draw_sw_image lv_draw_sw_arc \
               lv_draw_line_iterate lv_draw_sw_blur lv_draw_sw_triangle \
               lv_draw_sw_layer lv_draw_sw_mask_rect lv_draw_sw_line \
               lv_fs_init lv_image_decoder_init lv_bin_decoder_init
WRAPS = $(patsubst %,-Wl$(comma)--wrap=%,$(UNUSED_DRAWS)) -Wl,--wrap=lv_inv_area -Wl,--wrap=lv_draw_sw_label

# the test reads the stats log
CFLAGS += -DLVGL_UI_STATS

# PROFILE=y: as LVGL_UI_PROFILE=y in ../Makefile (lvgl_prof.c)
ifeq ($(PROFILE),y)
    CFLAGS += -DLVGL_UI_PROFILE
    OBJS += $(BUILD)/lvgl_prof.o
    WRAPS += $(patsubst %,-Wl$(comma)--wrap=%,lv_draw_sw_fill lv_draw_sw_border lv_draw_sw_blend lvgl_port_l8_blend lv_obj_update_layout lv_text_get_next_line)
endif
comma = ,

$(BUILD)/host_test: $(OBJS)
	$(HOST_CC) -o $@ $^ $(WRAPS)

# all of LVGL is configured by lv_conf.h, which no .d file lists for it
$(OBJS): ../lv_conf.h

$(FONT_OBJS:.o=.c): $(BUILD)/ml_font_sans_%.c: ../fonts/ttf_font.py $(TTFS)
	@mkdir -p $(dir $@)
	python3 ../fonts/ttf_font.py ml_font_sans_$* $* $(FONT_BPP) $(TTFS) > $@.tmp
	mv $@.tmp $@

$(FONT_OBJS): $(BUILD)/ml_font_sans_%.o: $(BUILD)/ml_font_sans_%.c
	$(HOST_CC) $(CFLAGS) -w -c -o $@ $<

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
