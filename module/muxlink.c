#include "muxshare.h"
#include <common/ui/orientation.h>
#include "ui/ui_muxlink.h"

#define LINK(NAME, UDATA) 1,
enum { ui_count_dynamic = E_SIZE(LINK_ELEMENTS) };
#undef LINK

#define LINK_STATE_FILE RUN_PATH "network/link"
#define LINK_FIELD_MAX  64

static lv_obj_t *ui_objects[ui_count_dynamic];
static lv_obj_t *ui_objects_value[ui_count_dynamic];
static lv_obj_t *ui_objects_glyph[ui_count_dynamic];
static lv_obj_t *ui_objects_panel[ui_count_dynamic];

struct link_report {
    char status[LINK_FIELD_MAX];
    char cable[LINK_FIELD_MAX];
    char interface[LINK_FIELD_MAX];
    char address[LINK_FIELD_MAX];
    char mac[LINK_FIELD_MAX];
    char peer_address[LINK_FIELD_MAX];
    char peer_mac[LINK_FIELD_MAX];
};

static struct link_report report;
static int details_visible = -1;
static int cable_row = 0;
static int cable_nav = -1;

static void store_field(const char *key, const char *value) {
    struct {
        const char *key;
        char *target;
    } fields[] = {
        {"status", report.status},     {"cable", report.cable}, {"interface", report.interface},
        {"address", report.address},   {"mac", report.mac},     {"peer_address", report.peer_address},
        {"peer_mac", report.peer_mac},
    };

    for (size_t i = 0; i < A_SIZE(fields); i++) {
        if (strcmp(key, fields[i].key) != 0) continue;
        snprintf(fields[i].target, LINK_FIELD_MAX, "%s", value);
        return;
    }
}

static void read_link_report(void) {
    memset(&report, 0, sizeof(report));

    FILE *file = fopen(LINK_STATE_FILE, "r");
    if (!file) return;

    char line[160];
    while (fgets(line, sizeof(line), file)) {
        char *separator = strchr(line, '=');
        if (!separator) continue;

        *separator = '\0';
        char *value = separator + 1;
        value[strcspn(value, "\r\n")] = '\0';

        store_field(line, value);
    }

    fclose(file);
}

static int cable_supported(void) {
    return report.cable[0] && strcmp(report.cable, "unsupported") != 0;
}

static int cable_active(void) {
    return config.settings.network.usb_cable && cable_supported() && strcmp(report.cable, "off") != 0
           && strcmp(report.cable, "failed") != 0;
}

static const char *status_label(void) {
    if (strcmp(report.status, "paired") == 0) return lang.muxlink.status_paired;
    if (strcmp(report.status, "waiting") == 0) return lang.muxlink.status_waiting;
    if (strcmp(report.status, "unplugged") == 0 || cable_active()) return lang.muxlink.status_unplugged;

    return lang.muxlink.status_absent;
}

static const char *cable_label(void) {
    if (!config.settings.network.usb_cable) return lang.generic.disabled;
    if (strcmp(report.cable, "waiting") == 0) return lang.muxlink.cable_waiting;
    if (strcmp(report.cable, "device") == 0 || strcmp(report.cable, "host") == 0) return lang.muxlink.cable_connected;
    if (strcmp(report.cable, "failed") == 0) return lang.muxlink.cable_failed;

    return lang.generic.enabled;
}

static const char *field_or_dash(const char *value) {
    return value[0] && strcmp(value, "-") != 0 ? value : lang.generic.unknown;
}

static void set_value(lv_obj_t *value, const char *text) {
    if (strcmp(lv_label_get_text(value), text) == 0) return;
    lv_label_set_text(value, text);
}

static int cable_focused(void) {
    return cable_row && lv_group_get_focused(ui_group) == ui_lbl_usb_cable_link;
}

