#include "muxshare.h"
#include <common/content/manifest.h>
#include <common/ui/notify.h>
#include <common/ui/orientation.h>
#include <common/content/collection/theme.h>
#include <common/storage/download.h>
#include <common/ui/task_progress.h>

#define THEME_ROOT     RUN_STORAGE_PATH "theme"
#define THEME_STAGED   THEME_ROOT "/.install"
#define THEME_REPLACED THEME_ROOT "/.replaced"
#define THEME_REVISION 64

typedef struct {
    char name[NAME_MAX + 1];
    char revision[THEME_REVISION];
} installed_theme;

enum { update_one = 0, update_remove, update_cancel, update_option_count };

enum { update_all = 0, update_later, update_all_option_count };

static installed_theme *installed = NULL;
static size_t installed_count = 0;

static theme_item *update_items = NULL;
static size_t update_count = 0;
static size_t update_index = 0;
static int update_running = 0;
static int update_offer = 0;
static int active_replaced = 0;
static const theme_item *install_item = NULL;

static int theme_extracting = 0;
static char theme_data_local_path[MAX_BUFFER_SIZE];
static theme_item *theme_items = NULL;
static size_t theme_item_count = 0;
static char *preview_zip_path = "/opt/theme_catalogue.muxzip";

static int exit_status = 0;

static int preview_display_time = 0;
static int preview_index = -1;

static int schedule_theme_update = 0;
static int pending_download_switch = 0;
static int extract_pending = 0;

static int theme_extract_done = 0;
static int theme_extract_error = 0;
static char theme_extract_zip_done[PATH_MAX];

static mux_dialogue msg_dlg;
static mux_dialogue update_dlg;
static mux_dialogue update_all_dlg;

static void show_help(void) {
    char text_path[MAX_BUFFER_SIZE];
    snprintf(text_path, sizeof(text_path), INFO_CAT_PATH "/theme/text/%s.txt", theme_items[current_item_index].name);

    char credits[MAX_BUFFER_SIZE];
    if (file_exist(text_path)) {
        char *raw = read_all_char_from(text_path);
        snprintf(credits, sizeof(credits), "%s", raw ? raw : "");
        free(raw);
    } else {
        snprintf(credits, sizeof(credits), "%s", lang.muxthemedown.no_credit);
    }

    show_info_box(TRS(mux_text_get(mux_get_focused(ui_group))), TRS(credits), 0);
}

static mux_dialogue *open_dialogue(void) {
    if (dialogue_active(&update_dlg)) return &update_dlg;
    if (dialogue_active(&update_all_dlg)) return &update_all_dlg;
    return NULL;
}

static void read_first_line(const char *path, char *out, const size_t size) {
    out[0] = '\0';
    if (!file_exist(path)) return;

    char *line = read_line_char_from(path, 1);
    if (!line) return;
    line[strcspn(line, "\r\n")] = '\0';
    snprintf(out, size, "%s", line);
    free(line);
}

static void find_installed_themes(void) {
    free(installed);
    installed = NULL;
    installed_count = 0;

    DIR *dir = opendir(THEME_ROOT);
    if (!dir) return;

    const struct dirent *entry;
    while ((entry = readdir(dir))) {
        if (entry->d_name[0] == '.' || entry->d_type == DT_REG) continue;

        installed_theme *grown = realloc(installed, (installed_count + 1) * sizeof(*installed));
        if (!grown) break;
        installed = grown;

        installed_theme *found = &installed[installed_count++];
        snprintf(found->name, sizeof(found->name), "%s", entry->d_name);

        char path[MAX_BUFFER_SIZE];
        snprintf(path, sizeof(path), THEME_ROOT "/%s/revision.txt", entry->d_name);
        read_first_line(path, found->revision, sizeof(found->revision));
    }

    closedir(dir);
}

static int installed_state(const char *name, const char *revision) {
    for (size_t i = 0; i < installed_count; i++) {
        if (strcasecmp(installed[i].name, name) != 0) continue;
        return !revision[0] || strcmp(installed[i].revision, revision) == 0 ? theme_installed : theme_outdated;
    }
    return theme_absent;
}

static const char *state_glyph(const int index) {
    static const char *const glyphs[] = {"theme", "theme_down", "theme_update"};
    return glyphs[theme_items[index].state];
}

