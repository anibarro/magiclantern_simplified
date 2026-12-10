# define the module name - make sure name is max 8 characters
MODULE_NAME = lvgl_ui
TOP_DIR = ../..

# LVGL is not vendored on this branch, see README.rst / fetch_lvgl.sh
LVGL_VERSION = v9.6.0
LVGL_DIR = lvgl

ifeq (,$(wildcard $(LVGL_DIR)/lvgl.h))
    $(error LVGL not found in $(LVGL_DIR), run ./fetch_lvgl.sh first)
endif

# All of LVGL's src is compiled; features disabled in lv_conf.h
# compile to (nearly) empty objects.
LVGL_SRCS = $(shell find $(LVGL_DIR)/src -name '*.c')
LVGL_OBJS = $(patsubst $(LVGL_DIR)/%.c,$(BUILD_DIR)/lvgl/%.o,$(LVGL_SRCS))

# ML's fonts, made at build time by fonts/ttf_font.py (needs python3-pil)
# from the TrueType fonts LVGL ships: Montserrat, DejaVu Sans for symbols
# it lacks, FontAwesome for icons.  The menu uses 20, ML's text 20 / 24 /
# 28 (lvgl_font.c).  2 bits per pixel: half of LVGL's usual 4, still
# anti-aliased.
LVGL_UI_FONT_SIZES = 20 24 28
LVGL_UI_FONT_BPP = 2
LVGL_UI_TTF_DIR = $(LVGL_DIR)/scripts/generators/built_in_font
LVGL_UI_TTFS = $(LVGL_UI_TTF_DIR)/Montserrat-Medium.ttf                $(LVGL_UI_TTF_DIR)/DejaVuSans.ttf                $(LVGL_UI_TTF_DIR)/FontAwesome5-Solid+Brands+Regular.woff
LVGL_UI_FONT_OBJS = $(patsubst %,$(BUILD_DIR)/ml_font_sans_%.o,$(LVGL_UI_FONT_SIZES))

LVGL_UI_OBJS = $(BUILD_DIR)/lvgl_menu.o \
               $(BUILD_DIR)/lvgl_port.o \
               $(BUILD_DIR)/lvgl_font.o \
               $(BUILD_DIR)/lvgl_trim.o \
               $(LVGL_UI_FONT_OBJS) \
               $(LVGL_OBJS)

# The generic module link (ld -r) keeps every function in every object.
# Most of LVGL is never called by us, so we first do our own partial
# link with section garbage collection, rooted at the module info
# symbols the ML module loader looks for.  This needs one section
# per function / object, hence the extra CFLAGS.
#
# Without this, the module is about 360 kB of code, see DESIGN.md.
#
# Then a second partial link merges those sections again
# (merge_sections.ld): ML's TCC loader reserves 10 kB per section with
# relocations, ~5.5 MB for ~550 of them.
MODULE_OBJS = $(BUILD_DIR)/lvgl_ui_gc.o

LVGL_UI_GC_ROOTS = -u __module_info_$(MODULE_NAME) \
                   -u __module_strings_$(MODULE_NAME)

# Draw types our UI never uses: their calls go to stubs in lvgl_trim.c,
# so the gc link drops LVGL's code for them (~30 kB, see lvgl_trim.c)
LVGL_UI_UNUSED_DRAWS = lv_draw_sw_box_shadow lv_draw_sw_image lv_draw_sw_arc \
                       lv_draw_line_iterate lv_draw_sw_blur lv_draw_sw_triangle \
                       lv_draw_sw_layer lv_draw_sw_mask_rect lv_draw_sw_line \
                       lv_fs_init lv_image_decoder_init lv_bin_decoder_init
LVGL_UI_WRAPS = $(patsubst %,--wrap=%,$(LVGL_UI_UNUSED_DRAWS))
# labels in one pass, lvgl_font.c
LVGL_UI_WRAPS += --wrap=lv_draw_sw_label

# Stats log: one line of frame timing per menu session, appended to
# ML/LOGS/LVGL_UI.LOG when the menu closes.  Off by default.
LVGL_UI_STATS ?= n

