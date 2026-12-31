MODULE_NAME = livecomp
MODULE_OBJS = $(addprefix $(BUILD_DIR)/,livecomp.o livecomp-lv.o fullres-lv.o)
TOP_DIR = ../..
MODULE_CFLAGS = -include livecomp-config.h
# Research build (make LC_HWX=1): hardware-merge lab, never in the product.
ifeq ($(LC_HWX),1)
LC_HWX_DIR = $(TOP_DIR)/research/livecomp-hwx2
MODULE_OBJS += $(BUILD_DIR)/native-max.o
MODULE_CFLAGS += -DLC_HWX -DLC_HWX_NATIVE -I$(LC_HWX_DIR) -I$(TOP_DIR)/research/livecomp-hwx
endif
include $(TOP_DIR)/modules/Makefile
.DEFAULT_GOAL := $(BUILD_DIR)/module_complete

$(BUILD_DIR)/effective-config.txt: Makefile livecomp-config.h $(BUILD_DIR)/module_strings.h
	$(CC) $(filter-out -Wp%,$(CFLAGS)) -dM -E livecomp.c > $@

ifeq ($(LC_HWX),1)
$(BUILD_DIR)/native-max.o: $(LC_HWX_DIR)/native-max.c
	$(CC) $(CFLAGS) -c $< -o $@
endif