static void show_item_action(void) {
    const char *const actions[] = {lang.generic.download, lang.generic.remove, lang.muxthemedown.update.one};
    nav_show_text(nav_btn_a, actions[theme_items[current_item_index].state]);
}

static void image_refresh(void) {
    if (!theme_items || theme_item_count == 0 || current_item_index < 0) return;

    char base_image_path[MAX_BUFFER_SIZE];
    snprintf(base_image_path, sizeof(base_image_path), INFO_CAT_PATH "/theme/box");

    refresh_theme_preview_image(base_image_path, theme_items[current_item_index].name, &preview_index);
    preview_display_time = 0;
}

static int skip_theme_item(
    const char *name, const int grid_enabled, const int hdmi_enabled, const int language_enabled,
    const int resolution640_x480, const int resolution720_x480, const int resolution720_x720,
    const int resolution1024_x768, const int resolution1280_x720, const int resolution1920_x1080
) {
    return (config.theme.filter.resolution_640_x480 && !resolution640_x480)
           || (config.theme.filter.resolution_720_x480 && !resolution720_x480)
           || (config.theme.filter.resolution_720_x720 && !resolution720_x720)
           || (config.theme.filter.resolution_1024_x768 && !resolution1024_x768)
           || (config.theme.filter.resolution_1280_x720 && !resolution1280_x720)
           || (config.theme.filter.resolution_1920_x1080 && !resolution1920_x1080)
           || (config.theme.filter.grid && !grid_enabled) || (config.theme.filter.hdmi && !hdmi_enabled)
           || (config.theme.filter.language && !language_enabled)
           || (config.theme.filter.lookup[0] != '\0' && strcasestr(name, config.theme.filter.lookup) == NULL);
}

static void create_content_items(void) {
    if (!file_exist(theme_data_local_path)) {
        LOG_WARN(mux_module, "Theme Data Not Found At: %s", theme_data_local_path);
        return;
    }

    LOG_SUCCESS(mux_module, "Found Theme Data At: %s", theme_data_local_path);

    char *json_str = read_all_char_from(theme_data_local_path);
    if (!json_valid(json_str)) return;

    if (strlen(json_str) > MAX_MANIFEST_BYTES) {
        LOG_ERROR(mux_module, "Theme catalogue exceeds size limit, rejecting");
        free(json_str);
        return;
    }

    find_installed_themes();

    const struct json fn_json = json_parse(json_str);

    size_t theme_count = json_array_count(fn_json);
    if (theme_count > MAX_MANIFEST_ITEMS) {
        LOG_WARN(mux_module, "Theme catalogue has %zu items, capping at %d", theme_count, MAX_MANIFEST_ITEMS);
        theme_count = MAX_MANIFEST_ITEMS;
    }

    for (int i = 0; i < theme_count; i++) {
        const struct json theme_item = json_array_get(fn_json, i);

        const int grid_enabled = json_bool(json_object_get(theme_item, "grid"));
        const int hdmi = json_bool(json_object_get(theme_item, "hdmi"));
        const int language = json_bool(json_object_get(theme_item, "language"));

        const int resolution640_x480 = json_bool(json_object_get(theme_item, "resolution640x480"));
        const int resolution720_x480 = json_bool(json_object_get(theme_item, "resolution720x480"));
        const int resolution720_x720 = json_bool(json_object_get(theme_item, "resolution720x720"));
        const int resolution1024_x768 = json_bool(json_object_get(theme_item, "resolution1024x768"));
        const int resolution1280_x720 = json_bool(json_object_get(theme_item, "resolution1280x720"));
        const int resolution1920_x1080 = json_bool(json_object_get(theme_item, "resolution1920x1080"));

        char theme_name[MAX_BUFFER_SIZE];
        char theme_url[MAX_BUFFER_SIZE];
        if (!manifest_json_string(theme_item, "name", theme_name, sizeof(theme_name))
            || !manifest_json_string(theme_item, "url", theme_url, sizeof(theme_url)))
            continue;

        if (strchr(theme_name, '/') || strstr(theme_name, "..")) {
            LOG_WARN(mux_module, "Skipping theme with unsafe name: %s", theme_name);
            continue;
        }

        char revision[THEME_REVISION];
        if (!manifest_json_string(theme_item, "revision", revision, sizeof(revision))) revision[0] = '\0';
        const int state = installed_state(theme_name, revision);

        if (state == theme_outdated) {
            add_theme_item(
                &update_items, &update_count, theme_name, theme_url, grid_enabled, hdmi, language, resolution640_x480,
                resolution720_x480, resolution720_x720, resolution1024_x768, resolution1280_x720, resolution1920_x1080,
                revision, state
            );
        }

        if (!skip_theme_item(
                theme_name, grid_enabled, hdmi, language, resolution640_x480, resolution720_x480, resolution720_x720,
                resolution1024_x768, resolution1280_x720, resolution1920_x1080
            )) {
            add_theme_item(
                &theme_items, &theme_item_count, theme_name, theme_url, grid_enabled, hdmi, language,
                resolution640_x480, resolution720_x480, resolution720_x720, resolution1024_x768, resolution1280_x720,
                resolution1920_x1080, revision, state
            );
        }
    }
    sort_theme_items(theme_items, theme_item_count);

    const uint32_t rows = (uint32_t) (theme.mux.item.count + list_win_peek_rows((int) theme_item_count));
    for (int i = 0; i < theme_item_count; i++) {
        if (mux_get_child_count(ui_pnl_content) >= rows) break;

        gen_label(mux_module, state_glyph(i), theme_items[i].name);
    }
    list_win_ungroup_peek((int) theme_item_count);
}

