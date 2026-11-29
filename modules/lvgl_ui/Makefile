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

LVGL_UI_OBJS = $(BUILD_DIR)/lvgl_menu.o \
               $(BUILD_DIR)/lvgl_port.o \
               $(LVGL_OBJS)

# The generic module link (ld -r) keeps every function in every object.
# Most of LVGL is never called by us, so we first do our own partial
# link with section garbage collection, rooted at the module info
# symbols the ML module loader looks for.  This needs one section
# per function / object, hence the extra CFLAGS.
#
# Without this, the module is about 360 kB of code, see DESIGN.md.
MODULE_OBJS = $(BUILD_DIR)/lvgl_ui_gc.o

LVGL_UI_GC_ROOTS = -u __module_info_$(MODULE_NAME) \
                   -u __module_strings_$(MODULE_NAME)

LVGL_CFLAGS = -DLV_CONF_INCLUDE_SIMPLE -I$(LVGL_DIR)
MODULE_CFLAGS += $(LVGL_CFLAGS) -ffunction-sections -fdata-sections

# Modules are built once, for armv5te, and run on all cams.
# Thumb makes LVGL much smaller (see DESIGN.md for numbers),
# and armv5te supports interworking with ARM core code.
# But no other module uses Thumb, and it needed core and TCC fixes
# for ARMv5 interworking (see DESIGN.md, risk 2).  Works in qemu
# (EOS M); off by default until tested on a physical cam.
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
# Check the module .dep after changing this: newlib must not add
# imports that core doesn't export.
LVGL_UI_THUMB ?= n
ifeq ($(LVGL_UI_THUMB),y)
    MODULE_CFLAGS += -mthumb -mthumb-interwork
    LVGL_UI_LIBS = $(shell $(CC) -march=$(MODULE_ARCH) -mthumb -print-file-name=libc.a) \
                   $(shell $(CC) -march=$(MODULE_ARCH) -mthumb -print-libgcc-file-name)
endif

# include modules environment
include $(TOP_DIR)/modules/Makefile
.DEFAULT_GOAL := $(BUILD_DIR)/module_complete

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

$(LVGL_UI_OBJS): $(BUILD_DIR)/module_strings.h | $(BUILD_DIR)

# libgcc objects carry ARM EHABI unwind tables (.ARM.exidx / .extab).
# ML has no unwinder, and the module loader (TCC, built without
# TCC_ARM_EABI) can't load these sections, so drop them.  Only the
# Thumb build links libgcc, but this is harmless otherwise.
$(BUILD_DIR)/lvgl_ui_gc.o: $(LVGL_UI_OBJS) | $(BUILD_DIR)
	$(LD) -r --gc-sections $(LVGL_UI_GC_ROOTS) -o $@ $(LVGL_UI_OBJS) $(LVGL_UI_LIBS)
	$(OBJCOPY) --remove-section=.ARM.exidx* --remove-section=.rel.ARM.exidx* \
	           --remove-section=.ARM.extab* --remove-section=.rel.ARM.extab* $@
