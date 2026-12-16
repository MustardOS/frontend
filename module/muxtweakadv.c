#include "muxshare.h"
#include <common/ui/list_frame.h>
#include <common/ui/orientation.h>
#include "ui/ui_muxtweakadv.h"
#include <common/config/capability.h>
#include <sys/stat.h>
#include <sys/statvfs.h>

static mux_dialogue save_dlg;

#define TWEAKADV(NAME, UDATA) 1,
enum { ui_count_dynamic = E_SIZE(TWEAKADV_ELEMENTS) };

enum {
    tweakadv_off_input = 0,
    tweakadv_len_input = E_SIZE(TWEAKADV_INPUT_ELEMENTS),
    tweakadv_off_display = tweakadv_off_input + tweakadv_len_input,
    tweakadv_len_display = E_SIZE(TWEAKADV_DISPLAY_ELEMENTS),
    tweakadv_off_audio = tweakadv_off_display + tweakadv_len_display,
    tweakadv_len_audio = E_SIZE(TWEAKADV_AUDIO_ELEMENTS),
    tweakadv_off_performance = tweakadv_off_audio + tweakadv_len_audio,
    tweakadv_len_performance = E_SIZE(TWEAKADV_PERFORMANCE_ELEMENTS),
    tweakadv_off_storage = tweakadv_off_performance + tweakadv_len_performance,
    tweakadv_len_storage = E_SIZE(TWEAKADV_STORAGE_ELEMENTS),
    tweakadv_off_retroarch = tweakadv_off_storage + tweakadv_len_storage,
    tweakadv_len_retroarch = E_SIZE(TWEAKADV_RETROARCH_ELEMENTS),
    tweakadv_off_bluetooth = tweakadv_off_retroarch + tweakadv_len_retroarch,
    tweakadv_len_bluetooth = E_SIZE(TWEAKADV_BLUETOOTH_ELEMENTS),
    tweakadv_off_system = tweakadv_off_bluetooth + tweakadv_len_bluetooth,
    tweakadv_len_system = E_SIZE(TWEAKADV_SYSTEM_ELEMENTS),
    tweakadv_off_confirmations = tweakadv_off_system + tweakadv_len_system,
    tweakadv_len_confirmations = E_SIZE(TWEAKADV_CONFIRMATIONS_ELEMENTS),
};
#undef TWEAKADV

#define TWEAKADV(NAME, UDATA) static int NAME##_original;
TWEAKADV_ELEMENTS
#undef TWEAKADV