static void update_list_item(mux_item_t *ui_lbl_item, mux_item_t *ui_lbl_item_glyph, const int index) {
    mux_text_set(ui_lbl_item, theme_items[index].name);

    char glyph_image_embed[MAX_BUFFER_SIZE];
    if (theme.list_default.glyph_alpha > 0 && theme.list_focus.glyph_alpha > 0) {
        get_glyph_path(mux_module, state_glyph(index), glyph_image_embed, MAX_BUFFER_SIZE);
        set_list_glyph_image(ui_lbl_item_glyph, glyph_image_embed);
    }

    apply_size_to_content(&theme, ui_pnl_content, ui_lbl_item, ui_lbl_item_glyph, theme_items[index].name);
    apply_text_long_dot(&theme, ui_lbl_item);
}

static void list_nav_move(const int steps, const int direction) {
    if (!ui_count_static) return;
    const list_win_view view = {(int) theme_item_count, 0, update_list_item, NULL};
    list_win_step(&view, steps, direction);
    show_item_action();
}

static void list_nav_prev(const int steps) {
    if (download_in_progress) return;
    list_nav_move(steps, -1);
}

static void list_nav_next(const int steps) {
    if (download_in_progress) return;
    list_nav_move(steps, +1);
}

static void refresh_current_list_item(void) {
    update_list_item(mux_get_focused(ui_group), mux_get_focused(ui_group_glyph), current_item_index);
    show_item_action();
}

static void keep_alternate(const char *theme_path) {
    char path[MAX_BUFFER_SIZE];
    char chosen[MAX_BUFFER_SIZE];
    read_first_line(THEME_REPLACED "/active.txt", chosen, sizeof(chosen));
    if (!chosen[0] || strchr(chosen, '/')) return;

    snprintf(path, sizeof(path), "%s/alternate/%s.muxalt", theme_path, chosen);
    if (file_exist(path)) {
        if (extract_zip_to_dir(path, theme_path) != MUX_EXTRACT_OK) return;
    } else {
        snprintf(path, sizeof(path), "%s/alternate/%s", theme_path, chosen);
        if (!dir_exist(path)) {
            snprintf(path, sizeof(path), "%s/alternate/%s.ini", theme_path, chosen);
            if (!file_exist(path)) return;
        }
    }

    snprintf(path, sizeof(path), "%s/active.txt", theme_path);
    write_text_to_file(path, "w", CHAR, chosen);
}

static int publish_theme(const char *theme_path) {
    if (dir_exist(THEME_REPLACED)) remove_directory_recursive(THEME_REPLACED);

    const int replacing = dir_exist(theme_path);
    if (replacing && rename(theme_path, THEME_REPLACED) != 0) return 0;

    if (rename(THEME_STAGED, theme_path) != 0) {
        if (replacing) rename(THEME_REPLACED, theme_path);
        return 0;
    }

    if (replacing) {
        keep_alternate(theme_path);
        remove_directory_recursive(THEME_REPLACED);
        if (strcasecmp(theme_path, theme_base) == 0) active_replaced = 1;
    }

    return 1;
}