static void refresh_nav(void) {
    const int focused = cable_focused();
    if (focused == cable_nav) return;
    cable_nav = focused;

    nav_show_lr(focused);
    if (focused)
        setup_nav((struct nav_bar[]) {{ui_lbl_nav_lr_glyph, "", 0},
                                      {ui_lbl_nav_lr, lang.generic.change, 0},
                                      {ui_lbl_nav_b_glyph, "", 0},
                                      {ui_lbl_nav_b, lang.generic.back, 0},
                                      {NULL, NULL, 0}});
    else
        setup_nav(
            (struct nav_bar[]) {{ui_lbl_nav_b_glyph, "", 0}, {ui_lbl_nav_b, lang.generic.back, 0}, {NULL, NULL, 0}}
        );
}

static void set_details_visible(const int visible) {
    if (details_visible == visible) return;

    if (visible) {
        SHOW_VALUE_ITEM(link, address);
        SHOW_VALUE_ITEM(link, mac);
        SHOW_VALUE_ITEM(link, peer_address);
        SHOW_VALUE_ITEM(link, peer_mac);
    } else {
        HIDE_VALUE_ITEM(link, address);
        HIDE_VALUE_ITEM(link, mac);
        HIDE_VALUE_ITEM(link, peer_address);
        HIDE_VALUE_ITEM(link, peer_mac);
    }

    details_visible = visible;
    if (current_item_index >= ui_count_static) {
        current_item_index = 0;
        lv_group_focus_obj(ui_objects[0]);
        lv_group_focus_obj(ui_objects_value[0]);
        lv_group_focus_obj(ui_objects_glyph[0]);
        lv_group_focus_obj(ui_objects_panel[0]);
    }

    lv_obj_update_layout(ui_pnl_content);
    nav_refresh_list_overflow(ui_pnl_content);
    nav_moved = 1;
}

static void refresh_values(void) {
    read_link_report();

    const int paired = strcmp(report.status, "paired") == 0;
    const int interface_available = paired || strcmp(report.status, "waiting") == 0;

    set_details_visible(paired);
    if (cable_row) set_value(ui_val_usb_cable_link, cable_label());
    set_value(ui_val_status_link, status_label());
    set_value(
        ui_val_interface_link, interface_available ? field_or_dash(report.interface) : lang.muxlink.connection_none
    );
    if (paired) {
        set_value(ui_val_address_link, field_or_dash(report.address));
        set_value(ui_val_mac_link, field_or_dash(report.mac));
        set_value(ui_val_peer_address_link, field_or_dash(report.peer_address));
        set_value(ui_val_peer_mac_link, field_or_dash(report.peer_mac));
    }
}

static void toggle_cable(void) {
    if (!cable_focused() || hold_call || msgbox_active) return;

    const int16_t next = config.settings.network.usb_cable ? 0 : 1;
    if (!write_text_to_file_atomic(CONF_CONFIG_PATH "settings/network/usb_cable", INT, next)) {
        play_sound(snd_error);
        return;
    }

    config.settings.network.usb_cable = next;
    play_sound(snd_option);
    refresh_values();
}

static void leave_module(void) {
    write_text_to_file(MUOS_PDI_LOAD, "w", CHAR, "link");
    mux_input_stop();
}

static void show_help(void) {
    const struct help_msg help_messages[] = {
        {"usbcable", lang.muxlink.help.usb_cable},
        {"status", lang.muxlink.help.status},
        {"interface", lang.muxlink.help.interface},
        {"address", lang.muxlink.help.address},
        {"mac", lang.muxlink.help.mac},
        {"peeraddress", lang.muxlink.help.peer_address},
        {"peermac", lang.muxlink.help.peer_mac},
    };

    gen_help(current_item_index, help_messages, A_SIZE(help_messages), ui_group, items);
}

static void handle_b(void) {
    if (hold_call) return;

    if (msgbox_active) {
        handle_msgbox_dismiss();
        return;
    }

    play_sound(snd_back);
    leave_module();
}

static void handle_up(void) {
    handle_list_nav_up();
    refresh_nav();
}

static void handle_down(void) {
    handle_list_nav_down();
    refresh_nav();
}

static void handle_up_hold(void) {
    handle_list_nav_up_hold();
    refresh_nav();
}

static void handle_down_hold(void) {
    handle_list_nav_down_hold();
    refresh_nav();
}

static void handle_x(void) {
    orientation_handle_skip();
}

