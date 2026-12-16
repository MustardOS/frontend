include common.mk

BIN_DIR = ./bin
LIB_DIR = $(BIN_DIR)/lib

MODULE_DIR = module
MODULES = mubattery mucredits mufbset muhotkey mulookup musplash muwarn muxcharge muxfrontend muxmessage muremap

MODULE_DAEMONS = muaudio mudns mulink muweb
INPUT_DAEMON = muinput
DAEMONS = $(MODULE_DAEMONS) $(INPUT_DAEMON)
SOURCE_TOOLS = muarchive mubind mubootlogo mulibpack mulog muvarctl mudisp murgb musftpjail mustate mususpend muswitch muverify muscreen mucpu muexfat muidle mustick mutop mutrack muwait mubootbar
EXTERNAL_TOOLS = muadb mumtp
TOOLS = $(SOURCE_TOOLS) $(EXTERNAL_TOOLS)
CURSOR_LIB = $(LIB_DIR)/libmucursor.so

MODULE_BINS = muxfrontend muxcharge muxmessage mucredits muwarn musplash
DAEMON_BINS = mubattery muhotkey muaudio mudns mulink muweb muinput muadb mumtp
BIN_ROLE = $(if $(filter $1,$(MODULE_BINS)),module,$(if $(filter $1,$(DAEMON_BINS)),daemon,tool))
BIN_DEST = $(BIN_DIR)/$(call BIN_ROLE,$1)

RENAME_SRC = common/storage/file_rename.c
mulink_SRC = common/platform/usb_link.c
muweb_SRC = common/base/image_ext.c common/base/totp.c common/content/lookup.c \
            common/content/core/state_preview.c common/storage/mount.c vendor/miniz/miniz.c
muweb_CFLAGS = -DMINIZ_NO_ZLIB_COMPATIBLE_NAMES
musftpjail_SRC = common/storage/mount.c common/storage/view.c
mustate_LDLIBS = -lz -lzstd
mubootlogo_LDLIBS = -lpng -lz
musplash_LDLIBS = $(FFMPEG_LIBS)
muxfrontend_LDLIBS = -lmuxmod

muvarctl_SRC = common/config/var_store.c
mucpu_SRC = common/platform/cpu_profile.c
mustick_SRC = common/platform/h700.c common/platform/stickpoll.c
muidle_SRC = common/platform/h700.c
mutrack_SRC = common/base/json_tree.c common/content/activity_record.c vendor/json/json.c common/platform/device_key.c common/platform/thermal.c
mutrack_LDLIBS = -lm
mutop_SRC = common/platform/device_key.c common/platform/thermal.c
mudisp_SRC = common/platform/device_key.c

murgb_SRC = common/tooling/rgb_args.c common/config/config.c common/config/config_value.c common/config/capability.c \
            common/display/colour.c common/storage/fileio_lite.c common/base/strpath.c \
            common/display/theme_base.c common/runtime/log.c common/runtime/debug.c

muverify_LDLIBS = $(EXTERNAL_LIB)/libcrypto.a -ldl -lpthread $(EXTERNAL_HIDE)

muscreen_SRC = common/display/screenshot.c
muscreen_LDLIBS = -lSDL2 -lm -ldl
muswitch_LDLIBS = $(LDLIBS)
muarchive_LDLIBS = $(LIBARCHIVE_LIBS)

DEPENDENCIES = plutosvg common lvgl module terminal video

# mugl forwards 32-bit ARM OpenGL calls to the native AArch64 display. It has
# no role on the native x86_64 virtual device and requires both ARM toolchains.
ifeq ($(DEVICE),X86_64)
    MUGL_DEP =
else
    MUGL_DEP = dep-mugl
endif

CFLAGS = $(BASE_CFLAGS) $(STRICT_CFLAGS)

INCLUDES = -I. -I./module/ui -I./vendor

LDLIBS = -L$(LIB_DIR) -lui -lmuxcom -lmuxshare -lplutosvg

LDFLAGS = $(COMMON_LIBS) $(BIN_LDFLAGS)

DEPDIR := $(DEP_ROOT)/root
$(shell mkdir -p $(DEPDIR))

COMPILER_TARGET  := $(shell $(CC) -dumpmachine 2>/dev/null)
COMPILER_VERSION := $(shell $(CC) -dumpfullversion -dumpversion 2>/dev/null)
CONFIG_ID    := $(DEVICE)|$(BUILD)|$(OPT_LEVEL)|$(DEBUGSYM)|$(CROSS_COMPILE)|$(COMPILER_TARGET)|$(COMPILER_VERSION)
CONFIG_STAMP := .build-config
DEP_READY_STAMP := $(DEP_ROOT)/.ready

.PHONY: all $(MODULES) $(DAEMONS) $(TOOLS) cursor prebuild vendor-external generated config-guard clean notify info \
        dep-stage dep-plutosvg dep-lvgl dep-common dep-module dep-retro dep-terminal dep-video dep-reader dep-mugl

