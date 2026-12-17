#include <stdio.h>
#include <common/base/options.h>
#include <common/config/capability.h>

static const char *const capability_name[cap_count] = {
    "network",       "bluetooth",        "hdmi",     "portmaster",   "theme",         "application",
    "external",      "retroarch",        "device",   "catalogue",    "wallpaper",     "background_play",
    "stage_overlay", "extra_cores",      "hook",     "chime",        "colour_filter", "shader",
    "overlay",       "extra_processing", "onscreen", "notification", "level_bar",     "loading",
    "power_effect",  "pipewire",         "udev",     "layout",       "colour",
};

static int capability_state[cap_count];
static int capability_loaded;

static void load_capability(void) {
    char path[MAX_BUFFER_SIZE];

    for (int i = 0; i < cap_count; i++) {
        capability_state[i] = 1;
        snprintf(path, sizeof(path), CONF_CAPABILITY_PATH "%s", capability_name[i]);

        FILE *file = fopen(path, "r");
        if (!file) continue;

        if (fgetc(file) == '0') capability_state[i] = 0;
        fclose(file);
    }

    capability_loaded = 1;
}

int capable(const enum capability cap) {
    if (cap < 0 || cap >= cap_count) return 1;
    if (!capability_loaded) load_capability();
    return capability_state[cap];
}
