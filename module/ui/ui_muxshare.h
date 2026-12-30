#pragma once

#include <common/base/options.h>
#include <mux/mux.h>

#define CREATE_OPTION_ITEM(MODULE, NAME)                                                                               \
    do {                                                                                                               \
        ui_pnl_##NAME##_##MODULE = mux_box_new(ui_pnl_content);                                                        \
        ui_lbl_##NAME##_##MODULE = mux_text_new(ui_pnl_##NAME##_##MODULE);                                             \
        mux_text_set(ui_lbl_##NAME##_##MODULE, "");                                                                    \
        ui_ico_##NAME##_##MODULE = mux_image_new(ui_pnl_##NAME##_##MODULE);                                            \
        ui_dro_##NAME##_##MODULE = mux_option_new(ui_pnl_##NAME##_##MODULE);                                           \
        mux_option_clear(ui_dro_##NAME##_##MODULE);                                                                    \
        mux_look_text_alpha(ui_dro_##NAME##_##MODULE, MUX_ALPHA_NONE, MUX_FILL);                                       \
    } while (0)

#define CREATE_STATIC_ITEM(MODULE, NAME)                                                                               \
    do {                                                                                                               \
        ui_pnl_##NAME##_##MODULE = mux_box_new(ui_pnl_content);                                                        \
        ui_lbl_##NAME##_##MODULE = mux_text_new(ui_pnl_##NAME##_##MODULE);                                             \
        mux_text_set(ui_lbl_##NAME##_##MODULE, "");                                                                    \
        ui_ico_##NAME##_##MODULE = mux_image_new(ui_pnl_##NAME##_##MODULE);                                            \
    } while (0)

#define CREATE_VALUE_ITEM(MODULE, NAME)                                                                                \
    do {                                                                                                               \
        ui_pnl_##NAME##_##MODULE = mux_box_new(ui_pnl_content);                                                        \
        ui_lbl_##NAME##_##MODULE = mux_text_new(ui_pnl_##NAME##_##MODULE);                                             \
        mux_text_set(ui_lbl_##NAME##_##MODULE, "");                                                                    \
        ui_ico_##NAME##_##MODULE = mux_image_new(ui_pnl_##NAME##_##MODULE);                                            \
        ui_val_##NAME##_##MODULE = mux_text_new(ui_pnl_##NAME##_##MODULE);                                             \
        mux_text_set(ui_val_##NAME##_##MODULE, "");                                                                    \
    } while (0)

#define CREATE_BAR_ITEM(MODULE, NAME)                                                                                  \
    do {                                                                                                               \
        ui_pnl_##NAME##_##MODULE = mux_box_new(ui_pnl_content);                                                        \
        ui_pnl_##NAME##_bar_##MODULE = mux_box_new(ui_pnl_content);                                                    \
        ui_lbl_##NAME##_##MODULE = mux_text_new(ui_pnl_##NAME##_##MODULE);                                             \
        ui_ico_##NAME##_##MODULE = mux_image_new(ui_pnl_##NAME##_##MODULE);                                            \
        ui_val_##NAME##_##MODULE = mux_text_new(ui_pnl_##NAME##_##MODULE);                                             \
        ui_bar_##NAME##_##MODULE = mux_bar_new(ui_pnl_##NAME##_bar_##MODULE);                                          \
        mux_text_set(ui_lbl_##NAME##_##MODULE, "");                                                                    \
        mux_text_set(ui_val_##NAME##_##MODULE, "");                                                                    \
        mux_set_height(ui_pnl_##NAME##_bar_##MODULE, 10);                                                              \
        mux_set_width(ui_pnl_##NAME##_bar_##MODULE, MUX_PERCENT(100));                                                 \
        mux_set_width(ui_bar_##NAME##_##MODULE, MUX_PERCENT(100));                                                     \
        mux_bar_set_limits(ui_bar_##NAME##_##MODULE, 0, device.mux.width);                                             \
        mux_look_back_colour(ui_bar_##NAME##_##MODULE, mux_hex(theme.verbose_boot.text), MUX_BODY);                    \
        mux_look_back_alpha(ui_bar_##NAME##_##MODULE, 25, MUX_BODY);                                                   \
        mux_look_back_colour(ui_bar_##NAME##_##MODULE, mux_hex(theme.verbose_boot.text), MUX_FILL);                    \
        mux_look_back_alpha(ui_bar_##NAME##_##MODULE, MUX_ALPHA_FULL, MUX_FILL);                                       \
    } while (0)

#define APPCON_ELEMENTS                                                                                                \
    APPCON(governor, "governor")                                                                                       \
    APPCON(control, "control")

#define BACKUP_PLAY_ELEMENTS                                                                                           \
    BACKUP(save, "save")                                                                                               \
    BACKUP(pickles, "pickles")                                                                                         \
    BACKUP(wasabi, "wasabi")                                                                                           \
    BACKUP(chutney, "chutney")                                                                                         \
    BACKUP(screenshot, "screenshot")                                                                                   \
    BACKUP(track, "track")                                                                                             \
    BACKUP(history, "history")                                                                                         \
    BACKUP(collection, "collection")

#define BACKUP_CONTENT_ELEMENTS                                                                                        \
    BACKUP(content, "content")                                                                                         \
    BACKUP(override, "override")                                                                                       \
    BACKUP(launch, "launch")                                                                                           \
    BACKUP(layout, "layout")                                                                                           \
    BACKUP(name, "name")                                                                                               \
    BACKUP(catalogue, "catalogue")                                                                                     \
    BACKUP(bios, "bios")

#define BACKUP_SYSTEM_ELEMENTS                                                                                         \
    BACKUP(settings, "settings")                                                                                       \
    BACKUP(profile, "profile")                                                                                         \
    BACKUP(network, "network")                                                                                         \
    BACKUP(hook, "hook")                                                                                               \
    BACKUP(manifest, "manifest")

#define BACKUP_CUSTOM_ELEMENTS                                                                                         \
    BACKUP(apps, "application")                                                                                        \
    BACKUP(package, "package")                                                                                         \
    BACKUP(theme, "theme")                                                                                             \
    BACKUP(colour, "colour")                                                                                           \
    BACKUP(lab, "lab")                                                                                                 \
    BACKUP(music, "music")                                                                                             \
    BACKUP(retroarch, "retroarch")

#define BACKUP_CHOICE_ELEMENTS                                                                                         \
    BACKUP(target, "target")                                                                                           \
    BACKUP(merge, "merge")

#define BACKUP_ACTION_ELEMENTS                                                                                         \
    BACKUP_CHOICE_ELEMENTS                                                                                             \
    BACKUP(start, "start")

#define BACKUP_SAVED_ELEMENTS                                                                                          \
    BACKUP_PLAY_ELEMENTS                                                                                               \
    BACKUP_CONTENT_ELEMENTS                                                                                            \
    BACKUP_SYSTEM_ELEMENTS                                                                                             \
    BACKUP_CUSTOM_ELEMENTS                                                                                             \
    BACKUP_CHOICE_ELEMENTS

#define BACKUP_ELEMENTS                                                                                                \
    BACKUP_PLAY_ELEMENTS                                                                                               \
    BACKUP_CONTENT_ELEMENTS                                                                                            \
    BACKUP_SYSTEM_ELEMENTS                                                                                             \
    BACKUP_CUSTOM_ELEMENTS                                                                                             \
    BACKUP_ACTION_ELEMENTS

#define DETAIL_SYSTEM_ELEMENTS                                                                                         \
    DETAIL(version, "version")                                                                                         \
    DETAIL(build, "build")                                                                                             \
    DETAIL(device, "device")                                                                                           \
    DETAIL(serial, "serial")                                                                                           \
    DETAIL(kernel, "kernel")                                                                                           \
    DETAIL(arch, "arch")                                                                                               \
    DETAIL(display, "display")                                                                                         \
    DETAIL(renderer, "renderer")

#define DETAIL_COOKBOOK_ELEMENTS                                                                                       \
    DETAIL(cookbook, "cookbook")                                                                                       \
    DETAIL(core_count, "corecount")                                                                                    \
    DETAIL(connectivity, "connectivity")                                                                               \
    DETAIL(content_features, "contentfeatures")                                                                        \
    DETAIL(visual_features, "visualfeatures")                                                                          \
    DETAIL(interface_features, "interfacefeatures")                                                                    \
    DETAIL(service_features, "servicefeatures")

#define DETAIL_RUNTIME_ELEMENTS                                                                                        \
    DETAIL(uptime, "uptime")                                                                                           \
    DETAIL(boot_time, "boottime")                                                                                      \
    DETAIL(load_avg, "loadavg")                                                                                        \
    DETAIL(tasks, "tasks")                                                                                             \
    DETAIL(memory, "memory")                                                                                           \
    DETAIL(swap, "swap")                                                                                               \
    DETAIL(temp, "temp")                                                                                               \
    DETAIL(fan, "fan")

#define DETAIL_PROCESSOR_ELEMENTS                                                                                      \
    DETAIL(cpu, "cpu")                                                                                                 \
    DETAIL(speed, "speed")                                                                                             \
    DETAIL(speed_range, "speedrange")                                                                                  \
    DETAIL(governor, "governor")                                                                                       \
    DETAIL(gpu, "gpu")                                                                                                 \
    DETAIL(gpu_speed, "gpuspeed")                                                                                      \
    DETAIL(gpu_speed_range, "gpuspeedrange")                                                                           \
    DETAIL(gpu_governor, "gpugovernor")

#define DETAIL_BATTERY_ELEMENTS                                                                                        \
    DETAIL(capacity, "capacity")                                                                                       \
    DETAIL(voltage, "voltage")                                                                                         \
    DETAIL(status, "status")                                                                                           \
    DETAIL(health, "health")                                                                                           \
    DETAIL(design_cap, "designcap")                                                                                    \
    DETAIL(charger, "charger")

#define DETAIL_POWER_ELEMENTS                                                                                          \
    DETAIL(last_charged, "lastcharged")                                                                                \
    DETAIL(time_on_battery, "timeonbattery")                                                                           \
    DETAIL(battery_used, "batteryused")                                                                                \
    DETAIL(shutdown_capacity, "shutdowncapacity")                                                                      \
    DETAIL(boot_capacity, "bootcapacity")                                                                              \
    DETAIL(time_powered_off, "timepoweredoff")                                                                         \
    DETAIL(off_battery_change, "offbatterychange")

#define DETAIL_NETWORK_ELEMENTS                                                                                        \
    DETAIL(hostname, "hostname")                                                                                       \
    DETAIL(mac, "mac")                                                                                                 \
    DETAIL(ip, "ip")                                                                                                   \
    DETAIL(ssid, "ssid")                                                                                               \
    DETAIL(gateway, "gateway")                                                                                         \
    DETAIL(dns, "dns")                                                                                                 \
    DETAIL(signal, "signal")

#define DETAIL_TRAFFIC_ELEMENTS                                                                                        \
    DETAIL(channel, "channel")                                                                                         \
    DETAIL(ac_traffic, "actraffic")                                                                                    \
    DETAIL(tp_traffic, "tptraffic")

#define DETAIL_ELEMENTS                                                                                                \
    DETAIL_SYSTEM_ELEMENTS                                                                                             \
    DETAIL_COOKBOOK_ELEMENTS                                                                                           \
    DETAIL_RUNTIME_ELEMENTS                                                                                            \
    DETAIL_PROCESSOR_ELEMENTS                                                                                          \
    DETAIL_BATTERY_ELEMENTS                                                                                            \
    DETAIL_POWER_ELEMENTS                                                                                              \
    DETAIL_NETWORK_ELEMENTS                                                                                            \
    DETAIL_TRAFFIC_ELEMENTS

#define BTDEV_INFO_ELEMENTS                                                                                            \
    BTDEV_INFO(friendly_name, "friendlyname")                                                                          \
    BTDEV_INFO(battery, "battery")                                                                                     \
    BTDEV_INFO(address, "address")

#define BTDEV_ACT_ELEMENTS                                                                                             \
    BTDEV_ACT(type, "type")                                                                                            \
    BTDEV_ACT(status, "status")                                                                                        \
    BTDEV_ACT(forget, "forget")

#define BTDEV_ELEMENTS                                                                                                 \
    BTDEV(friendly_name, "friendlyname")                                                                               \
    BTDEV(battery, "battery")                                                                                          \
    BTDEV(address, "address")                                                                                          \
    BTDEV(type, "type")                                                                                                \
    BTDEV(status, "status")                                                                                            \
    BTDEV(forget, "forget")

#define CONFIG_ELEMENTS                                                                                                \
    CONFIG(general, "general")                                                                                         \
    CONFIG(custom, "custom")                                                                                           \
    CONFIG(connect, "connect")                                                                                         \
    CONFIG(access, "access")                                                                                           \
    CONFIG(power, "power")                                                                                             \
    CONFIG(storage, "storage")                                                                                         \
    CONFIG(backup, "backup")

#define CONNECT_ELEMENTS                                                                                               \
    CONNECT(network, "network")                                                                                        \
    CONNECT(net_adv, "netadv")                                                                                         \
    CONNECT(proxy, "net_proxy")                                                                                        \
    CONNECT(link, "link")                                                                                              \
    CONNECT(services, "service")                                                                                       \
    CONNECT(webcode, "webcode")                                                                                        \
    CONNECT(bluetooth, "bluetooth")

#define ADJUST_ELEMENTS                                                                                                \
    ADJUST(colours, "customcolour")                                                                                    \
    ADJUST(menu, "menuadjust")                                                                                         \
    ADJUST(explore, "explore")                                                                                         \
    ADJUST(collection, "collection")                                                                                   \
    ADJUST(history, "history")                                                                                         \
    ADJUST(folders, "folders")                                                                                         \
    ADJUST(reset, "reset")

#define MENUADJUST_ELEMENTS                                                                                            \
    MENUADJUST(menu_style, "menustyle")                                                                                \
    MENUADJUST(menu_arrange, "menuarrange")                                                                            \
    MENUADJUST(menu_layout, "menulayout")                                                                              \
    MENUADJUST(menu_label, "menulabel")                                                                                \
    MENUADJUST(menu_random, "menurandom")                                                                              \
    MENUADJUST(menu_order, "menuorder")                                                                                \
    MENUADJUST(menu_reset, "menureset")

#define CUSTOM_ELEMENTS                                                                                                \
    CUSTOM(catalogue, "catalogue")                                                                                     \
    CUSTOM(config, "config")                                                                                           \
    CUSTOM(logo, "logo")                                                                                               \
    CUSTOM(theme_adjust, "themeopt")                                                                                   \
    CUSTOM(sort, "sort")                                                                                               \
    CUSTOM(theme, "theme")                                                                                             \
    CUSTOM(theme_alternate, "alternate")                                                                               \
    CUSTOM(theme_resolution, "resolution")                                                                             \
    CUSTOM(theme_scaling, "scaling")                                                                                   \
    CUSTOM(random_theme, "randomtheme")                                                                                \
    CUSTOM(header_height, "headerheight")                                                                              \
    CUSTOM(footer_height, "footerheight")                                                                              \
    CUSTOM(content_item_count, "count")                                                                                \
    CUSTOM(label_width, "labelwidth")                                                                                  \
    CUSTOM(glyph_list, "glyphlist")                                                                                    \
    CUSTOM(glyph_header, "glyphheader")                                                                                \
    CUSTOM(glyph_footer, "glyphfooter")                                                                                \
    CUSTOM(glyph_grid, "glyphgrid")                                                                                    \
    CUSTOM(video_wallpaper, "videowallpaper")                                                                          \
    CUSTOM(background_scale, "backgroundscale")                                                                        \
    CUSTOM(black_fade, "blackfade")                                                                                    \
    CUSTOM(music, "music")                                                                                             \
    CUSTOM(music_volume, "musicvolume")                                                                                \
    CUSTOM(sound, "sound")                                                                                             \
    CUSTOM(sound_volume, "soundvolume")                                                                                \
    CUSTOM(chime, "chime")                                                                                             \
    CUSTOM(track_notice, "tracknotice")

#define DANGER_ELEMENTS                                                                                                \
    DANGER(kernel_log, "kernellog")                                                                                    \
    DANGER(vm_swap, "vmswap")                                                                                          \
    DANGER(dirty_ratio, "dirty-ratio")                                                                                 \
    DANGER(dirty_back, "dirty-back")                                                                                   \
    DANGER(cache_pressure, "cache")                                                                                    \
    DANGER(no_merge, "merge")                                                                                          \
    DANGER(nr_requests, "requests")                                                                                    \
    DANGER(read_ahead, "readahead")                                                                                    \
    DANGER(page_cluster, "cluster")                                                                                    \
    DANGER(time_slice, "timeslice")                                                                                    \
    DANGER(io_stats, "iostats")                                                                                        \
    DANGER(idle_flush, "idleflush")                                                                                    \
    DANGER(child_first, "child")                                                                                       \
    DANGER(tune_scale, "tunescale")                                                                                    \
    DANGER(card_mode, "cardmode")                                                                                      \
    DANGER(state, "state")                                                                                             \
    DANGER(online_cores, "onlinecores")                                                                                \
    DANGER(overclock, "overclock")                                                                                     \
    DANGER(gpu_overclock, "gpuoverclock")                                                                              \
    DANGER(emmc, "emmc")

#define DEVICE_ELEMENTS                                                                                                \
    DEVICE(has_bluetooth, "bluetooth")                                                                                 \
    DEVICE(has_rgb, "rgb")                                                                                             \
    DEVICE(has_debugfs, "debugfs")                                                                                     \
    DEVICE(has_hdmi, "hdmi")                                                                                           \
    DEVICE(has_lid, "lid")                                                                                             \
    DEVICE(has_network, "network")                                                                                     \
    DEVICE(has_portmaster, "portmaster")

#define DISTEMP_ELEMENTS                                                                                               \
    DISTEMP(schedule, "schedule")                                                                                      \
    DISTEMP(sunrise_temp, "sunrisetemp")                                                                               \
    DISTEMP(sunset_temp, "sunsettemp")                                                                                 \
    DISTEMP(sunrise_time, "sunrisetime")                                                                               \
    DISTEMP(sunset_time, "sunsettime")                                                                                 \
    DISTEMP(temp, "temp")

#define FONT_ELEMENTS                                                                                                  \
    FONT(type, "type")                                                                                                 \
    FONT(font_directory, "font")                                                                                       \
    FONT(font_name, "fontname")                                                                                        \
    FONT(width, "width")                                                                                               \
    FONT(italic, "italic")                                                                                             \
    FONT(list_size, "listsize")                                                                                        \
    FONT(header_size, "headersize")                                                                                    \
    FONT(footer_size, "footersize")                                                                                    \
    FONT(panel_size, "panelsize")                                                                                      \
    FONT(text_scale, "textscale")

#define HDMI_ELEMENTS                                                                                                  \
    HDMI(resolution, "resolution")                                                                                     \
    HDMI(space, "space")                                                                                               \
    HDMI(depth, "depth")                                                                                               \
    HDMI(range, "range")                                                                                               \
    HDMI(scan, "scan")                                                                                                 \
    HDMI(mirror, "mirror")

#define INFO_ELEMENTS                                                                                                  \
    INFO(activity, "activity")                                                                                         \
    INFO(screenshot, "screenshot")                                                                                     \
    INFO(space, "space")                                                                                               \
    INFO(tester, "tester")                                                                                             \
    INFO(detail, "detail")                                                                                             \
    INFO(credit, "credit")                                                                                             \
    INFO(reload, "reload")                                                                                             \
    INFO(third, "third")

#define INSTALL_ELEMENTS                                                                                               \
    INSTALL(rtc, "clock")                                                                                              \
    INSTALL(language, "language")                                                                                      \
    INSTALL(access, "access")                                                                                          \
    INSTALL(tester, "tester")                                                                                          \
    INSTALL(shutdown, "shutdown")                                                                                      \
    INSTALL(install, "install")

#define KIOSK_ELEMENTS                                                                                                 \
    KIOSK(enable, "enable")                                                                                            \
    KIOSK(message, "message")                                                                                          \
    KIOSK(archive, "archive")                                                                                          \
    KIOSK(task, "task")                                                                                                \
    KIOSK(custom, "custom")                                                                                            \
    KIOSK(language, "language")                                                                                        \
    KIOSK(network, "network")                                                                                          \
    KIOSK(storage, "storage")                                                                                          \
    KIOSK(backup, "backup")                                                                                            \
    KIOSK(net_adv, "netadv")                                                                                           \
    KIOSK(web_serv, "webserv")                                                                                         \
    KIOSK(core, "core")                                                                                                \
    KIOSK(governor, "governor")                                                                                        \
    KIOSK(control, "control")                                                                                          \
    KIOSK(option, "option")                                                                                            \
    KIOSK(retro_arch, "retroarch")                                                                                     \
    KIOSK(search, "search")                                                                                            \
    KIOSK(tag, "tag")                                                                                                  \
    KIOSK(rem_config, "remconfig")                                                                                     \
    KIOSK(catalogue, "catalogue")                                                                                      \
    KIOSK(ra_config, "raconfig")                                                                                       \
    KIOSK(theme, "theme")                                                                                              \
    KIOSK(theme_down, "theme_down")                                                                                    \
    KIOSK(clock, "clock")                                                                                              \
    KIOSK(timezone, "timezone")                                                                                        \
    KIOSK(apps, "apps")                                                                                                \
    KIOSK(config, "config")                                                                                            \
    KIOSK(explore, "explore")                                                                                          \
    KIOSK(collect_mod, "collectmod")                                                                                   \
    KIOSK(collect_add, "collectadd")                                                                                   \
    KIOSK(collect_new, "collectnew")                                                                                   \
    KIOSK(collect_rem, "collectrem")                                                                                   \
    KIOSK(collect_acc, "collectacc")                                                                                   \
    KIOSK(history_mod, "historymod")                                                                                   \
    KIOSK(history_rem, "historyrem")                                                                                   \
    KIOSK(info, "info")                                                                                                \
    KIOSK(rgb, "rgb")                                                                                                  \
    KIOSK(advanced, "advanced")                                                                                        \
    KIOSK(general, "general")                                                                                          \
    KIOSK(hdmi, "hdmi")                                                                                                \
    KIOSK(power, "power")                                                                                              \
    KIOSK(visual, "visual")                                                                                            \
    KIOSK(connect, "connect")                                                                                          \
    KIOSK(proxy, "proxy")                                                                                              \
    KIOSK(bluetooth, "bluetooth")                                                                                      \
    KIOSK(access, "access")                                                                                            \
    KIOSK(soundfont, "soundfont")                                                                                      \
    KIOSK(remap, "remap")                                                                                              \
    KIOSK(passcode, "passcode")                                                                                        \
    KIOSK(temperature, "temperature")                                                                                  \
    KIOSK(terminal, "terminal")

#define LAUNCH_ELEMENTS                                                                                                \
    LAUNCH(explore, "explore")                                                                                         \
    LAUNCH(collection, "collection")                                                                                   \
    LAUNCH(history, "history")                                                                                         \
    LAUNCH(apps, "apps")                                                                                               \
    LAUNCH(info, "info")                                                                                               \
    LAUNCH(config, "config")                                                                                           \
    LAUNCH(reboot, "reboot")                                                                                           \
    LAUNCH(shutdown, "shutdown")

#define NETADV_ELEMENTS                                                                                                \
    NETADV(system_dns, "systemdns")                                                                                    \
    NETADV(monitor, "monitor")                                                                                         \
    NETADV(boot, "boot")                                                                                               \
    NETADV(wake, "wake")                                                                                               \
    NETADV(compat, "compat")                                                                                           \
    NETADV(pmf, "pmf")                                                                                                 \
    NETADV(con_retry, "conretry")                                                                                      \
    NETADV(wait, "wait")                                                                                               \
    NETADV(mod_retry, "modretry")

#define NETWORK_ELEMENTS                                                                                               \
    NETWORK(profile_name, "profile_name")                                                                              \
    NETWORK(identifier, "identifier")                                                                                  \
    NETWORK(password, "password")                                                                                      \
    NETWORK(type, "type")                                                                                              \
    NETWORK(priority, "priority")                                                                                      \
    NETWORK(address, "address")                                                                                        \
    NETWORK(subnet, "subnet")                                                                                          \
    NETWORK(gateway, "gateway")                                                                                        \
    NETWORK(dns, "dns")                                                                                                \
    NETWORK(connect, "connect")                                                                                        \
    NETWORK(status, "status")

#define OPTION_MAIN_ELEMENTS                                                                                           \
    OPTION(core, "core")                                                                                               \
    OPTION(governor, "governor")                                                                                       \
    OPTION(control, "control")                                                                                         \
    OPTION(retro_arch, "retroarch")                                                                                    \
    OPTION(rem_config, "remconfig")                                                                                    \
    OPTION(tag, "tag")

#define OPTION_INFO_ELEMENTS                                                                                           \
    OPTION(storage, "storage")                                                                                         \
    OPTION(folder, "folder")                                                                                           \
    OPTION(name, "name")                                                                                               \
    OPTION(time, "time")                                                                                               \
    OPTION(launch, "launch")

#define OPTION_ELEMENTS                                                                                                \
    OPTION_MAIN_ELEMENTS                                                                                               \
    OPTION_INFO_ELEMENTS

#define PASSCFG_ELEMENTS                                                                                               \
    PASSCFG(boot_code, "boot_lock")                                                                                    \
    PASSCFG(boot_msg, "boot_info")                                                                                     \
    PASSCFG(launch_code, "launch_lock")                                                                                \
    PASSCFG(launch_msg, "launch_info")                                                                                 \
    PASSCFG(setting_code, "setting_lock")                                                                              \
    PASSCFG(setting_msg, "setting_info")                                                                               \
    PASSCFG(safety_code, "safety")

#define POWER_ELEMENTS                                                                                                 \
    POWER(shutdown, "shutdown")                                                                                        \
    POWER(sleep_mode, "sleep_mode")                                                                                    \
    POWER(battery, "battery")                                                                                          \
    POWER(idle_sleep, "idle_sleep")                                                                                    \
    POWER(idle_display, "idle_display")                                                                                \
    POWER(idle_mute, "idle_mute")                                                                                      \
    POWER(gov_idle, "gov_idle")                                                                                        \
    POWER(gov_default, "gov_default")                                                                                  \
    POWER(saver_type, "saver_type")                                                                                    \
    POWER(saver_speed, "saver_speed")

#define PROXY_ELEMENTS                                                                                                 \
    PROXY(enabled, "enabled")                                                                                          \
    PROXY(type, "type")                                                                                                \
    PROXY(server, "server")                                                                                            \
    PROXY(no_proxy, "noproxy")                                                                                         \
    PROXY(test, "test")

#define RGBMODE_ELEMENTS                                                                                               \
    RGBMODE(mode, "mode")                                                                                              \
    RGBMODE(bright, "bright")

#define RGB_ELEMENTS                                                                                                   \
    RGB(zone_l, "zone_l")                                                                                              \
    RGB(zone_r, "zone_r")                                                                                              \
    RGB(zone_m, "zone_m")                                                                                              \
    RGB(zone_f1, "zone_f1")                                                                                            \
    RGB(zone_f2, "zone_f2")                                                                                            \
    RGB(zone_rs1, "zone_rs1")                                                                                          \
    RGB(zone_rs2, "zone_rs2")                                                                                          \
    RGB(zone_shl1, "zone_shl1")                                                                                        \
    RGB(zone_shl2, "zone_shl2")                                                                                        \
    RGB(zone_shr2, "zone_shr2")                                                                                        \
    RGB(zone_shr1, "zone_shr1")

#define COLOUR_ROLE_ROWS(ROLE)                                                                                         \
    COLOUR(ROLE##_mode, "mode")                                                                                        \
    COLOUR(ROLE##_red, "red")                                                                                          \
    COLOUR(ROLE##_green, "green")                                                                                      \
    COLOUR(ROLE##_blue, "blue")                                                                                        \
    COLOUR(ROLE##_light, "light")

#define COLOUR_SCHEME_ROWS(GROUP)                                                                                      \
    COLOUR(scheme_##GROUP##0, "scheme")                                                                                \
    COLOUR(scheme_##GROUP##1, "scheme")                                                                                \
    COLOUR(scheme_##GROUP##2, "scheme")                                                                                \
    COLOUR(scheme_##GROUP##3, "scheme")                                                                                \
    COLOUR(scheme_##GROUP##4, "scheme")                                                                                \
    COLOUR(scheme_##GROUP##5, "scheme")                                                                                \
    COLOUR(scheme_##GROUP##6, "scheme")                                                                                \
    COLOUR(scheme_##GROUP##7, "scheme")

#define COLOUR_ELEMENTS                                                                                                \
    COLOUR(scheme_reset, "schemereset")                                                                                \
    COLOUR_SCHEME_ROWS(a)                                                                                              \
    COLOUR_SCHEME_ROWS(b)                                                                                              \
    COLOUR_SCHEME_ROWS(c)                                                                                              \
    COLOUR_SCHEME_ROWS(d)                                                                                              \
    COLOUR_ROLE_ROWS(highlight)                                                                                        \
    COLOUR_ROLE_ROWS(highlight_text)                                                                                   \
    COLOUR_ROLE_ROWS(highlight_shadow)                                                                                 \
    COLOUR_ROLE_ROWS(background)                                                                                       \
    COLOUR(background_gradient_red, "gradient_red")                                                                    \
    COLOUR(background_gradient_green, "gradient_green")                                                                \
    COLOUR(background_gradient_blue, "gradient_blue")                                                                  \
    COLOUR(background_gradient_light, "gradient_light")                                                                \
    COLOUR_ROLE_ROWS(text)                                                                                             \
    COLOUR_ROLE_ROWS(text_shadow)                                                                                      \
    COLOUR_ROLE_ROWS(glyphs)                                                                                           \
    COLOUR_ROLE_ROWS(border)                                                                                           \
    COLOUR_ROLE_ROWS(header_background)                                                                                \
    COLOUR_ROLE_ROWS(header_text)                                                                                      \
    COLOUR_ROLE_ROWS(status_icons)                                                                                     \
    COLOUR_ROLE_ROWS(footer_background)                                                                                \
    COLOUR_ROLE_ROWS(footer_text)                                                                                      \
    COLOUR_ROLE_ROWS(dialogue_background)                                                                              \
    COLOUR_ROLE_ROWS(dialogue_text)                                                                                    \
    COLOUR_ROLE_ROWS(help_background)                                                                                  \
    COLOUR_ROLE_ROWS(help_text)                                                                                        \
    COLOUR_ROLE_ROWS(keyboard_background)                                                                              \
    COLOUR_ROLE_ROWS(keyboard_text)                                                                                    \
    COLOUR_ROLE_ROWS(progress_bar)

#define RGBZONE_ELEMENTS                                                                                               \
    RGBZONE(colour, "colour")                                                                                          \
    RGBZONE(bright, "bright")

#define RTC_ELEMENTS                                                                                                   \
    RTC(timezone, "timezone")                                                                                          \
    RTC(year, "year")                                                                                                  \
    RTC(month, "month")                                                                                                \
    RTC(day, "day")                                                                                                    \
    RTC(hour, "hour")                                                                                                  \
    RTC(minute, "minute")                                                                                              \
    RTC(notation, "notation")                                                                                          \
    RTC(custom, "custom")

#define SEARCH_ELEMENTS                                                                                                \
    SEARCH(lookup, "lookup")                                                                                           \
    SEARCH(search_local, "local")                                                                                      \
    SEARCH(search_global, "global")

#define SPACE_ELEMENTS                                                                                                 \
    SPACE(primary, "primary")                                                                                          \
    SPACE(secondary, "secondary")                                                                                      \
    SPACE(external, "external")                                                                                        \
    SPACE(system, "system")

#define SPACE_INFO(NAME)                                                                                               \
    SPACE_ROW(NAME##_total, "capacity", "total")                                                                       \
    SPACE_ROW(NAME##_used, "capacity", "used")                                                                         \
    SPACE_ROW(NAME##_free, "capacity", "free")                                                                         \
    SPACE_ROW(NAME##_fs, "filesystem", "filesystem")                                                                   \
    SPACE_ROW(NAME##_node, "device", "node")                                                                           \
    SPACE_ROW(NAME##_maker, "manufacturer", "maker")                                                                   \
    SPACE_ROW(NAME##_model, "model", "model")                                                                          \
    SPACE_ROW(NAME##_made, "date", "made")                                                                             \
    SPACE_ROW(NAME##_quality, "quality", "quality")

#define SPACE_ROW_ELEMENTS                                                                                             \
    SPACE_INFO(primary)                                                                                                \
    SPACE_INFO(secondary)                                                                                              \
    SPACE_INFO(external)                                                                                               \
    SPACE_INFO(system)

#define STORAGE_PLAY_ELEMENTS                                                                                          \
    STORAGE(save, "save")                                                                                              \
    STORAGE(pickles, "pickles")                                                                                        \
    STORAGE(wasabi, "wasabi")                                                                                          \
    STORAGE(chutney, "chutney")                                                                                        \
    STORAGE(screenshot, "screenshot")                                                                                  \
    STORAGE(track, "track")                                                                                            \
    STORAGE(history, "history")                                                                                        \
    STORAGE(collection, "collection")

#define STORAGE_CONTENT_ELEMENTS                                                                                       \
    STORAGE(override, "override")                                                                                      \
    STORAGE(launch, "launch")                                                                                          \
    STORAGE(layout, "layout")                                                                                          \
    STORAGE(name, "name")                                                                                              \
    STORAGE(catalogue, "catalogue")                                                                                    \
    STORAGE(bios, "bios")

#define STORAGE_SYSTEM_ELEMENTS                                                                                        \
    STORAGE(profile, "profile")                                                                                        \
    STORAGE(network, "network")                                                                                        \
    STORAGE(hook, "hook")                                                                                              \
    STORAGE(manifest, "manifest")

#define STORAGE_CUSTOM_ELEMENTS                                                                                        \
    STORAGE(apps, "apps")                                                                                              \
    STORAGE(package, "package")                                                                                        \
    STORAGE(theme, "theme")                                                                                            \
    STORAGE(colour, "colour")                                                                                          \
    STORAGE(lab, "lab")                                                                                                \
    STORAGE(music, "music")

#define STORAGE_BULK_ELEMENTS                                                                                          \
    STORAGE(migrate_all, "migrate_all")                                                                                \
    STORAGE(sync_all, "sync_all")                                                                                      \
    STORAGE(purge_all, "purge_all")

#define STORAGE_ELEMENTS                                                                                               \
    STORAGE_PLAY_ELEMENTS                                                                                              \
    STORAGE_CONTENT_ELEMENTS                                                                                           \
    STORAGE_SYSTEM_ELEMENTS                                                                                            \
    STORAGE_CUSTOM_ELEMENTS                                                                                            \
    STORAGE_BULK_ELEMENTS

#define THEMEFILTER_ELEMENTS                                                                                           \
    THEMEFILTER(all_themes, "theme")                                                                                   \
    THEMEFILTER(grid, "grid")                                                                                          \
    THEMEFILTER(hdmi, "hdmi")                                                                                          \
    THEMEFILTER(language, "language")

#define TWEAKADV_INPUT_ELEMENTS                                                                                        \
    TWEAKADV(accelerate, "accelerate")                                                                                 \
    TWEAKADV(repeat_delay, "repeat")                                                                                   \
    TWEAKADV(repeat_ignore, "repeatignore")                                                                            \
    TWEAKADV(stick_nav, "sticknav")                                                                                    \
    TWEAKADV(invert_left, "invertleft")                                                                                \
    TWEAKADV(invert_right, "invertright")                                                                              \
    TWEAKADV(dpad_swap, "dpadswap")                                                                                    \
    TWEAKADV(rumble_strength, "rumble_strength")

#define TWEAKADV_DISPLAY_ELEMENTS                                                                                      \
    TWEAKADV(brightness, "brightness")                                                                                 \
    TWEAKADV(inc_bright, "incbright")                                                                                  \
    TWEAKADV(disp_suspend, "dispsuspend")                                                                              \
    TWEAKADV(lid_switch, "lidswitch")                                                                                  \
    TWEAKADV(hw_render_effects, "shader")                                                                              \
    TWEAKADV(hardware_scaler, "hwscaler")                                                                              \
    TWEAKADV(box_art_pad_div, "boxartpaddiv")                                                                          \
    TWEAKADV(extension, "extension")

#define TWEAKADV_AUDIO_ELEMENTS                                                                                        \
    TWEAKADV(volume, "volume")                                                                                         \
    TWEAKADV(inc_volume, "incvolume")                                                                                  \
    TWEAKADV(audio_ready, "audioready")                                                                                \
    TWEAKADV(audio_swap, "audioswap")                                                                                  \
    TWEAKADV(audio_suspend, "audiosuspend")                                                                            \
    TWEAKADV(overdrive, "overdrive")

#define TWEAKADV_PERFORMANCE_ELEMENTS                                                                                  \
    TWEAKADV(thermal, "thermal")                                                                                       \
    TWEAKADV(fan_speed, "fan")                                                                                         \
    TWEAKADV(max_gpu, "maxgpu")                                                                                        \
    TWEAKADV(swapfile, "swapfile")                                                                                     \
    TWEAKADV(zramfile, "zramfile")                                                                                     \
    TWEAKADV(perf_counters, "perfcounters")

#define TWEAKADV_PARTITION_ELEMENTS                                                                                    \
    TWEAKADV(second_part, "secondpart")                                                                                \
    TWEAKADV(usb_part, "usbpart")

#define TWEAKADV_STORAGE_CONFIG_ELEMENTS                                                                               \
    TWEAKADV(low_space, "lowspace")                                                                                    \
    TWEAKADV(usb_function, "usbfunction")

#define TWEAKADV_STORAGE_ELEMENTS                                                                                      \
    TWEAKADV_PARTITION_ELEMENTS                                                                                        \
    TWEAKADV_STORAGE_CONFIG_ELEMENTS

#define TWEAKADV_RETROARCH_ELEMENTS                                                                                    \
    TWEAKADV(retro_wait, "retrowait")                                                                                  \
    TWEAKADV(retro_cache, "retrocache")

#define TWEAKADV_BLUETOOTH_ELEMENTS                                                                                    \
    TWEAKADV(bt_scan_timeout, "btscan")                                                                                \
    TWEAKADV(raw_bluetooth, "bluetooth")

#define TWEAKADV_SYSTEM_ELEMENTS                                                                                       \
    TWEAKADV(led, "led")                                                                                               \
    TWEAKADV(rumble, "rumble")                                                                                         \
    TWEAKADV(activity, "activity")                                                                                     \
    TWEAKADV(verbose, "verbose")                                                                                       \
    TWEAKADV(debug_log, "debuglog")                                                                                    \
    TWEAKADV(user_init, "userinit")                                                                                    \
    TWEAKADV(remember_section, "remembersection")                                                                      \
    TWEAKADV(optimised, "optimised")

#define TWEAKADV_CONFIRMATIONS_ELEMENTS                                                                                \
    TWEAKADV(trust_modify, "trustmodify")                                                                              \
    TWEAKADV(trust_power, "trustpower")                                                                                \
    TWEAKADV(trust_remove, "trustremove")

#define TWEAKADV_ELEMENTS                                                                                              \
    TWEAKADV_INPUT_ELEMENTS                                                                                            \
    TWEAKADV_DISPLAY_ELEMENTS                                                                                          \
    TWEAKADV_AUDIO_ELEMENTS                                                                                            \
    TWEAKADV_PERFORMANCE_ELEMENTS                                                                                      \
    TWEAKADV_STORAGE_ELEMENTS                                                                                          \
    TWEAKADV_RETROARCH_ELEMENTS                                                                                        \
    TWEAKADV_BLUETOOTH_ELEMENTS                                                                                        \
    TWEAKADV_SYSTEM_ELEMENTS                                                                                           \
    TWEAKADV_CONFIRMATIONS_ELEMENTS

#define TWEAKADV_CONFIG_ELEMENTS                                                                                       \
    TWEAKADV_INPUT_ELEMENTS                                                                                            \
    TWEAKADV_DISPLAY_ELEMENTS                                                                                          \
    TWEAKADV_AUDIO_ELEMENTS                                                                                            \
    TWEAKADV_PERFORMANCE_ELEMENTS                                                                                      \
    TWEAKADV_STORAGE_CONFIG_ELEMENTS                                                                                   \
    TWEAKADV_RETROARCH_ELEMENTS                                                                                        \
    TWEAKADV_BLUETOOTH_ELEMENTS                                                                                        \
    TWEAKADV_SYSTEM_ELEMENTS                                                                                           \
    TWEAKADV_CONFIRMATIONS_ELEMENTS

#ifdef X86_64
#define TWEAKGEN_X86_ELEMENTS TWEAKGEN(resolution, "resolution")
#else
#define TWEAKGEN_X86_ELEMENTS
#endif

#define TWEAKGEN_OPTIONS_ELEMENTS                                                                                      \
    TWEAKGEN(brightness, "brightness")                                                                                 \
    TWEAKGEN(volume, "volume")                                                                                         \
    TWEAKGEN(audio_sink, "audiosink")                                                                                  \
    TWEAKGEN(hk_dpad, "hkdpad")                                                                                        \
    TWEAKGEN(hk_shot, "hkshot")                                                                                        \
    TWEAKGEN(startup, "startup")                                                                                       \
    TWEAKGEN_X86_ELEMENTS

#define TWEAKGEN_SUBMENU_ELEMENTS                                                                                      \
    TWEAKGEN(rtc, "clock")                                                                                             \
    TWEAKGEN(language, "language")                                                                                     \
    TWEAKGEN(soundfont, "soundfont")                                                                                   \
    TWEAKGEN(hdmi, "hdmi")                                                                                             \
    TWEAKGEN(rgb, "rgb")                                                                                               \
    TWEAKGEN(input_remap, "inputremap")                                                                                \
    TWEAKGEN(pass_code, "lock")                                                                                        \
    TWEAKGEN(display_temp, "displaytemp")

#define TWEAKGEN_ELEMENTS                                                                                              \
    TWEAKGEN_OPTIONS_ELEMENTS                                                                                          \
    TWEAKGEN_SUBMENU_ELEMENTS

#define VISUAL_CONFIG_ELEMENTS                                                                                         \
    VISUAL(battery, "battery")                                                                                         \
    VISUAL(clock, "clock")                                                                                             \
    VISUAL(network, "network")                                                                                         \
    VISUAL(bluetooth, "bluetooth")                                                                                     \
    VISUAL(sort_order, "sortorder")                                                                                    \
    VISUAL(tag_order, "tagorder")                                                                                      \
    VISUAL(header_title, "headertitle")                                                                                \
    VISUAL(element_transition, "elementtransition")                                                                    \
    VISUAL(selection_animation, "selectionanimation")                                                                  \
    VISUAL(selection_style, "selectionstyle")                                                                          \
    VISUAL(list_glyph, "listglyph")                                                                                    \
    VISUAL(render_shadows, "rendershadows")                                                                            \
    VISUAL(notify_time, "notifytime")                                                                                  \
    VISUAL(overlay_image, "overlayimage")                                                                              \
    VISUAL(overlay_transparency, "overlaytransparency")                                                                \
    VISUAL(name, "name")                                                                                               \
    VISUAL(name_scroll, "namescroll")                                                                                  \
    VISUAL(label_scroll_speed, "labelscrollspeed")                                                                     \
    VISUAL(dash, "dash")                                                                                               \
    VISUAL(friendly_folder, "friendlyfolder")                                                                          \
    VISUAL(the_title_format, "thetitleformat")                                                                         \
    VISUAL(title_include_root_drive, "titleincluderootdrive")                                                          \
    VISUAL(folder_item_count, "folderitemcount")                                                                       \
    VISUAL(display_empty_folder, "displayemptyfolder")                                                                 \
    VISUAL(single_folder, "singlefolder")                                                                              \
    VISUAL(menu_counter_folder, "menucounterfolder")                                                                   \
    VISUAL(menu_counter_file, "menucounterfile")                                                                       \
    VISUAL(hidden, "hidden")                                                                                           \
    VISUAL(content_collect, "contentcollect")                                                                          \
    VISUAL(content_history, "contenthistory")                                                                          \
    VISUAL(history_limit, "historylimit")                                                                              \
    VISUAL(mixed_content, "mixedcontent")                                                                              \
    VISUAL(forward_history, "forwardhistory")                                                                          \
    VISUAL(content_width, "width")                                                                                     \
    VISUAL(page_skip, "pageskip")                                                                                      \
    VISUAL(group_content, "groupcontent")                                                                              \
    VISUAL(box_art, "boxart")                                                                                          \
    VISUAL(box_art_align, "align")                                                                                     \
    VISUAL(box_art_transition, "boxarttransition")                                                                     \
    VISUAL(box_art_scale, "boxartscale")                                                                               \
    VISUAL(box_art_padding, "boxartpadding")                                                                           \
    VISUAL(box_art_placeholder, "boxartplaceholder")                                                                   \
    VISUAL(save_screenshot, "savescreenshot")                                                                          \
    VISUAL(grid_mode_content, "gridmodecontent")                                                                       \
    VISUAL(box_art_hide, "boxarthide")                                                                                 \
    VISUAL(launch_swap, "launch_swap")                                                                                 \
    VISUAL(launchsplash, "splash")                                                                                     \
    VISUAL(pickles_startup_messages, "picklesstartupmessages")                                                         \
    VISUAL(pickles_achievement, "picklesachievement")                                                                  \
    VISUAL(power_off, "blackfade")                                                                                     \
    VISUAL(shuffle, "shuffle")

#define VISUAL_ELEMENTS VISUAL_CONFIG_ELEMENTS

#define LINK_ELEMENTS                                                                                                  \
    LINK(usb_cable, "usbcable")                                                                                        \
    LINK(status, "status")                                                                                             \
    LINK(interface, "interface")                                                                                       \
    LINK(address, "address")                                                                                           \
    LINK(mac, "mac")                                                                                                   \
    LINK(peer_address, "peeraddress")                                                                                  \
    LINK(peer_mac, "peermac")

#define WEBSERV_ELEMENTS                                                                                               \
    WEBSERV(mdns, "mdns")                                                                                              \
    WEBSERV(landing, "landing")                                                                                        \
    WEBSERV(sshd, "sshd")                                                                                              \
    WEBSERV(sftp, "sftp")                                                                                              \
    WEBSERV(ttyd, "ttyd")                                                                                              \
    WEBSERV(spare, "spare")                                                                                            \
    WEBSERV(spare_extra, "spare_extra")                                                                                \
    WEBSERV(spare_final, "spare_final")                                                                                \
    WEBSERV(spare_more, "spare_more")                                                                                  \
    WEBSERV(spare_last, "spare_last")