.DEFAULT_GOAL := all

all: info prebuild cursor $(MODULES) $(DAEMONS) $(TOOLS) notify

$(MODULES) $(DAEMONS) $(TOOLS): | prebuild
notify: | $(MODULES) $(DAEMONS) $(TOOLS)

info:
	@echo "======== MustardOS Frontend Builder ========"
	@echo "Targeting: $(DEVICE)"
	@echo "Modules: $(MODULES)"
	@echo "Daemons: $(DAEMONS)"
	@echo "Tools: $(TOOLS)"
	@echo "Dependencies: $(DEPENDENCIES)"

vendor-external:
	@echo "Building External Dependencies"
	$(VERBOSE)DEVICE="$(DEVICE)" EXT_ARCH_FLAGS="$(ARCH)" $(EXTERNAL_BUILD) $(QUIET) || exit 1

config-guard: | vendor-external
	$(VERBOSE)if [ ! -f "$(DEP_READY_STAMP)" ] || [ "$$(cat $(CONFIG_STAMP) 2>/dev/null)" != "$(CONFIG_ID)" ]; then \
		echo "Build dependency state changed, starting clean"; \
		$(MAKE) --no-print-directory clean $(QUIET); \
		mkdir -p "$(DEP_ROOT)"; \
		printf '%s' "$(CONFIG_ID)" >"$(CONFIG_STAMP)"; \
		: >"$(DEP_READY_STAMP)"; \
	fi

generated: | config-guard
	$(VERBOSE)sh tooling/generate.sh $(QUIET) || exit 1

dep-stage dep-plutosvg dep-lvgl dep-mugl: | generated
dep-common: dep-plutosvg
dep-module: dep-common dep-lvgl
dep-retro: dep-module
dep-terminal: dep-module
dep-video: dep-module
dep-reader: dep-module

dep-stage:
	@echo "Building Stage Overlay: libmustage.so"
	$(VERBOSE)$(MAKE) -C stage DEVICE="$(DEVICE)" DEBUG="$(DEBUG)" $(QUIET) || exit 1

dep-common dep-module:
	@echo "Building Dependency: $(@:dep-%=%)"
	$(VERBOSE)$(MAKE) -C $(@:dep-%=%) DEVICE="$(DEVICE)" DEBUG="$(DEBUG)" $(QUIET) || exit 1

dep-plutosvg:
	@echo "Building Dependency: plutosvg"
	$(VERBOSE)$(MAKE) -C vendor/plutosvg DEVICE="$(DEVICE)" DEBUG="$(DEBUG)" $(QUIET) || exit 1

dep-lvgl:
	@echo "Building Dependency: lvgl"
	$(VERBOSE)$(MAKE) -C vendor/lvgl DEVICE="$(DEVICE)" DEBUG="$(DEBUG)" $(QUIET) || exit 1

dep-retro:
	@echo "Building Libretro Host: muxretro"
	$(VERBOSE)$(MAKE) -C retro DEVICE="$(DEVICE)" DEBUG="$(DEBUG)" $(QUIET) || exit 1

dep-terminal:
	@echo "Building Mustard Terminal: muxterm"
	$(VERBOSE)$(MAKE) -C terminal DEVICE="$(DEVICE)" DEBUG="$(DEBUG)" $(QUIET) || exit 1

dep-mugl:
	@echo "Building GL Forwarder: mugl"
	$(VERBOSE)OUT="$(BIN_DIR)" MUGL_CC64="$(CROSS_COMPILE)gcc" MUGL_SYSROOT="$(SYSROOT)" sh mugl/build.sh $(QUIET) || exit 1

dep-video:
	@echo "Building Wasabi: muxmedia"
	$(VERBOSE)$(MAKE) -C video DEVICE="$(DEVICE)" DEBUG="$(DEBUG)" $(QUIET) || exit 1

dep-reader:
	@echo "Building Chutney: muxreader"
	$(VERBOSE)$(MAKE) -C reader DEVICE="$(DEVICE)" DEBUG="$(DEBUG)" $(QUIET) || exit 1

prebuild: dep-stage dep-retro dep-terminal dep-video dep-reader $(MUGL_DEP)

clean:
	$(VERBOSE)rm -rf $(BIN_DIR) $(CONFIG_STAMP) $(DEP_ROOT) vendor/lvgl/build mugl/.gen \
		common/generated/language.json common/generated/thirdparty.h common/generated/lookup_data.h
	$(VERBOSE)find . \( -name "*.o" -o -name "*.d" -o -name "*.gcno" -o -name "*.gcda" \) \
		-not -path "./.git/*" -not -path "./external/*" -exec rm -f {} +


%.o: $(MODULE_DIR)/%.c
	@echo "Compiling $< to $@"
	@mkdir -p $(DEPDIR)
	$(VERBOSE)$(CC) -D$(DEVICE) $(CFLAGS) $(INCLUDES) -c $< -o $@ -MF $(call DEP_NAME,root,$*) $(QUIET)

