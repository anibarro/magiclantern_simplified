MODEL = 1100D
FW_VERSION = 105

TOP_DIR = ../..

AUTOEXEC_BASE = 0x800000
FIR_BASE = 0x800120

ML_SRC_SMALL_FONTS = y
CONFIG_LVAPP_HACK_RELOC = y

ML_MODULES_SYM_NAME = t3_$(FW_VERSION).sym

MAIN_FIRMWARE_ADDR = 0xFF010000
PLATFORM_ARCH = armv5te

# DryOSmemory map
# RESTARTSTART is just above Canon's file system cache (0x210000-0x318000),
# in RAM freed by moving Canon's DbgMgr log buffer (consts.h,
# doc/1100D/MEMORY.md).  Up to ML_RESERVED_END (0x3B0000).
#
RESTARTSTART = 0x318100
ML_BOOT_OBJ = boot-d45-am.o

FIRMWARE_ID_1100D = 0x80000288

include ../Makefile
.DEFAULT_GOAL := $(BUILD_DIR)/cam_complete