static int any_tweakadv_modified(void) {
#define TWEAKADV(NAME, UDATA)                                                                                          \
    if (lv_dropdown_get_selected(ui_dro_##NAME##_tweakadv) != NAME##_original) return 1;
    TWEAKADV_ELEMENTS
#undef TWEAKADV
    return 0;
}

#define SWAP_FILE        "/opt/muswap"
#define SWAP_STEP_MB     128
#define SWAP_VALUE_COUNT 9

static int swapfile_count = SWAP_VALUE_COUNT;

static int swapfile_option_count(void) {
    struct statvfs fs;
    if (statvfs("/opt", &fs) != 0) return SWAP_VALUE_COUNT;

    long long room = (long long) fs.f_bavail * (long long) fs.f_frsize;

    struct stat st;
    if (stat(SWAP_FILE, &st) == 0) room += (long long) st.st_size;

    room -= (long long) read_line_int_from(CONF_CONFIG_PATH "system/swap_reserve", 256) * 1048576LL;

    long long steps = room / ((long long) SWAP_STEP_MB * 1048576LL);
    if (steps < 0) steps = 0;
    if (steps > SWAP_VALUE_COUNT - 1) steps = SWAP_VALUE_COUNT - 1;

    return (int) steps + 1;
}

static void show_help(void) {
    if (list_frame_focused()) {
        list_frame_help();

        return;
    }

    const struct help_msg help_messages[] = {
#define TWEAKADV(NAME, UDATA) {UDATA, lang.muxtweakadv.help.NAME},
        TWEAKADV_ELEMENTS
#undef TWEAKADV
    };

    gen_help(current_item_index, help_messages, A_SIZE(help_messages), ui_group, items);
}

static void init_dropdown_settings(void) {
#define TWEAKADV(NAME, UDATA) NAME##_original = lv_dropdown_get_selected(ui_dro_##NAME##_tweakadv);
    TWEAKADV_ELEMENTS
#undef TWEAKADV
}

static void restore_tweak_options(void) {
#define TWEAKADV(NAME, UDATA) lv_dropdown_set_selected(ui_dro_##NAME##_tweakadv, config.settings.advanced.NAME);
    TWEAKADV_ELEMENTS
#undef TWEAKADV

    lv_dropdown_set_selected(ui_dro_second_part_tweakadv, device.storage.sdcard.partition - 1);
    lv_dropdown_set_selected(ui_dro_usb_part_tweakadv, device.storage.usb.partition - 1);
    lv_dropdown_set_selected(ui_dro_inc_bright_tweakadv, config.settings.advanced.inc_bright - 1);
    lv_dropdown_set_selected(ui_dro_inc_volume_tweakadv, config.settings.advanced.inc_volume - 1);
    lv_dropdown_set_selected(ui_dro_bt_scan_timeout_tweakadv, config.settings.advanced.bt_scan_timeout / 5 - 1);
    lv_dropdown_set_selected(ui_dro_remember_section_tweakadv, config.settings.advanced.remember_section);
    lv_dropdown_set_selected(ui_dro_usb_function_tweakadv, config.settings.advanced.usb_function);

    map_drop_down_to_index(ui_dro_accelerate_tweakadv, config.settings.advanced.accelerate, accelerate_values, 17, 6);
    map_drop_down_to_index(
        ui_dro_repeat_delay_tweakadv, config.settings.advanced.repeat_delay, repeat_delay_values, 33, 13
    );
    map_drop_down_to_index(
        ui_dro_swapfile_tweakadv, config.settings.advanced.swapfile, swap_values, swapfile_count,
        config.settings.advanced.swapfile > 0 ? swapfile_count - 1 : 0
    );
    map_drop_down_to_index(
        ui_dro_zramfile_tweakadv, config.settings.advanced.zramfile, swap_values, SWAP_VALUE_COUNT, 0
    );
    map_drop_down_to_index(
        ui_dro_rumble_strength_tweakadv, config.settings.advanced.rumble_strength, rumble_strength_values, 21, 20
    );
}

static void normalise_overdrive(const int overdrive_old, const int overdrive_new) {
    if (overdrive_old && !overdrive_new) {
        const int current = read_line_int_from(CONF_CONFIG_PATH "settings/general/volume", 1);

        if (current > 100) {
            const int new_volume = current * 100 / 200;

            write_text_to_file_atomic(CONF_CONFIG_PATH "settings/general/volume", INT, new_volume);
            set_setting_value("audio", new_volume, 0);
        }
    }
}

static void save_tweak_options(void) {
    int is_modified = 0;
    int save_failed = 0;

    CHECK_AND_SAVE_STD(tweakadv, stick_nav, "settings/advanced/sticknav", INT, 0);
    CHECK_AND_SAVE_STD(tweakadv, volume, "settings/advanced/volume", INT, 0);
    CHECK_AND_SAVE_STD(tweakadv, brightness, "settings/advanced/brightness", INT, 0);
    CHECK_AND_SAVE_STD(tweakadv, thermal, "settings/advanced/thermal", INT, 0);
    CHECK_AND_SAVE_STD(tweakadv, led, "settings/advanced/led", INT, 0);
    CHECK_AND_SAVE_STD(tweakadv, retro_wait, "settings/advanced/retrowait", INT, 0);
    CHECK_AND_SAVE_STD(tweakadv, retro_cache, "settings/advanced/retrocache", INT, 0);
    CHECK_AND_SAVE_STD(tweakadv, activity, "settings/advanced/activity", INT, 0);
    CHECK_AND_SAVE_STD(tweakadv, verbose, "settings/advanced/verbose", INT, 0);
    CHECK_AND_SAVE_STD(tweakadv, perf_counters, "settings/advanced/perf_counters", INT, 0);

    do {
        const int debuglog_current = lv_dropdown_get_selected(ui_dro_debug_log_tweakadv);
        if (debuglog_current != debug_log_original) {
            is_modified++;
            if (!write_text_to_file(DEBUG_FILE, "w", INT, debuglog_current)) save_failed++;
            nop_debug_mode();
        }
    } while (0);

    CHECK_AND_SAVE_STD(tweakadv, rumble, "settings/advanced/rumble", INT, 0);
    CHECK_AND_SAVE_STD(tweakadv, user_init, "settings/advanced/user_init", INT, 0);
    CHECK_AND_SAVE_STD(tweakadv, dpad_swap, "settings/advanced/dpad_swap", INT, 0);
    CHECK_AND_SAVE_DEV_VAL(tweakadv, rumble_strength, "board/strength", INT, rumble_strength_values);
    CHECK_AND_SAVE_STD(tweakadv, lid_switch, "settings/advanced/lidswitch", INT, 0);
    CHECK_AND_SAVE_STD(tweakadv, disp_suspend, "settings/advanced/disp_suspend", INT, 0);
    CHECK_AND_SAVE_STD(tweakadv, stage_overlay, "settings/advanced/stage_overlay", INT, 0);
    CHECK_AND_SAVE_STD(tweakadv, hw_render_effects, "settings/advanced/hw_render_effects", INT, 0);
    CHECK_AND_SAVE_STD(tweakadv, hardware_scaler, "settings/advanced/hardware_scaler", INT, 0);
    CHECK_AND_SAVE_STD(tweakadv, max_gpu, "settings/advanced/maxgpu", INT, 0);
    CHECK_AND_SAVE_STD(tweakadv, double_buffer, "settings/advanced/double_buffer", INT, 0);
    CHECK_AND_SAVE_STD(tweakadv, audio_ready, "settings/advanced/audio_ready", INT, 0);
    CHECK_AND_SAVE_STD(tweakadv, audio_swap, "settings/advanced/audio_swap", INT, 0);
    CHECK_AND_SAVE_STD(tweakadv, audio_suspend, "settings/advanced/audio_suspend", INT, 0);
    CHECK_AND_SAVE_STD(tweakadv, raw_bluetooth, "settings/advanced/bt_raw", INT, 0);

    do {
        const int bt_scan_current = lv_dropdown_get_selected(ui_dro_bt_scan_timeout_tweakadv);
        if (bt_scan_current != bt_scan_timeout_original) {
            is_modified++;
            if (!write_text_to_file(
                    CONF_CONFIG_PATH "settings/advanced/bt_scan_timeout", "w", INT, (bt_scan_current + 1) * 5
                ))
                save_failed++;
        }
    } while (0);

    CHECK_AND_SAVE_STD(tweakadv, remember_section, "settings/advanced/remember_section", INT, 0);
    CHECK_AND_SAVE_STD(tweakadv, extra_cores, "settings/advanced/extracores", INT, 0);
    CHECK_AND_SAVE_STD(tweakadv, optimised, "settings/advanced/optimised", INT, 0);
    CHECK_AND_SAVE_STD(tweakadv, trust_modify, "settings/advanced/trust_modify", INT, 0);
    CHECK_AND_SAVE_STD(tweakadv, trust_power, "settings/advanced/trust_power", INT, 0);
    CHECK_AND_SAVE_STD(tweakadv, trust_remove, "settings/advanced/trust_remove", INT, 0);
    CHECK_AND_SAVE_STD(tweakadv, usb_function, "settings/advanced/usb_function", INT, 0);
    CHECK_AND_SAVE_STD(tweakadv, box_art_pad_div, "settings/advanced/boxartpaddiv", INT, 0);

    CHECK_AND_SAVE_DEV(tweakadv, second_part, "storage/sdcard/num", INT, 1);
    CHECK_AND_SAVE_DEV(tweakadv, usb_part, "storage/usb/num", INT, 1);
    CHECK_AND_SAVE_STD(tweakadv, inc_bright, "settings/advanced/incbright", INT, 1);
    CHECK_AND_SAVE_STD(tweakadv, inc_volume, "settings/advanced/incvolume", INT, 1);

    do {
        const int overdrive_current = lv_dropdown_get_selected(ui_dro_overdrive_tweakadv);
        if (overdrive_current != overdrive_original) {
            is_modified++;
            if (!write_text_to_file_atomic(CONF_CONFIG_PATH "settings/advanced/overdrive", INT, overdrive_current))
                save_failed++;
            normalise_overdrive(overdrive_original, overdrive_current);
        }
    } while (0);

    CHECK_AND_SAVE_MAP(tweakadv, accelerate, "settings/advanced/accelerate", accelerate_values, 17, 6);
    CHECK_AND_SAVE_MAP(tweakadv, repeat_delay, "settings/advanced/repeat_delay", repeat_delay_values, 33, 13);
    CHECK_AND_SAVE_MAP(tweakadv, swapfile, "settings/advanced/swapfile", swap_values, swapfile_count, 0);
    CHECK_AND_SAVE_MAP(tweakadv, zramfile, "settings/advanced/zramfile", swap_values, SWAP_VALUE_COUNT, 0);

    if (is_modified > 0) run_tweak_script(lang.generic.saving);

    REPORT_SAVE_FAILURE();
}

static void init_navigation_group(void) {
    static lv_obj_t *ui_objects[ui_count_dynamic];
    static lv_obj_t *ui_objects_value[ui_count_dynamic];
    static lv_obj_t *ui_objects_glyph[ui_count_dynamic];
    static lv_obj_t *ui_objects_panel[ui_count_dynamic];

    char *sticknav_options[] = {
        lang.muxtweakadv.sticknav.dpad,    lang.muxtweakadv.sticknav.ls,      lang.muxtweakadv.sticknav.rs,
        lang.muxtweakadv.sticknav.dpad_ls, lang.muxtweakadv.sticknav.dpad_rs, lang.muxtweakadv.sticknav.dpad_ls_rs,
        lang.muxtweakadv.sticknav.ls_rs,
    };

    char *volume_options[] = {
        lang.generic.previous, lang.muxtweakadv.volume.silent, lang.muxtweakadv.volume.soft,
        lang.muxtweakadv.volume.loud
    };

    char *brightness_options[] = {
        lang.generic.previous, lang.muxtweakadv.brightness.low, lang.muxtweakadv.brightness.medium,
        lang.muxtweakadv.brightness.high
    };

    char *rumble_options[] = {lang.generic.disabled,       lang.muxtweakadv.rumble.st,   lang.muxtweakadv.rumble.sh,
                              lang.muxtweakadv.rumble.sl,  lang.muxtweakadv.rumble.stsh, lang.muxtweakadv.rumble.stsl,
                              lang.muxtweakadv.rumble.shsl};

    char *led_options[] = {
        lang.muxtweakadv.ledmenu, lang.muxtweakadv.ledon, lang.muxtweakadv.ledgame, lang.muxtweakadv.ledoff
    };
    char *usb_functions[] = {lang.generic.disabled, lang.muxtweakadv.adb, lang.muxtweakadv.mtp};

    INIT_OPTION_ITEM(-1, tweakadv, accelerate, lang.muxtweakadv.accelerate, "accelerate", NULL, 0);
    INIT_OPTION_ITEM(-1, tweakadv, repeat_delay, lang.muxtweakadv.repeatdelay, "repeat", NULL, 0);
    INIT_OPTION_ITEM(-1, tweakadv, stick_nav, lang.muxtweakadv.sticknav.title, "sticknav", sticknav_options, 7);
    INIT_OPTION_ITEM(-1, tweakadv, dpad_swap, lang.muxtweakadv.dpadswap, "dpadswap", disabled_enabled, 2);
    INIT_OPTION_ITEM(-1, tweakadv, rumble_strength, lang.muxtweakadv.rumble_strength, "rumble", NULL, 0);
    INIT_OPTION_ITEM(-1, tweakadv, brightness, lang.muxtweakadv.brightness.title, "brightness", brightness_options, 4);
    INIT_OPTION_ITEM(-1, tweakadv, inc_bright, lang.muxtweakadv.incbright, "incbright", NULL, 0);
    INIT_OPTION_ITEM(-1, tweakadv, disp_suspend, lang.muxtweakadv.dispsuspend, "dispsuspend", disabled_enabled, 2);
    INIT_OPTION_ITEM(-1, tweakadv, lid_switch, lang.muxtweakadv.lidswitch, "lidswitch", disabled_enabled, 2);
    INIT_OPTION_ITEM(-1, tweakadv, stage_overlay, lang.muxtweakadv.stageoverlay, "stageoverlay", disabled_enabled, 2);
    INIT_OPTION_ITEM(-1, tweakadv, hw_render_effects, lang.muxtweakadv.hwrendereffects, "shader", disabled_enabled, 2);
    INIT_OPTION_ITEM(-1, tweakadv, hardware_scaler, lang.muxtweakadv.hardwarescaler, "hwscaler", disabled_enabled, 2);
    INIT_OPTION_ITEM(-1, tweakadv, box_art_pad_div, lang.muxtweakadv.box_art_pad_div, "boxartpaddiv", NULL, 0);
    INIT_OPTION_ITEM(-1, tweakadv, volume, lang.muxtweakadv.volume.title, "volume", volume_options, 4);
    INIT_OPTION_ITEM(-1, tweakadv, inc_volume, lang.muxtweakadv.incvolume, "incvolume", NULL, 0);
    INIT_OPTION_ITEM(-1, tweakadv, audio_ready, lang.muxtweakadv.audioready, "audioready", disabled_enabled, 2);
    INIT_OPTION_ITEM(-1, tweakadv, audio_swap, lang.muxtweakadv.audioswap, "audioswap", disabled_enabled, 2);
    INIT_OPTION_ITEM(-1, tweakadv, audio_suspend, lang.muxtweakadv.audiosuspend, "audiosuspend", disabled_enabled, 2);
    INIT_OPTION_ITEM(-1, tweakadv, overdrive, lang.muxtweakadv.overdrive, "overdrive", disabled_enabled, 2);
    INIT_OPTION_ITEM(-1, tweakadv, thermal, lang.muxtweakadv.thermal, "thermal", disabled_enabled, 2);
    INIT_OPTION_ITEM(-1, tweakadv, max_gpu, lang.muxtweakadv.maxgpu, "maxgpu", disabled_enabled, 2);
    INIT_OPTION_ITEM(-1, tweakadv, double_buffer, lang.muxtweakadv.doublebuffer, "doublebuffer", disabled_enabled, 2);
    INIT_OPTION_ITEM(-1, tweakadv, swapfile, lang.muxtweakadv.swapfile, "swapfile", NULL, 0);
    INIT_OPTION_ITEM(-1, tweakadv, zramfile, lang.muxtweakadv.zramfile, "zramfile", NULL, 0);
    INIT_OPTION_ITEM(-1, tweakadv, perf_counters, lang.muxtweakadv.perfcounters, "perfcounters", disabled_enabled, 2);
    INIT_OPTION_ITEM(-1, tweakadv, second_part, lang.muxtweakadv.secondpart, "secondpart", NULL, 0);
    INIT_OPTION_ITEM(-1, tweakadv, usb_part, lang.muxtweakadv.usbpart, "usbpart", NULL, 0);
    INIT_OPTION_ITEM(-1, tweakadv, usb_function, lang.muxtweakadv.usbfunction, "usbfunction", usb_functions, 3);
    INIT_OPTION_ITEM(-1, tweakadv, retro_wait, lang.muxtweakadv.retrowait, "retrowait", disabled_enabled, 2);
    INIT_OPTION_ITEM(-1, tweakadv, retro_cache, lang.muxtweakadv.retrocache, "retrocache", disabled_enabled, 2);
    INIT_OPTION_ITEM(-1, tweakadv, bt_scan_timeout, lang.muxtweakadv.btscantimeout, "btscan", NULL, 0);
    INIT_OPTION_ITEM(-1, tweakadv, raw_bluetooth, lang.muxtweakadv.rawbluetooth, "bluetooth", disabled_enabled, 2);
    INIT_OPTION_ITEM(-1, tweakadv, led, lang.muxtweakadv.led, "led", led_options, 4);
    INIT_OPTION_ITEM(-1, tweakadv, rumble, lang.muxtweakadv.rumble.title, "rumble", rumble_options, 7);
    INIT_OPTION_ITEM(-1, tweakadv, activity, lang.muxtweakadv.activity, "activity", disabled_enabled, 2);
    INIT_OPTION_ITEM(-1, tweakadv, verbose, lang.muxtweakadv.verbose, "verbose", disabled_enabled, 2);
    INIT_OPTION_ITEM(-1, tweakadv, debug_log, lang.muxtweakadv.debuglog, "debuglog", debug_log_mode, 3);
    INIT_OPTION_ITEM(-1, tweakadv, user_init, lang.muxtweakadv.userinit, "userinit", disabled_enabled, 2);
    INIT_OPTION_ITEM(
        -1, tweakadv, remember_section, lang.muxtweakadv.remembersection, "remembersection", disabled_enabled, 2
    );
    INIT_OPTION_ITEM(-1, tweakadv, extra_cores, lang.muxtweakadv.extracores, "extracores", disabled_enabled, 2);
    INIT_OPTION_ITEM(-1, tweakadv, optimised, lang.muxtweakadv.optimised, "optimised", disabled_enabled, 2);
    INIT_OPTION_ITEM(-1, tweakadv, trust_modify, lang.muxtweakadv.trustmodify, "trustmodify", disabled_enabled, 2);
    INIT_OPTION_ITEM(-1, tweakadv, trust_power, lang.muxtweakadv.trustpower, "trustpower", disabled_enabled, 2);
    INIT_OPTION_ITEM(-1, tweakadv, trust_remove, lang.muxtweakadv.trustremove, "trustremove", disabled_enabled, 2);

    char pad_div_values[MAX_BUFFER_SIZE];
    snprintf(pad_div_values, sizeof(pad_div_values), "50\n100\n200\n400\n600\n800");
    apply_theme_list_drop_down(
        &theme, ui_lbl_box_art_pad_div_tweakadv, ui_dro_box_art_pad_div_tweakadv, pad_div_values
    );

    char *accelerate_values = generate_number_string(16, 256, 16, lang.generic.disabled, NULL, NULL, 0);
    apply_theme_list_drop_down(&theme, ui_lbl_accelerate_tweakadv, ui_dro_accelerate_tweakadv, accelerate_values);
    free(accelerate_values);

    char *repeat_delay_values = generate_number_string(16, 512, 16, lang.generic.disabled, NULL, NULL, 0);
    apply_theme_list_drop_down(&theme, ui_lbl_repeat_delay_tweakadv, ui_dro_repeat_delay_tweakadv, repeat_delay_values);
    free(repeat_delay_values);

    swapfile_count = swapfile_option_count();
    char *swapfile_values = swapfile_count > 1 ? generate_number_string(
                                                     SWAP_STEP_MB, (swapfile_count - 1) * SWAP_STEP_MB, SWAP_STEP_MB,
                                                     lang.generic.disabled, NULL, NULL, 0
                                                 )
                                               : strdup(lang.generic.disabled);
    apply_theme_list_drop_down(&theme, ui_lbl_swapfile_tweakadv, ui_dro_swapfile_tweakadv, swapfile_values);
    free(swapfile_values);

    char *zram_values = generate_number_string(
        SWAP_STEP_MB, (SWAP_VALUE_COUNT - 1) * SWAP_STEP_MB, SWAP_STEP_MB, lang.generic.disabled, NULL, NULL, 0
    );
    apply_theme_list_drop_down(&theme, ui_lbl_zramfile_tweakadv, ui_dro_zramfile_tweakadv, zram_values);
    free(zram_values);

    char *partition_values = generate_number_string(1, 128, 1, NULL, NULL, NULL, 0);
    apply_theme_list_drop_down(&theme, ui_lbl_second_part_tweakadv, ui_dro_second_part_tweakadv, partition_values);
    apply_theme_list_drop_down(&theme, ui_lbl_usb_part_tweakadv, ui_dro_usb_part_tweakadv, partition_values);
    free(partition_values);

    char *increment_values = generate_number_string(1, 32, 1, NULL, NULL, NULL, 0);
    apply_theme_list_drop_down(&theme, ui_lbl_inc_bright_tweakadv, ui_dro_inc_bright_tweakadv, increment_values);
    apply_theme_list_drop_down(&theme, ui_lbl_inc_volume_tweakadv, ui_dro_inc_volume_tweakadv, increment_values);
    free(increment_values);

    char *rumble_strength_options = generate_number_string(0, 100, 5, NULL, "%", NULL, 1);
    apply_theme_list_drop_down(
        &theme, ui_lbl_rumble_strength_tweakadv, ui_dro_rumble_strength_tweakadv, rumble_strength_options
    );
    free(rumble_strength_options);

    char bt_scan_seconds[MAX_BUFFER_SIZE];
    snprintf(bt_scan_seconds, sizeof(bt_scan_seconds), " %s", lang.muxtweakadv.seconds);

    char *bt_scan_timeout_values = generate_number_string(5, 30, 5, NULL, bt_scan_seconds, NULL, 1);
    apply_theme_list_drop_down(
        &theme, ui_lbl_bt_scan_timeout_tweakadv, ui_dro_bt_scan_timeout_tweakadv, bt_scan_timeout_values
    );
    free(bt_scan_timeout_values);

    reset_ui_groups();

    if (access(device.board.led, W_OK) != 0) HIDE_OPTION_ITEM(tweakadv, led);
    if (!device.board.has_network) HIDE_OPTION_ITEM(tweakadv, retro_wait);
    if (!device.board.has_lid) HIDE_OPTION_ITEM(tweakadv, lid_switch);
    if (!device.board.has_stick) HIDE_OPTION_ITEM(tweakadv, stick_nav);
    if (!device.board.rumble[0]) HIDE_OPTION_ITEM(tweakadv, rumble_strength);
    if (!capable(cap_retroarch)) {
        HIDE_OPTION_ITEM(tweakadv, retro_wait);
        HIDE_OPTION_ITEM(tweakadv, retro_cache);
    }
    if (!capable(cap_stage_overlay)) HIDE_OPTION_ITEM(tweakadv, stage_overlay);
    if (!capable(cap_colour_filter) && !capable(cap_shader)) HIDE_OPTION_ITEM(tweakadv, hw_render_effects);
    if (!device.screen.hardware_scaler) HIDE_OPTION_ITEM(tweakadv, hardware_scaler);
    if (!capable(cap_extra_cores)) HIDE_OPTION_ITEM(tweakadv, extra_cores);
    if (!capable(cap_hook)) HIDE_OPTION_ITEM(tweakadv, user_init);
    if (!device.board.has_bluetooth) {
        HIDE_OPTION_ITEM(tweakadv, bt_scan_timeout);
        HIDE_OPTION_ITEM(tweakadv, raw_bluetooth);
    }

    // Removal of verbose messages due to changes to muxterm not playing ball
    HIDE_OPTION_ITEM(tweakadv, verbose);

    if (!device.gpu.max_path[0]) HIDE_OPTION_ITEM(tweakadv, max_gpu);

    list_frame frames[] = {
        {lang.muxtweakadv.section.input, tweakadv_off_input, tweakadv_len_input},
        {lang.muxtweakadv.section.display, tweakadv_off_display, tweakadv_len_display},
        {lang.muxtweakadv.section.audio, tweakadv_off_audio, tweakadv_len_audio},
        {lang.muxtweakadv.section.performance, tweakadv_off_performance, tweakadv_len_performance},
        {lang.muxtweakadv.section.storage, tweakadv_off_storage, tweakadv_len_storage},
        {lang.muxtweakadv.section.retroarch, tweakadv_off_retroarch, tweakadv_len_retroarch},
        {lang.muxtweakadv.section.bluetooth, tweakadv_off_bluetooth, tweakadv_len_bluetooth},
        {lang.muxtweakadv.section.system, tweakadv_off_system, tweakadv_len_system},
        {lang.muxtweakadv.section.confirmations, tweakadv_off_confirmations, tweakadv_len_confirmations},
    };

    int frame_count = 0;
    for (size_t i = 0; i < A_SIZE(frames); i++) {
        if (frames[i].first == tweakadv_off_bluetooth && !device.board.has_bluetooth) continue;
        if (frames[i].first == tweakadv_off_retroarch && !capable(cap_retroarch)) continue;
        frames[frame_count++] = frames[i];
    }

    list_frame_init(
        &theme, ui_pnl_content, frames, frame_count, ui_objects_panel, ui_objects, ui_objects_glyph, ui_objects_value,
        ui_count_dynamic
    );

    gen_step_movement(list_frame_restore(), +1, 2, 0, 1);
}

static void handle_frame_prev(void) {
    if (msgbox_active || dialogue_active(&save_dlg)) return;

    if (list_frame_move(-1)) {
        play_sound(snd_option);
    }
}

static void handle_frame_next(void) {
    if (msgbox_active || dialogue_active(&save_dlg)) return;

    if (list_frame_move(+1)) {
        play_sound(snd_option);
    }
}

static void handle_option_prev(void) {
    if (msgbox_active || block_input) return;

    if (dialogue_active(&save_dlg)) {
        if (swap_axis) {
            dialogue_navigate(&save_dlg, &theme, -1);
            play_sound(snd_navigate);
        }
        return;
    }

    if (list_frame_focused()) {
        if (list_frame_move(-1)) {
            play_sound(snd_option);
        }

        return;
    }

    move_option(lv_group_get_focused(ui_group_value), -1);
}

static void handle_option_next(void) {
    if (msgbox_active || block_input) return;

    if (dialogue_active(&save_dlg)) {
        if (swap_axis) {
            dialogue_navigate(&save_dlg, &theme, +1);
            play_sound(snd_navigate);
        }
        return;
    }

    if (list_frame_focused()) {
        if (list_frame_move(+1)) {
            play_sound(snd_option);
        }

        return;
    }

    move_option(lv_group_get_focused(ui_group_value), +1);
}

static void handle_a(void) {
    if (hold_call) return;

    if (dialogue_active(&save_dlg)) {
        const mux_unsaved_opt opt = (mux_unsaved_opt) save_dlg.selected;
        dialogue_dismiss(&save_dlg);

        if (opt == mux_unsaved_save) save_tweak_options();

        list_frame_remember_section();
        write_text_to_file(MUOS_PDI_LOAD, "w", CHAR, "general");

        mux_input_stop();

        return;
    }

    if (msgbox_active) return;

    handle_option_next();
}

static void handle_x(void) {
    orientation_handle_skip();
}

static void handle_b(void) {
    if (hold_call) return;

    if (dialogue_active(&save_dlg)) {
        dialogue_mark_cancelled(&save_dlg);
        dialogue_dismiss(&save_dlg);
        return;
    }

    if (msgbox_active) {
        handle_msgbox_dismiss();
        return;
    }

    if (!config.settings.advanced.trust_modify && any_tweakadv_modified()) {
        dialogue_open(&save_dlg, &theme);
        return;
    }

    play_sound(snd_back);
    save_tweak_options();
    list_frame_remember_section();
    write_text_to_file(MUOS_PDI_LOAD, "w", CHAR, "general");

    mux_input_stop();
}

static void handle_dpad_up(void) {
    if (dialogue_active(&save_dlg)) {
        if (!swap_axis) {
            dialogue_navigate(&save_dlg, &theme, -1);
            play_sound(snd_navigate);
        }
        return;
    }

    handle_list_nav_up();
}

static void handle_dpad_down(void) {
    if (dialogue_active(&save_dlg)) {
        if (!swap_axis) {
            dialogue_navigate(&save_dlg, &theme, +1);
            play_sound(snd_navigate);
        }
        return;
    }

    handle_list_nav_down();
}

static void handle_dpad_up_hold(void) {
    if (dialogue_active(&save_dlg)) return;

    handle_list_nav_up_hold();
}

static void handle_dpad_down_hold(void) {
    if (dialogue_active(&save_dlg)) return;

    handle_list_nav_down_hold();
}

static void handle_help(void) {
    if (msgbox_active || progress_onscreen != -1 || !ui_count_static || hold_call || dialogue_active(&save_dlg)) return;

    play_sound(snd_info_open);
    show_help();
}

static void init_elements(void) {
    header_and_footer_setup();

    setup_nav((struct nav_bar[]) {{ui_lbl_nav_lr_glyph, "", 0},
                                  {ui_lbl_nav_lr, lang.generic.change, 0},
                                  {ui_lbl_nav_b_glyph, "", 0},
                                  {ui_lbl_nav_b, lang.generic.back, 0},
                                  {NULL, NULL, 0}});

#define TWEAKADV(NAME, UDATA) lv_obj_set_user_data(ui_lbl_##NAME##_tweakadv, UDATA);
    TWEAKADV_ELEMENTS
#undef TWEAKADV

    overlay_display();
}

int muxtweakadv_main(void) {
    init_module(__func__);
    init_theme(1, 0);

    init_ui_common_screen(&theme, &device, &lang, lang.muxtweakgen.advanced);
    init_muxtweakadv(ui_pnl_content);

    lv_obj_set_user_data(ui_screen, mux_module);
    lv_label_set_text(ui_lbl_datetime, get_datetime());

    load_wallpaper(ui_screen, NULL, ui_img_wall, wall_general);

    init_fonts();
    init_navigation_group();
    init_elements();

    restore_tweak_options();
    init_dropdown_settings();

    dialogue_init_unsaved(
        &save_dlg, &theme, ui_screen, lang.generic.unsaved, NULL, lang.generic.save, lang.generic.discard,
        lang.generic.select, lang.generic.cancel
    );
    init_timer(ui_gen_refresh_task, NULL);

    mux_input_options input_opts = {
        .swap_axis = theme.misc.navigation_type == 1,
        .press_handler =
            {
                [mux_input_a] = handle_a,
                [mux_input_b] = handle_b,
                [mux_input_x] = handle_x,
                [mux_input_dpad_left] = handle_option_prev,
                [mux_input_dpad_right] = handle_option_next,
                [mux_input_dpad_up] = handle_dpad_up,
                [mux_input_dpad_down] = handle_dpad_down,
                [mux_input_l1] = handle_frame_prev,
                [mux_input_r1] = handle_frame_next,
            },
        .release_handler =
            {
                [mux_input_menu] = handle_help,
            },
        .hold_handler = {
            [mux_input_dpad_left] = handle_option_prev,
            [mux_input_dpad_right] = handle_option_next,
            [mux_input_dpad_up] = handle_dpad_up_hold,
            [mux_input_dpad_down] = handle_dpad_down_hold,
            [mux_input_l1] = handle_frame_prev,
            [mux_input_r1] = handle_frame_next,
        }
    };

    list_nav_set_callbacks(list_nav_cb_prev_nowrap, list_nav_cb_next_nowrap);
    init_input(&input_opts, 1);
    orientation_introduce(mux_module, lang.muxtweakgen.advanced, lang.muxtweakadv.overview);

    mux_input_task(&input_opts);

    return 0;
}