$(MODULES):
	@echo "Building Module: $@"
	@mkdir -p $(DEPDIR)
	$(VERBOSE)UI_FILE="$(MODULE_DIR)/ui/ui_$@.c"; \
	UI_OBJ="$(MODULE_DIR)/ui/ui_$@.o"; \
	if [ -f "$$UI_FILE" ]; then \
		rm -f "$$UI_OBJ"; \
		$(CC) -D$(DEVICE) $(CFLAGS) $(INCLUDES) -c "$$UI_FILE" -o "$$UI_OBJ" \
			-MF $(DEP_ROOT)/root/ui_$@.d $(QUIET) || { echo "Error building UI object"; exit 1; }; \
	else \
		UI_OBJ=""; \
	fi; \
	$(CC) -D$(DEVICE) $(CFLAGS) $(INCLUDES) $(MODULE_DIR)/$@.c $$UI_OBJ -o $@ \
		-MF $(DEP_ROOT)/root/$@.d $($@_LDLIBS) $(LDLIBS) $(LDFLAGS) $(QUIET) || { echo "Error building $@"; exit 1; }; \
	mkdir -p $(call BIN_DEST,$@); mv $@ $(call BIN_DEST,$@) || { echo "Error moving $@ to $(call BIN_DEST,$@)"; exit 1; }

$(MODULE_DAEMONS):
	@echo "Building Daemon: $@"
	@mkdir -p $(DEPDIR) $(call BIN_DEST,$@)
	$(VERBOSE)$(CC) -D$(DEVICE) $(CFLAGS) $($@_CFLAGS) $(INCLUDES) $(MODULE_DIR)/$@.c $($@_SRC) $(RENAME_SRC) -o $(call BIN_DEST,$@)/$@ \
		-MF $(DEP_ROOT)/root/$@.d $(BIN_LDFLAGS) $(QUIET) || { echo "Error building $@"; exit 1; }

$(INPUT_DAEMON):
	@echo "Building Input Service: $@"
	@mkdir -p $(call BIN_DEST,$@)
	$(VERBOSE)$(MAKE) -C input CC="$(CC)" CFLAGS="$(CFLAGS)" \
		LDFLAGS="$(subst $$,\$$\$$,$(BIN_LDFLAGS))" BUILDDIR="$(abspath $(DEP_ROOT)/input)" $(QUIET) || exit 1
	$(VERBOSE)cp "$(DEP_ROOT)/input/bin/$(INPUT_DAEMON)" "$(call BIN_DEST,$@)/$(INPUT_DAEMON)"

$(SOURCE_TOOLS):
	@echo "Building Tool: $@"
	@mkdir -p $(DEPDIR) $(call BIN_DEST,$@)
	$(VERBOSE)$(CC) -D$(DEVICE) $(CFLAGS) $(INCLUDES) $(MODULE_DIR)/$@.c $($@_SRC) $(RENAME_SRC) -o $(call BIN_DEST,$@)/$@ \
		-MF $(DEP_ROOT)/root/$@.d $($@_LDLIBS) $(BIN_LDFLAGS) $(QUIET) || { echo "Error building $@"; exit 1; }

muadb:
	@echo "Installing Tool: $@"
	@mkdir -p $(call BIN_DEST,$@) $(BIN_DIR)/license
	$(VERBOSE)cp "$(EXTERNAL_PREFIX)/bin/muadb" "$(call BIN_DEST,$@)/muadb"
	$(VERBOSE)cp "$(EXTERNAL_PREFIX)/share/licenses/muadb/copyright" "$(BIN_DIR)/license/Android-tools.txt"

mumtp:
	@echo "Installing Tool: $@"
	@mkdir -p $(call BIN_DEST,$@) $(BIN_DIR)/license
	$(VERBOSE)cp "$(EXTERNAL_PREFIX)/bin/mumtp" "$(call BIN_DEST,$@)/mumtp"
	$(VERBOSE)cp "$(EXTERNAL_PREFIX)/share/licenses/umtprd/LICENSE" "$(BIN_DIR)/license/uMTP-Responder.txt"

cursor: $(CURSOR_LIB)

$(CURSOR_LIB): common/compat/sdl_cursor.c | prebuild
	@echo "Building SDL Cursor Compatibility Library: $@"
	@mkdir -p $(LIB_DIR)
	$(VERBOSE)$(CC) $(CFLAGS) $(SHARED_PIC) $< -o $@ -ldl $(LIB_LDFLAGS) $(QUIET) || \
		{ echo "Error building $@"; exit 1; }

notify:
	@printf "Compiled %d Modules, %d Daemons and %d Tools\n============== Complete! ==============\n" \
		"$(words $(MODULES))" "$(words $(DAEMONS))" "$(words $(TOOLS))"

-include $(wildcard $(DEPDIR)/*.d)