static void reload_screen(void) {
    if (active_replaced) {
        active_replaced = 0;
        refresh_config = 1;
        refresh_resolution = 1;
        write_text_to_file(MUOS_BTL_LOAD, "w", INT, 1);
    }

    theme_down_index = current_item_index;
    load_mux("themedwn");
    mux_input_stop();
}

static void install_failed(void) {
    if (install_item) {
        char archive_path[MAX_BUFFER_SIZE];
        snprintf(archive_path, sizeof(archive_path), THEME_ROOT "/%s.muxthm", install_item->name);
        if (file_exist(archive_path)) remove(archive_path);
    }
    install_item = NULL;
    if (dir_exist(THEME_STAGED)) remove_directory_recursive(THEME_STAGED);
    if (!update_running) return;

    update_running = 0;
    if (update_index > 0) pending_download_switch = 1;
}

static void theme_extraction_finished(char *theme_path) {
    if (theme_path && *theme_path) {
        LOG_INFO(mux_module, "Extraction Finished: %s", theme_path);
        snprintf(theme_extract_zip_done, sizeof(theme_extract_zip_done), "%s", theme_path);
    } else {
        LOG_ERROR(mux_module, "Theme extraction failed: %d", extraction_last_result());
        theme_extract_zip_done[0] = '\0';
        theme_extract_error = 1;
    }

    theme_extract_done = 1;
}

static void report_extract_error(void) {
    const char *message = lang.muxthemedown.error_get_data;
    switch (extraction_last_result()) {
        case MUX_EXTRACT_BLOCKED:
            dialogue_open(&msg_dlg, &theme);
            return;
        case MUX_EXTRACT_MISSING:
            message = download_storage_message(download_result_storage_missing);
            break;
        case MUX_EXTRACT_RDONLY:
            message = download_storage_message(download_result_storage_read_only);
            break;
        case MUX_EXTRACT_FULL:
            message = download_storage_message(download_result_storage_full);
            break;
        default:
            break;
    }

    play_sound(snd_error);
    toast_message(message, tst_wait_s);
}

static void theme_download_finished(const int result) {
    const theme_item *item = install_item;
    if (result != 0 || !item) {
        install_failed();
        play_sound(snd_error);
        const char *storage_message = download_storage_message(result);
        toast_message(storage_message ? storage_message : lang.muxthemedown.error_get_data, tst_wait_s);
        return;
    }

    char theme_path[MAX_BUFFER_SIZE];
    snprintf(theme_path, sizeof(theme_path), THEME_ROOT "/%s.muxthm", item->name);

    if (!file_exist(theme_path)) {
        LOG_WARN(mux_module, "Theme archive missing after download: %s", theme_path);
        install_failed();
        play_sound(snd_error);
        toast_message(lang.muxthemedown.error_get_data, tst_wait_s);
        return;
    }

    if (dir_exist(THEME_STAGED)) remove_directory_recursive(THEME_STAGED);

    if (extract_zip_to_dir_with_progress(theme_path, THEME_STAGED, theme_extraction_finished) != 0) {
        install_failed();
        play_sound(snd_error);
        toast_message(lang.muxthemedown.error_get_data, tst_wait_s);
        return;
    }

    theme_extracting = 1;
    block_input = 1;
}

static void install_theme(const theme_item *item) {
    install_item = item;

    char theme_path[MAX_BUFFER_SIZE];
    snprintf(theme_path, sizeof(theme_path), THEME_ROOT "/%s.muxthm", item->name);
    set_download_callbacks(theme_download_finished);
    if (update_running) set_download_progress_span((int) update_index, (int) update_count);
    initiate_download(item->url, theme_path, 1, lang.muxthemedown.down.theme);
}

static void finish_install(void) {
    const theme_item *item = install_item;
    if (!item) return;

    char theme_path[MAX_BUFFER_SIZE];
    snprintf(theme_path, sizeof(theme_path), THEME_ROOT "/%s", item->name);
    if (!publish_theme(theme_path)) {
        LOG_ERROR(mux_module, "Could not replace theme: %s", theme_path);
        install_failed();
        play_sound(snd_error);
        toast_message(lang.muxthemedown.theme_replace_failed, tst_wait_s);
        return;
    }

    install_item = NULL;
    if (update_running) {
        if (++update_index < update_count) {
            install_theme(&update_items[update_index]);
        } else {
            update_running = 0;
            pending_download_switch = 1;
        }
        return;
    }

    theme_items[current_item_index].state = theme_installed;
    if (active_replaced) {
        pending_download_switch = 1;
        return;
    }
    refresh_current_list_item();
    nav_moved = 1;
}