# Profiling build: where the render time goes, in the stats log (see
# lvgl_prof.c).  Off by default: it times every draw call.
LVGL_UI_PROFILE ?= n
LVGL_UI_PROFILED = lv_draw_sw_fill lv_draw_sw_border \
                   lv_draw_sw_blend lvgl_port_l8_blend \
                   lv_obj_update_layout \
                   lv_text_get_next_line
ifneq ($(filter y,$(LVGL_UI_STATS) $(LVGL_UI_PROFILE)),)
    MODULE_CFLAGS += -DLVGL_UI_STATS
endif
ifeq ($(LVGL_UI_PROFILE),y)
    MODULE_CFLAGS += -DLVGL_UI_PROFILE
    LVGL_UI_OBJS += $(BUILD_DIR)/lvgl_prof.o
    LVGL_UI_WRAPS += $(patsubst %,--wrap=%,$(LVGL_UI_PROFILED))
endif

LVGL_CFLAGS = -DLV_CONF_INCLUDE_SIMPLE -I$(LVGL_DIR)
MODULE_CFLAGS += $(LVGL_CFLAGS) -ffunction-sections -fdata-sections

# Modules are built once, for armv5te, and run on all cams.
# Thumb makes LVGL much smaller (see DESIGN.md for numbers),
# and armv5te supports interworking with ARM core code.
# But no other module uses Thumb, and it needed core and TCC fixes
# for ARMv5 interworking (see DESIGN.md, risk 2).  Works in qemu
# (EOS M) and on a physical EOS M (2026-11-30); not yet tried on
# Digic 4.  LVGL_UI_THUMB=n builds ARM.
#
# Thumb-1 code calls libgcc helpers (__gnu_thumb1_case_*, __aeabi_lmul
# etc) that ML core doesn't export, so we link the Thumb libgcc
# into the module.  The gc link only pulls in what's used.
#
# We also link the toolchain's Thumb libc (newlib), for strlen,
# memcpy etc.  Core gets some of these from dietlibc, whose ARM asm
# returns with "mov pc, lr" (strlen, strcpy, setjmp, longjmp).  On
# ARMv5 (Digic 4 / 5) that doesn't switch back to Thumb, so a Thumb
# caller continues in ARM state and crashes; seen in qemu, EOS M.
# Only these objects are taken from it, not the whole libc.a: with
# the archive, the link also took newlib's snprintf, which pulls in
# stdio, malloc and OS hooks (_sbrk, _write...) that core doesn't
# export, so the module would fail to load.  snprintf etc. come from
# core, which is fine: only the dietlibc functions were the problem.
# Check the module .dep after changing this.
LVGL_UI_THUMB ?= y

# Mixed: the hot rendering code stays ARM in the Thumb build.  On EOS M
# a tight loop ran 1.8x slower as Thumb-1 than as ARM (the profiling
# build's benchmark), and the render time is in a few places: pixel
# blending, glyphs, fills, text layout, style lookups.  ARM calls into
# Thumb code become BLX when TCC loads the module (R_ARM_CALL), calls
# between files go through registers (-mlong-calls).
LVGL_UI_ARM_SRCS = $(LVGL_DIR)/src/draw/sw/blend/lv_draw_sw_blend.c \
                   $(LVGL_DIR)/src/draw/sw/blend/lv_draw_sw_blend_to_l8.c \
                   $(LVGL_DIR)/src/draw/sw/lv_draw_sw_letter.c \
                   $(LVGL_DIR)/src/draw/sw/lv_draw_sw_fill.c \
                   $(LVGL_DIR)/src/draw/lv_draw_label.c
LVGL_UI_ARM_OBJS = $(patsubst $(LVGL_DIR)/%.c,$(BUILD_DIR)/lvgl/%.o,$(LVGL_UI_ARM_SRCS)) \
                   $(BUILD_DIR)/lvgl_port.o $(BUILD_DIR)/lvgl_font.o

# In this Thumb multilib memcpy / strlen live in the -stub objects
# (memcpy.o / strlen.o are the empty ARMv7 asm versions)
LVGL_UI_LIBC_MEMBERS = libc_a-memcpy-stub.o libc_a-memmove.o libc_a-memset.o \
                       libc_a-strcmp.o libc_a-strlen-stub.o
