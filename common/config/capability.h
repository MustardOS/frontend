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
    cap_colour_filter,
    cap_shader,
    cap_overlay,
    cap_extra_processing,
    cap_onscreen,
    cap_notification,
    cap_level_bar,
    cap_loading,
    cap_power_effect,
    cap_pipewire,
    cap_udev,
    cap_layout,
    cap_colour,
    cap_count
};

int capable(enum capability cap);