static void update_every_theme(void) {
    update_running = 1;
    update_index = 0;
    install_theme(&update_items[0]);
}

static void finish_extract(void) {
    extract_pending = 0;
    update_offer = 1;
    pending_download_switch = 1;
}

static void refresh_theme_previews_finished(const int result) {
    if (result == 0) {
        if (extract_archive(preview_zip_path, "themedwn", lang.muxthemedown.title) == 0) {
            extract_pending = 1;
            task_progress_show();
        } else {
            play_sound(snd_error);
            notify_send(notify_warning, lang.generic.failed);
        }
    } else {
        play_sound(snd_error);
        const char *storage_message = download_storage_message(result);
        toast_message(storage_message ? storage_message : lang.muxthemedown.error_get_data, tst_wait_f);
    }
}

static void refresh_theme_data_finished(const int result) {
    if (result == 0) {
        set_download_callbacks(refresh_theme_previews_finished);
        initiate_download(config.theme.download.preview, preview_zip_path, 1, lang.muxthemedown.down.preview);
    } else {
        play_sound(snd_error);
        const char *storage_message = download_storage_message(result);
        toast_message(storage_message ? storage_message : lang.muxthemedown.error_get_data, tst_wait_f);
    }
}

static void update_theme_data(void) {
    set_download_callbacks(refresh_theme_data_finished);
    initiate_download(config.theme.download.data, theme_data_local_path, 1, lang.muxthemedown.down.data);
}

static void remove_current_theme(void) {
    char theme_path[MAX_BUFFER_SIZE];
    snprintf(theme_path, sizeof(theme_path), THEME_ROOT "/%s", theme_items[current_item_index].name);
    if (strcasecmp(theme_path, theme_base) == 0) {
        toast_message(lang.generic.cannot_delete_active_theme, tst_wait_s);
        return;
    }

    remove_directory_recursive(theme_path);
    sync();
    theme_items[current_item_index].state = theme_absent;
    refresh_current_list_item();
    toast_message(lang.muxthemedown.theme_removed, tst_wait_s);
}

static void handle_dpad(const int direction, void (*move)(void)) {
    mux_dialogue *dialogue = open_dialogue();
    if (!dialogue) {
        move();
        return;
    }
    dialogue_handle_dpad(dialogue, &theme, direction, !swap_axis);
}

static void handle_dpad_hold(const int direction, void (*move)(void)) {
    mux_dialogue *dialogue = open_dialogue();
    if (!dialogue) {
        move();
        return;
    }
    dialogue_handle_dpad_hold(dialogue, &theme, direction, !swap_axis);
}

static void handle_up(void) {
    handle_dpad(-1, handle_list_nav_up);
}

static void handle_down(void) {
    handle_dpad(+1, handle_list_nav_down);
}

static void handle_up_hold(void) {
    handle_dpad_hold(-1, handle_list_nav_up_hold);
}

static void handle_down_hold(void) {
    handle_dpad_hold(+1, handle_list_nav_down_hold);
}

static void handle_a(void) {
    if (task_progress_handle_a()) {
        if (extract_pending && !task_progress_active()) finish_extract();
        return;
    }

    if (dialogue_active(&update_all_dlg)) {
        const int choice = update_all_dlg.selected;
        dialogue_dismiss(&update_all_dlg);
        if (choice == update_all) update_every_theme();
        return;
    }

    if (dialogue_active(&update_dlg)) {
        const int choice = update_dlg.selected;
        dialogue_dismiss(&update_dlg);
        if (choice == update_one) install_theme(&theme_items[current_item_index]);
        if (choice == update_remove) remove_current_theme();
        return;
    }

    if (dialogue_active(&msg_dlg) || download_in_progress || msgbox_active || !ui_count_static || hold_call) return;

    play_sound(snd_confirm);

    switch (theme_items[current_item_index].state) {
        case theme_outdated:
            dialogue_open(&update_dlg, &theme);
            break;
        case theme_installed:
            remove_current_theme();
            break;
        default:
            install_theme(&theme_items[current_item_index]);
            break;
    }
}

