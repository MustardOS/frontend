include ../common.mk

CFLAGS = $(BASE_CFLAGS) $(LIB_PIC_CFLAGS) $(STRICT_CFLAGS) -I. -I.. -I./ui -I../font -I../vendor

LDFLAGS = $(COMMON_LIBS) $(LIB_LDFLAGS) $(SHARED_PIC) \
          -L../bin/lib -lui -lmuxcom -lplutosvg

MODULES = muxactivity muxadjust muxadjustscreen muxapp muxappcon muxprofile muxdetail muxarchive muxarc muxassign muxbackup muxbtall \
          muxbtcon muxbtdev muxcolfilter muxcollect muxcolour muxconfig muxconnect \
          muxcontrol muxcustom muxdanger muxdevice muxdistemp \
          muxgov muxhdmi muxhistory muxinfo muxinstall muxkiosk \
          muxlanguage muxlaunch muxlink muxlogo muxmenuadjust muxnetadv muxnetprofile muxnetproxy muxnetscan muxportal \
          muxnetwork muxoption muxorder muxoverlay muxpass muxpasscfg muxpicker muxplore \
          muxpower muxraopt muxrgb muxrgbzone muxrtc muxsaver muxsearch muxshader muxshot muxsort \
          muxsoundfont muxspace muxsplash muxstorage muxtag muxtask muxtheme \
          muxthemedown muxthemefilter muxtester muxtext muxtimezone \
          muxtweakadv muxtweakgen muxwebserv muxwebcode muxremap muxthird

MODULE_DIR = .

SRCS := $(foreach mod,$(MODULES), \
    $(wildcard $(MODULE_DIR)/$(mod).c) \
    $(wildcard $(MODULE_DIR)/ui/ui_$(mod).c) \
)

OBJS = $(SRCS:.c=.o)
SHARE_OBJS = muxshare.o
LIB_DIR = ${shell pwd}/../bin/lib
LIB_FILE = libmuxmod.so
SHARE_LIB_FILE = libmuxshare.so

all: $(LIB_DIR)/$(LIB_FILE)

$(LIB_DIR)/$(SHARE_LIB_FILE): $(SHARE_OBJS)
	@printf "Linking objects into %s\n" "$@"
	@mkdir -p $(LIB_DIR)
	@$(CC) $(SHARE_OBJS) $(LDFLAGS) -o $@

$(LIB_DIR)/$(LIB_FILE): $(OBJS) $(LIB_DIR)/$(SHARE_LIB_FILE) exports.map
	@printf "Linking objects into %s\n" "$@"
	@mkdir -p $(LIB_DIR)
	@$(CC) $(OBJS) $(LDFLAGS) -lmuxshare -Wl,--version-script=exports.map -o $@

DEPDIR := $(DEP_ROOT)/module
DEPS   := $(foreach O,$(OBJS) $(SHARE_OBJS),$(call DEP_NAME,module,$(basename $(O))))
$(shell mkdir -p $(DEPDIR))

-include $(DEPS)

%.o: %.c
	@printf "Compiling %s into %s\n" "$<" "$@"
	@$(CC) -c $< -o $@ $(CFLAGS) -MF $(call DEP_NAME,module,$*)