LVGL_UI_LIBC_OBJS = $(addprefix $(BUILD_DIR)/libc/,$(LVGL_UI_LIBC_MEMBERS))
ifeq ($(LVGL_UI_THUMB),y)
    MODULE_CFLAGS += -mthumb -mthumb-interwork
    LVGL_UI_LIBC_A = $(shell $(CC) -march=$(MODULE_ARCH) -mthumb -print-file-name=libc.a)
    LVGL_UI_LIBS = $(LVGL_UI_LIBC_OBJS) \
                   $(shell $(CC) -march=$(MODULE_ARCH) -mthumb -print-libgcc-file-name)
endif

# include modules environment
include $(TOP_DIR)/modules/Makefile
.DEFAULT_GOAL := $(BUILD_DIR)/module_complete

# (after the include: the object names need BUILD_DIR)
ifeq ($(LVGL_UI_THUMB),y)
# no tail calls from ARM: a B (R_ARM_JUMP24) can't switch to Thumb,
# TCC would refuse to load the module
$(LVGL_UI_ARM_OBJS): CFLAGS += -marm -fno-optimize-sibling-calls
endif

# LVGL is third party code and doesn't build cleanly with our
# warning flags (-Wundef, -Wdouble-promotion etc, promoted to
# errors).  We don't want to patch it, so silence warnings for
# LVGL objects only; our own files keep the normal flags.
#
# This rule has a shorter stem than the generic one in
# modules/Makefile, so make prefers it for LVGL objects.
$(BUILD_DIR)/lvgl/%.o: $(LVGL_DIR)/%.c | $(BUILD_DIR)
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -w $(CDEPS_FLAGS) -c -o $@ $<

# static pattern: only our fonts (a plain pattern rule would also match
# e.g. the .d files make looks for)
$(LVGL_UI_FONT_OBJS:.o=.c): $(BUILD_DIR)/ml_font_sans_%.c: fonts/ttf_font.py $(LVGL_UI_TTFS) | $(BUILD_DIR)
	python3 fonts/ttf_font.py ml_font_sans_$* $* $(LVGL_UI_FONT_BPP) $(LVGL_UI_TTFS) > $@.tmp
	mv $@.tmp $@

# generated, third party data: same flags as LVGL
$(LVGL_UI_FONT_OBJS): $(BUILD_DIR)/ml_font_sans_%.o: $(BUILD_DIR)/ml_font_sans_%.c
	$(CC) $(CFLAGS) -w -c -o $@ $<

$(LVGL_UI_OBJS): $(BUILD_DIR)/module_strings.h | $(BUILD_DIR)

# all of LVGL is configured by lv_conf.h, which no .d file lists for it
$(LVGL_OBJS) $(LVGL_UI_OBJS): lv_conf.h

# libgcc objects carry ARM EHABI unwind tables (.ARM.exidx / .extab).
# ML has no unwinder, and the module loader (TCC, built without
# TCC_ARM_EABI) can't load these sections, so drop them.  Only the
# Thumb build links libgcc, but this is harmless otherwise.
$(LVGL_UI_LIBC_OBJS): | $(BUILD_DIR)
	@mkdir -p $(BUILD_DIR)/libc
	cd $(BUILD_DIR)/libc && $(AR) x $(LVGL_UI_LIBC_A) $(LVGL_UI_LIBC_MEMBERS)

$(BUILD_DIR)/lvgl_ui_gc.o: $(LVGL_UI_OBJS) $(LVGL_UI_LIBS) merge_sections.ld | $(BUILD_DIR)
	$(LD) -r --gc-sections $(LVGL_UI_GC_ROOTS) $(LVGL_UI_WRAPS) -o $@.gc $(LVGL_UI_OBJS) $(LVGL_UI_LIBS)
	$(OBJCOPY) --remove-section=.ARM.exidx* --remove-section=.rel.ARM.exidx* \
	           --remove-section=.ARM.extab* --remove-section=.rel.ARM.extab* $@.gc
	$(LD) -r -T merge_sections.ld -o $@ $@.gc
	rm $@.gc