static void handle_b(void) {
    if (task_progress_handle_b()) {
        if (extract_pending && !task_progress_active()) finish_extract();
        return;
    }

    mux_dialogue *dialogue = dialogue_active(&msg_dlg) ? &msg_dlg : open_dialogue();
    if (dialogue) {
        dialogue_mark_cancelled(dialogue);
        dialogue_dismiss(dialogue);
        return;
    }

    if (theme_extracting) {
        toast_message(lang.muxthemedown.theme_extracting, tst_wait_l);
        return;
    }

    if (hold_call) return;

    if (msgbox_active) {
        handle_msgbox_dismiss();
        return;
    }

    play_sound(snd_back);

    if (download_in_progress) {
        cancel_download = 1;
        if (install_item) {
            char theme_path[MAX_BUFFER_SIZE];
            snprintf(theme_path, sizeof(theme_path), THEME_ROOT "/%s.muxthm", install_item->name);
            if (file_exist(theme_path)) remove(theme_path);
        }
    } else {
        write_text_to_file(MUOS_PDI_LOAD, "w", CHAR, "theme");
        write_text_to_file(MUOS_PIK_LOAD, "w", CHAR, "/theme");

        load_mux("theme");

        mux_input_stop();
    }
}

static void handle_x(void) {
    if (download_in_progress || msgbox_active || !ui_count_static || hold_call || open_dialogue()) return;
    play_sound(snd_confirm);
    update_theme_data();
}

static void handle_y(void) {
    if (download_in_progress || msgbox_active || hold_call || open_dialogue()) return;
    play_sound(snd_confirm);

    theme_down_index = current_item_index;

    load_mux("themefilter");

    mux_input_stop();
}

static void handle_help(void) {
    if (download_in_progress || msgbox_active || !ui_count_static || hold_call || open_dialogue()) return;

    play_sound(snd_info_open);
    show_help();
}

static void adjust_panels(void) {
    adjust_panel_priority((mux_item_t *[]) {ui_pnl_footer, ui_pnl_header, ui_lbl_counter_explore, ui_pnl_help,
                                            ui_pnl_progress_brightness, ui_pnl_progress_volume, ui_pnl_message, NULL});
}

static void init_elements(void) {
    adjust_panels();
    header_and_footer_setup();

    setup_nav((struct nav_bar[]) {{nav_btn_a, lang.generic.download, 1},
                                  {nav_btn_b, lang.generic.back},
                                  {nav_btn_x, lang.generic.refresh},
                                  {nav_btn_y, lang.generic.filter},
                                  {0}});

    overlay_display();
}

static void ui_refresh_task(mux_timer_t *timer __attribute__((unused))) {
    download_poll();
    extraction_poll();
    task_progress_tick();

    if (theme_extract_done) {
        theme_extract_done = 0;

        if (theme_extract_zip_done[0] && file_exist(theme_extract_zip_done)) {
            remove(theme_extract_zip_done);
        }

        block_input = 0;
        theme_extracting = 0;

        msgbox_active = 0;
        progress_onscreen = 0;

        if (msgbox_element) mux_hide(msgbox_element);

        if (theme_extract_error) {
            theme_extract_error = 0;
            install_failed();
            report_extract_error();
        } else {
            finish_install();
        }
    }

    if (pending_download_switch) {
        pending_download_switch = 0;
        reload_screen();
        return;
    }

    if (schedule_theme_update) {
        schedule_theme_update = 0;
        update_theme_data();
        return;
    }

    if (ui_count_static > 0 && nav_moved) {
        preview_index = -1;
        image_refresh();
        preview_display_time = 0;

        adjust_panels();

        if (!mux_is_hidden(ui_pnl_message)) {
            mux_hide(ui_pnl_message);
        }

        update_file_counter(ui_lbl_counter_explore, ui_count_static);
        if (overlay_image) mux_to_front(overlay_image);

        nav_moved = 0;
    }

    preview_display_time += TIMER_REFRESH;
    if (preview_display_time > THEME_PREVIEW_DELAY) {
        if (theme_items && theme_item_count > 0) {
            preview_index++;
            image_refresh();
        }
        preview_display_time = 0;
    }
}

