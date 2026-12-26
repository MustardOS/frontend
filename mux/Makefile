include ../common.mk

CFLAGS = $(BASE_CFLAGS) $(LIB_PIC_CFLAGS) -fno-semantic-interposition -I.. -I../vendor
LDFLAGS = $(COMMON_LIBS) $(LIB_LDFLAGS) $(SHARED_PIC)

BUILD_DIR      = ./build
BUILD_OBJ_DIR  = $(BUILD_DIR)/obj
BUILD_BIN_DIR  = ../bin/lib

CSRCS = $(sort $(shell find src -name '*.c'))
COBJS = $(CSRCS:.c=.o)

TARGET = $(addprefix $(BUILD_OBJ_DIR)/, $(COBJS))

LIBRARY = $(BUILD_BIN_DIR)/libui.so

all: $(LIBRARY)

DEPDIR := $(DEP_ROOT)/mux
DEPS   := $(foreach O,$(TARGET),$(call DEP_NAME,mux,$(basename $(patsubst $(BUILD_OBJ_DIR)/%,%,$(O)))))
$(shell mkdir -p $(DEPDIR))

-include $(DEPS)

$(BUILD_OBJ_DIR)/%.o: %.c
	@mkdir -p $(dir $@)
	@$(CC) $(CFLAGS) -c $< -o $@ -MF $(call DEP_NAME,mux,$*)
	@echo "CC $<"

$(LIBRARY): $(TARGET)
	@mkdir -p $(dir $(LIBRARY))
	$(CC) -o $@ $(TARGET) $(LDFLAGS)
	@echo "Built shared library: $@"