static void handle_help(void) {
    if (msgbox_active || progress_onscreen != -1 || !ui_count_static || hold_call) return;

    play_sound(snd_info_open);
    show_help();
}

static void adjust_panels(void) {
    adjust_panel_priority((lv_obj_t *[]) {ui_pnl_footer, ui_pnl_header, ui_pnl_help, ui_pnl_progress_brightness,
                                          ui_pnl_progress_volume, ui_pnl_message, NULL});
}

static void init_navigation_group(void) {
    read_link_report();
    cable_row = cable_supported();

    if (cable_row)
        INIT_VALUE_ITEM(-1, link, usb_cable, lang.muxlink.usb_cable, "usbcable", "");
    else
        lv_obj_add_flag(ui_pnl_usb_cable_link, MU_OBJ_FLAG_HIDE_FLOAT);

    INIT_VALUE_ITEM(-1, link, status, lang.muxlink.status, "status", "");
    INIT_VALUE_ITEM(-1, link, interface, lang.muxlink.interface, "interface", "");
    INIT_VALUE_ITEM(-1, link, address, lang.muxlink.address, "address", "");
    INIT_VALUE_ITEM(-1, link, mac, lang.muxlink.mac, "mac", "");
    INIT_VALUE_ITEM(-1, link, peer_address, lang.muxlink.peer_address, "peeraddress", "");
    INIT_VALUE_ITEM(-1, link, peer_mac, lang.muxlink.peer_mac, "peermac", "");

    lv_obj_set_user_data(ui_lbl_usb_cable_link, "usbcable");
    lv_obj_set_user_data(ui_lbl_status_link, "status");
    lv_obj_set_user_data(ui_lbl_interface_link, "interface");
    lv_obj_set_user_data(ui_lbl_address_link, "address");
    lv_obj_set_user_data(ui_lbl_mac_link, "mac");
    lv_obj_set_user_data(ui_lbl_peer_address_link, "peeraddress");
    lv_obj_set_user_data(ui_lbl_peer_mac_link, "peermac");

    reset_ui_groups();
    add_ui_groups(ui_objects, ui_objects_value, ui_objects_glyph, ui_objects_panel, 0);

    cable_nav = -1;
    refresh_nav();

    refresh_values();

    gen_step_movement(0, +1, 2, 0, 0);
    nav_refresh_list_overflow(ui_pnl_content);

    nav_moved = 1;
}

static void init_elements(void) {
    adjust_panels();
    header_and_footer_setup();
    overlay_display();
}

static void ui_refresh_task(lv_timer_t *timer) {
    ui_gen_refresh_task(timer);

    refresh_values();
}

int muxlink_main(void) {
    details_visible = -1;
    cable_row = 0;
    cable_nav = -1;

    init_module(__func__);
    init_theme(1, 0);

    init_ui_common_screen(&theme, &device, &lang, lang.muxconnect.link);
    init_muxlink(ui_pnl_content);
    init_elements();

    lv_obj_set_user_data(ui_screen, mux_module);
    lv_label_set_text(ui_lbl_datetime, get_datetime());

    load_wallpaper(ui_screen, NULL, ui_img_wall, wall_general);

    init_fonts();
    init_navigation_group();

    init_timer(ui_refresh_task, NULL);

    mux_input_options input_opts = {
        .swap_axis = theme.misc.navigation_type == 1,
        .press_handler =
            {
                [mux_input_a] = toggle_cable,
                [mux_input_b] = handle_b,
                [mux_input_x] = handle_x,
                [mux_input_dpad_left] = toggle_cable,
                [mux_input_dpad_right] = toggle_cable,
                [mux_input_dpad_up] = handle_up,
                [mux_input_dpad_down] = handle_down,
            },
        .release_handler =
            {
                [mux_input_menu] = handle_help,
            },
        .hold_handler = {
            [mux_input_dpad_up] = handle_up_hold,
            [mux_input_dpad_down] = handle_down_hold,
        }
    };

    list_nav_set_callbacks(list_nav_cb_prev, list_nav_cb_next);
    init_input(&input_opts, 1);
    orientation_introduce(mux_module, lang.muxconnect.link, lang.muxlink.overview);

    mux_input_task(&input_opts);
    return 0;
}
