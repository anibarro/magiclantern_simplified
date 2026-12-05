# define the module name - make sure name is max 8 characters
MODULE_NAME = lltest
MODULE_OBJS = $(BUILD_DIR)/lltest.o $(BUILD_DIR)/lossless.o
TOP_DIR = ../..

# include modules environment
include $(TOP_DIR)/modules/Makefile
.DEFAULT_GOAL := $(BUILD_DIR)/module_complete

$(BUILD_DIR)/lossless.o: ../silent/lossless.c
	$(CC) $(CFLAGS) $(CDEPS_FLAGS) -c -o $@ $<