int muxthemedown_main(void) {
    exit_status = 0;
    snprintf(
        theme_data_local_path, sizeof(theme_data_local_path), "%s/%s", device.storage.rom.mount,
        MUOS_INFO_PATH "/" THEME_DATA
    );
    create_directories(theme_data_local_path, 1);
    const int initial_refresh = !file_exist(theme_data_local_path);

    init_module(__func__);
    init_theme(1, 1);

    init_ui_common_screen(&theme, &device, &lang, lang.muxthemedown.title);
    init_ui_item_counter(&theme);

    mux_set_data(ui_screen, mux_module);
    mux_text_set(ui_lbl_datetime, get_datetime());

    init_fonts();

    load_wallpaper(ui_screen, NULL, ui_img_wall, wall_general);

    reset_ui_groups();

    create_content_items();
    ui_count_static = (int) theme_item_count;
    init_elements();

    const int nav_vis = ui_count_static > 0 ? 1 : 0;
    nav_show(nav_btn_a, nav_vis);
    nav_show(nav_btn_x, nav_vis);
    nav_show(nav_btn_y, nav_vis);
    adjust_panels();

    dialogue_init_message(
        &msg_dlg, &theme, ui_screen, lang.generic.warning, NULL, lang.generic.unsafe_archive, lang.generic.cancel
    );

    char update_text[MAX_BUFFER_SIZE];
    const char *update_options[] = {lang.muxthemedown.update.one, lang.generic.remove, lang.generic.cancel};
    dialogue_init(
        &update_dlg, &theme, ui_screen, lang.muxthemedown.update.title, lang.muxthemedown.update.replaces,
        update_options, update_option_count, lang.generic.select, lang.generic.cancel
    );

    snprintf(
        update_text, sizeof(update_text), "%s %zu\n\n%s", lang.muxthemedown.update.count, update_count,
        lang.muxthemedown.update.replaces
    );
    const char *update_all_options[] = {lang.muxthemedown.update.all, lang.generic.cancel};
    dialogue_init(
        &update_all_dlg, &theme, ui_screen, lang.muxthemedown.update.title, update_text, update_all_options,
        update_all_option_count, lang.generic.select, lang.generic.cancel
    );

    if (ui_count_static > 0) list_nav_move(theme_down_index < ui_count_static ? theme_down_index : 0, 1);
    theme_down_index = 0;

    update_file_counter(ui_lbl_counter_explore, ui_count_static);

    task_progress_init(&theme, ui_screen);
    init_timer(ui_refresh_task, NULL);

    if (initial_refresh) {
        nav_moved = 1;
        schedule_theme_update = 1;
    }

    mux_input_options input_opts = {
        .swap_axis = theme.misc.navigation_type == 1,
        .press_handler =
            {
                [mux_input_a] = handle_a,
                [mux_input_b] = handle_b,
                [mux_input_x] = handle_x,
                [mux_input_y] = handle_y,
                [mux_input_dpad_up] = handle_up,
                [mux_input_dpad_down] = handle_down,
                [mux_input_dpad_left] = handle_list_nav_left,
                [mux_input_dpad_right] = handle_list_nav_right,
                [mux_input_l1] = handle_list_nav_page_up,
                [mux_input_r1] = handle_list_nav_page_down,
            },
        .release_handler =
            {
                [mux_input_l2] = hold_call_release,
                [mux_input_menu] = handle_help,
            },
        .hold_handler = {
            [mux_input_dpad_up] = handle_up_hold,
            [mux_input_dpad_down] = handle_down_hold,
            [mux_input_dpad_left] = handle_list_nav_left_hold,
            [mux_input_dpad_right] = handle_list_nav_right_hold,
            [mux_input_l1] = handle_list_nav_page_up,
            [mux_input_l2] = hold_call_set,
            [mux_input_r1] = handle_list_nav_page_down,
        },
    };

    list_nav_set_callbacks(list_nav_prev, list_nav_next);
    init_input(&input_opts, 1);
    if (!initial_refresh) orientation_introduce(mux_module, lang.muxthemedown.title, lang.muxthemedown.overview);

    if (update_offer && update_count > 0) dialogue_open(&update_all_dlg, &theme);
    update_offer = 0;

    mux_input_task(&input_opts);

    if (theme_items) free_theme_items(&theme_items, &theme_item_count);
    if (update_items) free_theme_items(&update_items, &update_count);
    free(installed);
    installed = NULL;
    installed_count = 0;
    install_item = NULL;
    update_running = 0;

    return exit_status;
}
