include ../common.mk

CFLAGS   = $(BASE_CFLAGS) $(LIB_PIC_CFLAGS) $(STRICT_CFLAGS) -I.. -I../vendor \
           -I../vendor/plutosvg/source -I../vendor/plutosvg/plutovg/include \
           -isystem ../vendor/miniz
LDFLAGS  = $(COMMON_LIBS) $(COMMON_EXTERNAL_LDFLAGS) $(LIB_LDFLAGS) $(SHARED_PIC) -L../bin/lib -lplutosvg -lcrypto

BASE_SRCS = \
    base/image_ext.c base/json_tree.c base/message.c base/randname.c base/strpath.c base/strutil.c base/totp.c base/util.c

RUNTIME_SRCS = \
    runtime/debug.c runtime/exec.c runtime/init.c runtime/log.c runtime/perf.c runtime/remote.c \
    runtime/task_exec.c runtime/task_protocol.c

CONFIG_SRCS = \
    config/config.c config/config_value.c config/ini.c config/kiosk.c config/capability.c \
    config/passcode.c config/resolution.c config/skip.c config/var_store.c

PLATFORM_SRCS = \
    platform/audio.c platform/battery.c platform/bluetooth.c platform/board.c \
    platform/control.c platform/cpu_profile.c platform/device.c platform/device_key.c platform/display.c platform/input.c platform/media.c \
    platform/h700.c platform/mixer.c platform/soundfont.c platform/stickpoll.c platform/sysinfo.c platform/thermal.c platform/timezone.c platform/video.c

STORAGE_SRCS = \
    storage/archive.c storage/curl_api.c storage/download.c storage/file_rename.c storage/fileio.c storage/fileio_lite.c storage/health.c storage/mount.c \
    storage/inotify.c storage/rom_archive.c storage/union.c

CONTENT_SRCS = \
    content/activity_record.c content/catalogue.c content/content.c content/launch.c content/lookup.c content/manifest.c content/switcher.c \
    content/core/common.c content/core/coredb.c \
    content/core/state_preview.c \
    content/collection/common.c content/collection/order.c \
    content/collection/tag.c content/collection/theme.c

DISPLAY_SRCS = \
    display/anim.c display/colour.c display/datetime.c display/image.c \
    display/language.c display/overlay.c display/picture_load.c display/screenshot.c \
    display/svg.c display/scale2x.c display/super_eagle.c display/text.c display/theme.c display/theme_base.c \
    display/theme_json.c display/theme_create.c display/theme_lab.c display/colour_scheme.c \
    display/scanout.c display/store_copy.c

UI_SRCS = \
    ui/cache.c ui/common.c ui/dialogue.c ui/empty_state.c ui/font.c ui/font_info.c \
    ui/footer.c ui/fs_choice.c ui/glyph.c ui/grid.c ui/image.c ui/list_frame.c \
    ui/modal.c ui/more.c ui/nav.c ui/notify.c ui/orientation.c ui/osk.c ui/rich_text.c \
    ui/crt.c ui/task_progress.c ui/task_prompt.c ui/transition.c \
    ui/nav/grid_layout.c ui/nav/grid_motion.c ui/nav/cell_art.c ui/nav/mascot.c ui/nav/grid_nav.c ui/nav/menu_style.c ui/nav/content_layout.c ui/nav/folder_custom.c ui/nav/content_strip.c \
    ui/nav/list_nav.c

STYLE_SRCS = \
    ui/nav/style/shared.c ui/nav/style/bubbles.c ui/nav/style/carousel.c ui/nav/style/clock.c \
    ui/nav/style/coverflow.c ui/nav/style/dock.c ui/nav/style/fan.c ui/nav/style/grid.c \
    ui/nav/style/zigzag.c ui/nav/style/orbit.c ui/nav/style/rolodex.c ui/nav/style/sidebar.c ui/nav/style/stack.c \
    ui/nav/style/tiles.c ui/nav/style/fluent.c ui/nav/style/spotlight.c ui/nav/style/banners.c \
    ui/nav/style/crossbar.c ui/nav/style/desktop.c ui/nav/style/tabbar.c ui/nav/style/slices.c ui/nav/style/mascot.c \
    ui/nav/style/paged.c ui/nav/style/tweak.c

SAVER_SRCS = \
    saver/saver.c saver/blank.c saver/blockfall.c saver/boxart.c saver/bsod.c saver/constellation.c \
    saver/datetime.c saver/dvd.c saver/firefly.c saver/matrix.c saver/maze.c \
    saver/mystify.c saver/pulse.c saver/slideshow.c saver/star.c saver/trace.c \
    saver/lavalamp.c saver/glitch.c saver/hallway.c saver/moss.c

TOOLING_SRCS = \
    tooling/fbset_args.c tooling/lookup_args.c tooling/message_args.c tooling/rgb_args.c

VENDOR_SRCS = \
    ../vendor/json/json.c ../vendor/mini/mini.c ../vendor/miniz/miniz.c \
    ../vendor/xxhash/xxhash.c

ifeq ($(BUILD),release)
    CRASH_SRC = runtime/crash.c
else
    CRASH_SRC = runtime/crash_stub.c
endif

SRCS = \
    $(BASE_SRCS) $(RUNTIME_SRCS) $(CRASH_SRC) $(CONFIG_SRCS) \
    $(PLATFORM_SRCS) $(STORAGE_SRCS) $(CONTENT_SRCS) $(DISPLAY_SRCS) \
    $(UI_SRCS) $(STYLE_SRCS) $(SAVER_SRCS) $(TOOLING_SRCS) $(VENDOR_SRCS)
OBJS     = $(SRCS:.c=.o)

../vendor/miniz/miniz.o: CFLAGS += -DMINIZ_NO_ZLIB_COMPATIBLE_NAMES

LIB_DIR  = ${shell pwd}/../bin/lib
LIB_FILE = libmuxcom.so

all: $(LIB_DIR)/$(LIB_FILE)

$(LIB_DIR)/$(LIB_FILE): $(OBJS) $(COMMON_EXTERNAL_ARCHIVES)
	@printf "Linking objects into %s\n" "$@"
	@mkdir -p $(LIB_DIR)
	@$(CC) $(OBJS) $(LDFLAGS) -o $@

DEPDIR := $(DEP_ROOT)/common
DEPS   := $(foreach O,$(OBJS),$(call DEP_NAME,common,$(basename $(O))))
$(shell mkdir -p $(DEPDIR))

-include $(DEPS)

%.o: %.c
	@printf "Compiling %s into %s\n" "$<" "$@"
	@$(CC) -c $< -o $@ $(CFLAGS) -MF $(call DEP_NAME,common,$*)
