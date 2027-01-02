include ../common.mk

BIN_DIR := ../bin
LIB_DIR := $(BIN_DIR)/lib
TARGET  := $(BIN_DIR)/module/muxretro
MOTION  := $(BIN_DIR)/tool/motion_libretro.so

CFLAGS  := $(BASE_CFLAGS) $(STRICT_CFLAGS) -DRC_CLIENT_SUPPORTS_HASH $(PIE_CFLAGS) -pthread
LDFLAGS := $(COMMON_LIBS) -lcurl $(RETRO_EXTERNAL_LDFLAGS) $(BIN_LDFLAGS) $(RETRO_ARCH_LDFLAGS) -ldl -pthread -Wl,--export-dynamic-symbol=eglGetProcAddress \
	-Wl,--export-dynamic-symbol=time -Wl,--export-dynamic-symbol=gettimeofday \
	-Wl,--export-dynamic-symbol=clock_gettime

LDLIBS  := -L$(LIB_DIR) -lui -lmuxcom -lmuxshare -lplutosvg

INCLUDES := -I. -I.. -I../module -I../module/ui -I../vendor -Icore

SRC := $(wildcard coredef/*.c) $(wildcard coreinfo/*.c) \
       core/main.c core/startup.c core/core.c core/clock.c core/environment.c core/run_thread.c core/runahead.c core/perf.c core/perf_interface.c \
       core/governor_boost.c core/memory_guard.c core/power.c core/power_protocol.c core/remote.c \
       video/video.c video/geometry.c video/interframe_blend.c video/gl_dispatch.c video/colour.c video/preset_browser.c video/preset_catalogue.c video/overlay_bridge.c video/overlay_library.c video/frame_pacer.c \
       video/ui_display.c video/ui_colfilter.c video/ui_shader.c video/ui_shaderadjust.c video/ui_viewport.c \
       video/ui_viewportadjust.c video/ui_viewportcrop.c video/ui_overlay.c video/ui_vignette.c \
       video/ui_overlayimage.c video/ui_overlayadjust.c video/ui_overlaycrop.c \
       video/image_writer.c video/ui_videosettings.c video/ui_imagecorrections.c video/hw_render.c video/egl_proc.c \
       video/vulkan.c video/filters/filters.c \
       audio/audio.c audio/ui_soundsettings.c \
       input/input_bridge.c input/rumble.c input/hotkeys.c input/ui_hotkeys.c \
       input/ui_inputsettings.c input/ui_controlleroptions.c input/ui_inputport.c \
       input/ui_buttonmapping.c input/nav_repeat.c input/core_input_meta.c \
       input/button_layout.c input/deck.c input/kbm.c \
       macro/macro.c macro/relish.c macro/runtime.c macro/ui_macros.c \
       core/subsystem.c \
       state/core_state.c state/state_writer.c state/state.c state/gamestate.c state/ui_gamestate.c state/vfs.c \
       state/content_hash.c state/optimised.c state/bios_check.c state/persistent.c state/memory_cheats.c \
       state/patch.c state/ui_storagesettings.c state/manual.c state/history.c \
       cheevo/account.c cheevo/cache.c cheevo/cache_key.c cheevo/chd_reader.c cheevo/spool.c cheevo/cheevo.c cheevo/ui_cheevo.c \
       netplay/address.c netplay/wire.c netplay/netplay.c netplay/ui_netplay.c \
       link/link.c link/ui_link.c \
       settings/settings.c settings/safe_ini.c settings/submenu.c settings/ui_settings.c \
       settings/ui_performancesettings.c settings/ui_clocksettings.c settings/ui_hudsettings.c \
       ui/ui_pause.c ui/ui_advisory.c ui/ui_loading.c ui/options.c ui/ui_options.c ui/ui_information.c \
       ui/ui_diskcontrol.c ui/cheats.c ui/cheatbook.c ui/ui_cheats.c ui/ui_patch.c ui/ui_manual.c

OBJ := $(SRC:.c=.o) ui/doc_engine.o
MOTION_OBJ := test/motion.o

state/content_hash.o state/patch.o state/persistent.o state/vfs.o ui/cheatbook.o: CFLAGS += -DMINIZ_NO_ZLIB_COMPATIBLE_NAMES

.PHONY: all clean

all: $(TARGET) $(MOTION)

$(TARGET): $(OBJ)
	@mkdir -p $(dir $(TARGET))
	$(CC) $(OBJ) -o $@ $(LDLIBS) $(LDFLAGS)

$(MOTION_OBJ): CFLAGS += -fPIC

$(MOTION): $(MOTION_OBJ)
	@mkdir -p $(dir $(MOTION))
	$(CC) $(MOTION_OBJ) -o $@ $(CLOSED_LIB_LDFLAGS) $(SHARED_PIC) -s

DEPDIR := $(DEP_ROOT)/retro
DEPS   := $(foreach O,$(OBJ) $(MOTION_OBJ),$(call DEP_NAME,retro,$(basename $(O))))
$(shell mkdir -p $(DEPDIR))

-include $(DEPS)

%.o: %.c
	$(CC) $(CFLAGS) $(INCLUDES) -c $< -o $@ -MF $(call DEP_NAME,retro,$*)

ui/doc_engine.o: ../reader/engine/document.c
	$(CC) $(CFLAGS) $(INCLUDES) -c $< -o $@ -MF $(call DEP_NAME,retro,ui/doc_engine)

clean:
	rm -f $(OBJ) $(MOTION_OBJ)
	rm -rf $(DEPDIR)
