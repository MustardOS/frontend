#pragma once

enum capability {
    cap_network = 0,
    cap_bluetooth,
    cap_hdmi,
    cap_portmaster,
    cap_theme,
    cap_application,
    cap_external,
    cap_retroarch,
    cap_device,
    cap_catalogue,
    cap_wallpaper,
    cap_background_play,
    cap_stage_overlay,
    cap_extra_cores,
    cap_hook,
    cap_chime,
    cap_count
};

int capable(enum capability cap);
