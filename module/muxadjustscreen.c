#include "muxshare.h"
#include <common/config/capability.h>
#include <common/ui/orientation.h>
#include <common/display/colour_scheme.h>

#define SAMPLE_COUNT     12
#define SAMPLE_MAX       64
#define SAMPLE_FOLDERS   3
#define SAMPLE_LONG      3
#define LAYOUT_COUNT_MIN 3
#define LAYOUT_COUNT_MAX 30
#define PANEL_VISIBLE    7
#define ROW_SOURCE       (-1)
#define ROW_COLOUR       (-2)
#define SCHEME_LIMIT     64

static const char *const screen_modules[content_layout_count] = {"muxplore", "muxcollect", "muxhistory"};
static const char *const screen_glyphs[content_layout_count] = {"rom", "collection", "history"};

static content_layout_config layout_saved;

static mux_item_t *panel;
static mux_item_t *panel_list;
static mux_item_t *panel_heading;
static mux_item_t *panel_rows[content_field_count + 2];
static mux_item_t *panel_values[content_field_count + 2];
static int row_ids[content_field_count + 2];
static int row_total;
static int row_height;
static int option_selected;

static int folder_mode;
static int folder_source;
static int folder_theme_grid;

static char schemes[SCHEME_LIMIT][MAX_BUFFER_SIZE];
static int scheme_total;
static int scheme_index;

static char sample_names[SAMPLE_MAX][MAX_BUFFER_SIZE];
static char *sample_labels[SAMPLE_MAX];
static char *sample_glyphs[SAMPLE_MAX];
static int sample_count;

static mux_timer_t *rebuild_timer;
static int rebuild_pending;

static content_layout_config *current_layout(void) {
    if (adjust_screen < 0 || adjust_screen >= content_layout_count) adjust_screen = content_layout_explore;
    if (folder_mode && folder_source) return content_layout_folder_config();

    return &config.settings.layout[adjust_screen];
}

static void set_folder_source(const int source) {
    if (source && !folder_source) *content_layout_folder_config() = config.settings.layout[content_layout_explore];

    folder_source = source;
    content_layout_folder_use(source);
}

static const char *scheme_base(const char *scheme) {
    const char *slash = strrchr(scheme, '/');
    return slash ? slash + 1 : scheme;
}

static const char *scheme_label(const int index) {
    const char *base = scheme_base(schemes[index]);

    for (int i = 0; i < scheme_total; i++) {
        if (i != index && strcmp(scheme_base(schemes[i]), base) == 0) return schemes[index];
    }

    return base;
}

static void load_schemes(void) {
    scheme_total = colour_scheme_names(schemes, SCHEME_LIMIT);
    scheme_index = 0;

    const char *current = folder_custom_scheme();
    for (int i = 0; i < scheme_total; i++) {
        if (strcmp(schemes[i], current) == 0) scheme_index = i + 1;
    }
}

static int option_visible(const int field, const int style) {
    if (field == ROW_COLOUR) return capable(cap_colour);
    if (!capable(cap_layout)) return 0;

    const int strip = field == content_field_strip_columns || field == content_field_strip_size;
    if (!folder_mode) return !strip || adjust_screen != content_layout_history;

    const int mixed = style == content_style_grid_list || style == content_style_carousel_list;
    const int grid =
        style == content_style_grid || style == content_style_carousel || style == content_style_carousel_vertical;
    if (strip) return mixed;
    switch (field) {
        case content_field_columns:
        case content_field_size:
        case content_field_side:
        case content_field_offset_x:
        case content_field_offset_y:
            return grid;
        case content_field_rows:
            return style == content_style_grid;
        case content_field_names:
            return grid || mixed;
        case content_field_count_items:
        case content_field_spacing:
            return !grid && (style != content_style_theme || !grid_mode_enabled);
        default:
            return 1;
    }
}

static void build_rows(void) {
    static int previous_style;
    static int previous_grid;
    const int style = current_layout()->style;
    if (row_total && previous_style == style && previous_grid == grid_mode_enabled) return;
    previous_style = style;
    previous_grid = grid_mode_enabled;

    const int selected = row_total ? row_ids[option_selected] : (folder_mode ? ROW_COLOUR : content_field_style);
    row_total = 0;
    option_selected = 0;
    for (int field = folder_mode ? ROW_COLOUR : content_field_style; field < content_field_count; field++) {
        mux_item_t *row = panel_rows[field - ROW_COLOUR];
        if (!option_visible(field, style)) {
            mux_hide(row);
            continue;
        }
        mux_show(row);
        if (field == selected) option_selected = row_total;
        row_ids[row_total++] = field;
    }
    mux_set_height(panel_list, (mux_px_t) (MUX_MIN(row_total, PANEL_VISIBLE) * row_height));
}

static const char *option_name(const int option) {
    const char *names[] = {lang.muxadjust.style,         lang.muxadjust.columns,    lang.muxadjust.rows,
                           lang.muxadjust.cell_size,     lang.muxadjust.names,      lang.muxadjust.strip_columns,
                           lang.muxadjust.strip_size,    lang.muxadjust.side,       lang.muxadjust.offset_x,
                           lang.muxadjust.offset_y,      lang.muxadjust.item_count, lang.muxadjust.item_spacing,
                           lang.muxadjust.counter_align, lang.muxadjust.counter_x,  lang.muxadjust.counter_y};
    if (option == ROW_COLOUR) return lang.muxadjust.colour;
    return option == ROW_SOURCE ? lang.muxadjust.source : names[option];
}

static const char *option_help(const int option) {
    const char *helps[] = {
        lang.muxadjust.help.style,         lang.muxadjust.help.columns,    lang.muxadjust.help.rows,
        lang.muxadjust.help.cell_size,     lang.muxadjust.help.names,      lang.muxadjust.help.strip_columns,
        lang.muxadjust.help.strip_size,    lang.muxadjust.help.side,       lang.muxadjust.help.offset_x,
        lang.muxadjust.help.offset_y,      lang.muxadjust.help.item_count, lang.muxadjust.help.item_spacing,
        lang.muxadjust.help.counter_align, lang.muxadjust.help.counter_x,  lang.muxadjust.help.counter_y
    };
    if (option == ROW_COLOUR) return lang.muxadjust.help.colour;
    return option == ROW_SOURCE ? lang.muxadjust.help.source : helps[option];
}

static void option_text(char *out, const size_t size, const int option) {
    if (option == ROW_COLOUR) {
        snprintf(out, size, "%s", scheme_index ? scheme_label(scheme_index - 1) : lang.muxadjust.colour_global);
        return;
    }

    if (option == ROW_SOURCE) {
        snprintf(out, size, "%s", folder_source ? lang.muxadjust.source_folder : lang.muxadjust.source_screen);
        return;
    }

    const int value = *content_layout_value(current_layout(), option);
    const char *styles[] = {
        lang.muxadjust.style_theme,
        lang.muxadjust.style_list,
        lang.muxadjust.style_grid,
        lang.muxadjust.style_carousel,
        lang.muxadjust.style_carousel_vertical,
        lang.muxadjust.style_grid_list,
        lang.muxadjust.style_carousel_list
    };
    const char *names[] = {lang.muxadjust.names_bar, lang.muxadjust.names_cell, lang.muxadjust.names_hidden};
    const char *sides[] = {lang.muxadjust.side_full, lang.muxadjust.side_left, lang.muxadjust.side_right};

    if (option == content_field_style) {
        snprintf(out, size, "%s", styles[MUX_LIMIT(value, 0, content_style_count - 1)]);
    } else if (option == content_field_names) {
        snprintf(out, size, "%s", names[MUX_LIMIT(value, 0, content_names_count - 1)]);
    } else if (option == content_field_side) {
        snprintf(out, size, "%s", sides[MUX_LIMIT(value, 0, content_side_count - 1)]);
    } else if (option == content_field_counter_align) {
        const char *aligns[] = {
            lang.muxthemeopt.size_default, lang.muxadjust.counter_left, lang.muxadjust.counter_centre,
            lang.muxadjust.counter_right
        };
        snprintf(out, size, "%s", aligns[MUX_LIMIT(value, -1, 2) + 1]);
    } else if (option == content_field_size || option == content_field_strip_size) {
        snprintf(out, size, "%d%%", value);
    } else if ((option == content_field_count_items || option == content_field_spacing)
               && value == content_layout_fields[option].fallback) {
        snprintf(out, size, "%s", lang.muxthemeopt.size_default);
    } else {
        snprintf(out, size, "%d", value);
    }
}

static void sample_add(const char *name, const char *glyph) {
    if (sample_count >= SAMPLE_MAX) return;

    snprintf(sample_names[sample_count], sizeof(sample_names[sample_count]), "%s", name);
    sample_labels[sample_count] = sample_names[sample_count];
    sample_glyphs[sample_count] = (char *) glyph;
    sample_count++;
}

static void free_names(char **names, const int count) {
    for (int i = 0; i < count; i++)
        free(names[i]);
    free(names);
}

static void folder_samples(void) {
    char **dir_names = NULL;
    char **dir_paths = NULL;
    char **file_names = NULL;
    char **file_paths = NULL;
    int dirs = 0;
    int files = 0;

    union_collect(adjust_folder, &dir_names, &dir_paths, &dirs, &file_names, &file_paths, &files, NULL);

    folder_theme_grid =
        !disable_grid_file_exists(adjust_folder) && (files ? config.visual.grid_mode_content : dirs > 0);

    const char *folder_file = config.visual.friendly_folder ? resolve_info_path("name/folder.json") : NULL;
    char *folder_json = folder_file ? read_all_char_from(folder_file) : NULL;
    const int folder_valid = folder_json && json_valid(folder_json);
    const struct json folder_names = folder_valid ? json_parse(folder_json) : (struct json) {0};

    content_item *found = NULL;
    size_t found_count = 0;

    for (int i = 0; i < dirs; i++) {
        char *friendly = get_friendly_folder_name(dir_names[i], folder_valid, folder_names);
        add_item(&found, &found_count, dir_names[i], friendly, dir_paths[i], content_type_folder);
        free(friendly);
    }

    for (int i = 0; i < files; i++) {
        char display[MAX_BUFFER_SIZE];
        resolve_friendly_name(file_paths[i], display);
        add_item(&found, &found_count, file_names[i], display, file_paths[i], content_type_item);
    }

    order_load(adjust_folder);
    order_prepare(found, found_count, adjust_folder);
    order_apply(found, found_count);

    for (size_t i = 0; i < found_count; i++) {
        const int folder = found[i].content_type == content_type_folder;
        sample_add(found[i].display_name, folder ? "folder" : screen_glyphs[content_layout_explore]);
    }

    free_items(&found, &found_count);
    free(folder_json);
    free_names(dir_names, dirs);
    free_names(dir_paths, dirs);
    free_names(file_names, files);
    free_names(file_paths, files);
}

static void build_samples(void) {
    sample_count = 0;
    if (folder_mode) folder_samples();
    if (sample_count) return;

    for (int i = 0; i < SAMPLE_COUNT; i++) {
        const int folder = adjust_screen != content_layout_history && i < SAMPLE_FOLDERS;

        if (folder) {
            snprintf(sample_names[i], sizeof(sample_names[i]), lang.muxadjust.sample_folder, i + 1);
        } else if (i == SAMPLE_LONG) {
            snprintf(sample_names[i], sizeof(sample_names[i]), "%s", lang.muxadjust.sample_long);
        } else {
            snprintf(sample_names[i], sizeof(sample_names[i]), lang.muxadjust.sample_item, i + 1);
        }

        sample_labels[i] = sample_names[i];
        sample_glyphs[i] = (char *) (folder ? "folder" : screen_glyphs[adjust_screen]);
    }

    sample_count = SAMPLE_COUNT;
}

static void preview_swap_axis(void) {
    swap_axis = theme.misc.navigation_type == 1
                || (grid_mode_enabled && theme.grid.navigation_type >= 1 && theme.grid.navigation_type <= 5);
}

static void sample_focus(void) {
    if (grid_mode_enabled) {
        mux_text_set(ui_lbl_grid_current_item, items[current_item_index].name);
        return;
    }

    update_scroll_position(
        theme.mux.item.count, theme.mux.item.panel, ui_count_static, current_item_index, ui_pnl_content
    );
    set_label_long_mode(&theme, mux_get_focused(ui_group), config.visual.name_scroll);
}

static void sample_move(const int steps, const int direction) {
    for (int step = 0; step < steps; step++) {
        if (!grid_mode_enabled) apply_text_long_dot(&theme, mux_get_focused(ui_group));

        current_item_index = (current_item_index + direction + ui_count_static) % ui_count_static;

        if (!is_carousel_grid_mode()) {
            nav_move(ui_group, direction);
            nav_move(ui_group_glyph, direction);
            nav_move(ui_group_panel, direction);
        }

        if (grid_mode_enabled) update_grid(direction);
    }

    play_sound(snd_navigate);
    sample_focus();
}

static void sample_prev(const int steps) {
    sample_move(steps, -1);
}

static void sample_next(const int steps) {
    sample_move(steps, +1);
}

static void sample_build(void) {
    mux_remove_children(ui_pnl_content);
    mux_remove_children(ui_pnl_grid);
    free_items(&items, &item_count);
    reset_ui_groups();
    content_strip_end();

    load_theme(&theme, &config, &device);
    init_panel_style(&theme);
    init_item_style(&theme);
    init_glyph_style(&theme);
    if (folder_mode) apply_screen_colours();

    mux_set_height(ui_pnl_content, theme.misc.content.height);
    mux_set_y(ui_pnl_content, theme.header.height + 2 + theme.misc.content.padding_top);
    mux_look_row_gap(ui_pnl_content, theme.mux.item.spacing, MUX_BODY);
    content_strip_begin();

    current_item_index = 0;
    grid_mode_enabled = 0;
    ui_count_static = sample_count;

    const int use_grid = folder_mode && current_layout()->style == content_style_theme
                             ? folder_theme_grid
                             : config.visual.grid_mode_content || content_layout_grid_forced(&config);
    if (theme.grid.enabled && use_grid) {
        mux_hide(ui_pnl_content);
        mux_show(ui_pnl_grid);
        init_grid_static(sample_count, sample_labels, sample_labels, sample_glyphs);
    } else {
        mux_hide(ui_pnl_grid);
        mux_hide(ui_pnl_grid_current_item);
        mux_show(ui_pnl_content);

        for (int i = 0; i < sample_count; i++) {
            const int folder = strcmp(sample_glyphs[i], "folder") == 0;
            content_item *item = add_item(
                &items, &item_count, sample_labels[i], sample_labels[i], "",
                folder ? content_type_folder : content_type_item
            );
            if (item) item->glyph_icon = strdup(sample_glyphs[i]);
        }

        content_strip_split(screen_modules[adjust_screen], NULL);
        ui_count_static = (int) item_count;

        for (size_t i = 0; i < item_count; i++)
            gen_label(screen_modules[adjust_screen], items[i].glyph_icon, items[i].display_name);
    }

    sample_focus();
    content_strip_sync();

    adjust_panel_priority((mux_item_t *[]) {ui_pnl_footer, ui_pnl_header, ui_pnl_help, NULL});
    if (panel) mux_to_front(panel);
}

static void rebuild_settle(mux_timer_t *timer);
static void panel_colours(void);
static void panel_paint(void);

static void rebuild_now(void) {
    rebuild_pending = 0;
    sample_build();

    if (folder_mode && panel) {
        panel_colours();
        panel_paint();
    }

    rebuild_timer = mux_timer_new(120, rebuild_settle, NULL);
    mux_timer_set_times(rebuild_timer, 1);
}

static void rebuild_settle(mux_timer_t *timer) {
    (void) timer;
    rebuild_timer = NULL;
    if (rebuild_pending) rebuild_now();
}

static void rebuild_queue(void) {
    if (rebuild_timer) {
        rebuild_pending = 1;
        return;
    }

    rebuild_now();
}

static void rebuild_flush(void) {
    if (!rebuild_timer) return;

    mux_timer_stop(rebuild_timer);
    rebuild_timer = NULL;
    if (rebuild_pending) {
        rebuild_pending = 0;
        sample_build();
    }
}

static int panel_shown(void) {
    return panel && !mux_is_hidden(panel);
}

static void panel_paint(void) {
    build_rows();
    for (int i = 0; i < row_total; i++) {
        const int slot = row_ids[i] - ROW_COLOUR;
        const int selected = i == option_selected;

        char value[MAX_BUFFER_SIZE];
        option_text(value, sizeof(value), row_ids[i]);
        mux_text_set(panel_values[slot], value);

        mux_look_back_alpha(
            panel_rows[slot], selected ? (mux_alpha_t) theme.dialogue.selection_alpha : MUX_ALPHA_NONE, MUX_BODY
        );

        const mux_colour_t text = mux_hex(selected ? theme.dialogue.option : theme.dialogue.content);
        mux_item_t *labels[] = {mux_get_child(panel_rows[slot], 0), panel_values[slot]};
        for (size_t j = 0; j < A_SIZE(labels); j++) {
            mux_look_text_colour(labels[j], text, MUX_BODY);
            if (selected) {
                mux_set_state(labels[j], MUX_CHECKED);
            } else {
                mux_clear_state(labels[j], MUX_CHECKED);
            }
        }
    }

    const int top = MUX_LIMIT(option_selected - PANEL_VISIBLE / 2, 0, MUX_MAX(0, row_total - PANEL_VISIBLE));
    mux_scroll_to_y(panel_list, (mux_px_t) (top * row_height), MUX_JUMP);
}

static void panel_colours(void) {
    if (!panel) return;

    mux_look_back_colour(panel, mux_hex(theme.dialogue.background), MUX_BODY);
    mux_look_back_alpha(panel, (mux_alpha_t) theme.dialogue.background_alpha, MUX_BODY);
    mux_look_border_colour(panel, mux_hex(theme.dialogue.border), MUX_BODY);
    mux_look_border_alpha(panel, (mux_alpha_t) theme.dialogue.border_alpha, MUX_BODY);

    mux_look_text_colour(panel_heading, mux_hex(theme.dialogue.title), MUX_BODY);
    mux_look_border_colour(panel_heading, mux_hex(theme.dialogue.border), MUX_BODY);
    mux_look_border_alpha(panel_heading, (mux_alpha_t) theme.dialogue.border_alpha, MUX_BODY);

    for (int field = folder_mode ? ROW_COLOUR : content_field_style; field < content_field_count; field++)
        mux_look_back_colour(panel_rows[field - ROW_COLOUR], mux_hex(theme.dialogue.selection), MUX_BODY);
}

static void panel_create(void) {
    const char *titles[content_layout_count] = {
        lang.muxadjust.explore_title, lang.muxadjust.collection_title, lang.muxadjust.history_title
    };

    panel = mux_box_new(ui_screen);
    mux_clear_looks(panel);
    mux_set_size(panel, (mux_px_t) (device.mux.width * 0.8), MUX_HUG);
    mux_place(panel, MUX_AT_CENTRE, 0, 0);
    mux_set_flow(panel, MUX_FLOW_DOWN);
    mux_look_padding_x(panel, 16, MUX_BODY);
    mux_look_padding_top(panel, 0, MUX_BODY);
    mux_look_padding_bottom(panel, 12, MUX_BODY);
    mux_look_row_gap(panel, 2, MUX_BODY);
    mux_look_corner(panel, theme.dialogue.radius.main, MUX_BODY);
    mux_look_border_width(panel, 2, MUX_BODY);
    mux_clear_trait(panel, MUX_SCROLLS);
    mux_shadow_zone_add(
        panel, mux_hex(theme.dialogue.shadow_colour), (mux_alpha_t) theme.dialogue.shadow_alpha,
        (int8_t) theme.dialogue.shadow_x_offset, (int8_t) theme.dialogue.shadow_y_offset,
        mux_hex(theme.dialogue.shadow_colour_focus), (mux_alpha_t) theme.dialogue.shadow_alpha_focus,
        (int8_t) theme.dialogue.shadow_x_offset_focus, (int8_t) theme.dialogue.shadow_y_offset_focus
    );

    panel_heading = mux_text_new(panel);
    mux_set_width(panel_heading, MUX_PERCENT(100));
    mux_look_text_side(panel_heading, MUX_TEXT_CENTRE, MUX_BODY);
    mux_text_set(panel_heading, folder_mode ? lang.generic.customise : titles[adjust_screen]);
    mux_look_padding_y(panel_heading, 8, MUX_BODY);
    mux_look_border_edges(panel_heading, MUX_EDGE_BOTTOM, MUX_BODY);
    mux_look_border_width(panel_heading, 1, MUX_BODY);

    mux_item_t *gap = mux_box_new(panel);
    mux_clear_looks(gap);
    mux_set_size(gap, MUX_PERCENT(100), 6);

    const mux_font_t *font = mux_get_look_font(panel, MUX_BODY);
    row_height = font->height + 10;

    panel_list = mux_box_new(panel);
    mux_clear_looks(panel_list);
    mux_set_width(panel_list, MUX_PERCENT(100));
    mux_set_flow(panel_list, MUX_FLOW_DOWN);
    mux_look_row_gap(panel_list, 2, MUX_BODY);
    mux_set_scrollbar(panel_list, MUX_SCROLLBAR_OFF);

    for (int field = folder_mode ? ROW_COLOUR : content_field_style; field < content_field_count; field++) {
        const int i = field - ROW_COLOUR;
        mux_item_t *row = mux_box_new(panel_list);
        mux_clear_looks(row);
        mux_set_size(row, MUX_PERCENT(100), (mux_px_t) (row_height - 2));
        mux_look_padding_x(row, 10, MUX_BODY);
        mux_look_corner(row, theme.dialogue.radius.selected, MUX_BODY);
        mux_clear_trait(row, MUX_SCROLLS);

        mux_item_t *name = mux_text_new(row);
        mux_text_set(name, option_name(field));
        mux_place(name, MUX_AT_LEFT, 0, 0);

        panel_values[i] = mux_text_new(row);
        mux_place(panel_values[i], MUX_AT_RIGHT, 0, 0);
        panel_rows[i] = row;
    }

    panel_colours();
    panel_paint();
}

static void update_nav(void) {
    nav_hide_all();

    if (!panel_shown()) {
        setup_nav((struct nav_bar[]) {{nav_btn_y, lang.muxlaunch.layout.show}, {nav_btn_b, lang.generic.back}, {0}});
        return;
    }

    setup_nav((struct nav_bar[]) {{nav_btn_lr, lang.generic.change},
                                  {nav_btn_x, lang.generic.reset},
                                  {nav_btn_y, lang.generic.switch_image},
                                  {nav_btn_b, lang.generic.save},
                                  {nav_btn_start, lang.generic.discard},
                                  {0}});
}

static void panel_toggle(void) {
    rebuild_flush();

    if (panel_shown()) {
        mux_hide(panel);
        preview_swap_axis();
    } else {
        mux_show(panel);
        swap_axis = 0;
    }

    play_sound(snd_confirm);
    update_nav();
}

static void option_move(const int direction) {
    option_selected = (option_selected + direction + row_total) % row_total;
    play_sound(snd_navigate);
    panel_paint();
}

static int stepped_value(const int index, const int current, const int direction) {
    const content_layout_field *option = &content_layout_fields[index];

    if (index == content_field_count_items) {
        if (current == 0) return direction > 0 ? LAYOUT_COUNT_MIN : LAYOUT_COUNT_MAX;

        const int value = current + direction;
        return value < LAYOUT_COUNT_MIN || value > LAYOUT_COUNT_MAX ? 0 : value;
    }

    int value = current;
    do {
        value += direction * option->step;
        if (value > option->max) value = option->min;
        if (value < option->min) value = option->max;
    } while (index == content_field_style && adjust_screen == content_layout_history
             && (value == content_style_grid_list || value == content_style_carousel_list));

    return value;
}

static void choose_scheme(const int index) {
    scheme_index = index;
    folder_custom_set_scheme(index ? schemes[index - 1] : "");
}

static void option_change(const int direction) {
    const int option = row_ids[option_selected];

    if (option == ROW_COLOUR) {
        choose_scheme((scheme_index + direction + scheme_total + 1) % (scheme_total + 1));
    } else if (option == ROW_SOURCE) {
        set_folder_source(!folder_source);
    } else {
        if (folder_mode) set_folder_source(1);

        int16_t *field = content_layout_value(current_layout(), option);
        *field = (int16_t) stepped_value(option, *field, direction);
    }

    play_sound(snd_navigate);
    panel_paint();
    rebuild_queue();
}

static void option_reset(void) {
    const int option = row_ids[option_selected];

    if (option == ROW_COLOUR) {
        choose_scheme(0);
    } else if (option == ROW_SOURCE) {
        set_folder_source(0);
    } else {
        if (folder_mode) set_folder_source(1);
        *content_layout_value(current_layout(), option) = (int16_t) content_layout_fields[option].fallback;
    }

    play_sound(snd_back);
    panel_paint();
    rebuild_queue();
}

static void save_layout(void) {
    if (folder_mode) {
        if (!folder_custom_save(adjust_folder, folder_source)) toast_message(lang.generic.save_fail, tst_wait_m);
        return;
    }

    if (memcmp(current_layout(), &layout_saved, sizeof(layout_saved)) == 0) return;

    if (!content_layout_save(&config)) toast_message(lang.generic.save_fail, tst_wait_m);
    refresh_config = 1;
}

static void leave(const int keep) {
    rebuild_flush();

    if (keep) {
        save_layout();
    } else if (!folder_mode) {
        *current_layout() = layout_saved;
    }

    if (!folder_mode) write_text_to_file(MUOS_PDI_LOAD, "w", CHAR, content_layout_screens[adjust_screen]);
    play_sound(snd_back);
    mux_input_stop();
}

static void handle_up(void) {
    if (msgbox_active) return;

    if (panel_shown()) {
        option_move(-1);
        return;
    }

    if (content_strip_nav(1, -1)) return;
    handle_list_nav_up();
}

static void handle_down(void) {
    if (msgbox_active) return;

    if (panel_shown()) {
        option_move(+1);
        return;
    }

    if (content_strip_nav(1, +1)) return;
    handle_list_nav_down();
}

static void handle_left(void) {
    if (msgbox_active) return;

    if (panel_shown()) {
        option_change(-1);
        return;
    }

    if (content_strip_nav(0, -1)) return;
    handle_list_nav_left();
}

static void handle_right(void) {
    if (msgbox_active) return;

    if (panel_shown()) {
        option_change(+1);
        return;
    }

    if (content_strip_nav(0, +1)) return;
    handle_list_nav_right();
}

static void handle_up_hold(void) {
    if (panel_shown()) {
        handle_up();
        return;
    }

    if (content_strip_active()) return;
    handle_list_nav_up_hold();
}

static void handle_down_hold(void) {
    if (panel_shown()) {
        handle_down();
        return;
    }

    if (content_strip_active()) return;
    handle_list_nav_down_hold();
}

static void handle_left_hold(void) {
    if (panel_shown()) {
        handle_left();
        return;
    }

    if (content_strip_nav(0, -1)) return;
    handle_list_nav_left_hold();
}

static void handle_right_hold(void) {
    if (panel_shown()) {
        handle_right();
        return;
    }

    if (content_strip_nav(0, +1)) return;
    handle_list_nav_right_hold();
}

static void handle_x(void) {
    if (msgbox_active || !panel_shown()) return;

    option_reset();
}

static void handle_y(void) {
    if (msgbox_active) return;

    panel_toggle();
}

static void handle_b(void) {
    if (hold_call) return;

    if (msgbox_active) {
        handle_msgbox_dismiss();
        return;
    }

    if (!panel_shown()) {
        panel_toggle();
        return;
    }

    leave(1);
}

static void handle_start(void) {
    if (msgbox_active || hold_call) return;

    leave(0);
}

static void handle_help(void) {
    if (msgbox_active || !panel_shown() || hold_call) return;

    play_sound(snd_info_open);
    show_info_box(option_name(row_ids[option_selected]), option_help(row_ids[option_selected]), 0);
}

int muxadjustscreen_main(void) {
    init_module(__func__);

    folder_mode = adjust_folder[0] != '\0';
    folder_source = 0;
    if (folder_mode) adjust_screen = content_layout_explore;

    current_layout();
    snprintf(mux_module, sizeof(mux_module), "%s", screen_modules[adjust_screen]);

    if (folder_mode) {
        folder_custom_load(adjust_folder);
        folder_source = content_layout_current(&config) == content_layout_folder_config();
        set_folder_source(1);
        load_schemes();
    } else {
        folder_custom_load(NULL);
    }

    row_total = 0;
    layout_saved = *current_layout();
    panel = NULL;
    option_selected = 0;
    rebuild_timer = NULL;
    rebuild_pending = 0;

    init_theme(1, 1);

    const char *screens[content_layout_count] = {
        lang.muxadjust.explore, lang.muxadjust.collection, lang.muxadjust.history
    };

    const char *folder_name = strrchr(adjust_folder, '/');
    init_ui_common_screen(
        &theme, &device, &lang, folder_mode ? (folder_name ? folder_name + 1 : adjust_folder) : screens[adjust_screen]
    );
    header_and_footer_setup();

    mux_set_data(ui_screen, mux_module);
    mux_text_set(ui_lbl_datetime, get_datetime());

    load_wallpaper(ui_screen, NULL, ui_img_wall, wall_general);
    init_fonts();

    build_samples();
    sample_build();
    panel_create();
    update_nav();
    overlay_display();

    init_timer(ui_gen_refresh_task, NULL);

    mux_input_options input_opts = {
        .swap_axis = 0,
        .press_handler =
            {
                [mux_input_b] = handle_b,
                [mux_input_x] = handle_x,
                [mux_input_y] = handle_y,
                [mux_input_start] = handle_start,
                [mux_input_dpad_up] = handle_up,
                [mux_input_dpad_down] = handle_down,
                [mux_input_dpad_left] = handle_left,
                [mux_input_dpad_right] = handle_right,
            },
        .release_handler =
            {
                [mux_input_menu] = handle_help,
            },
        .hold_handler = {
            [mux_input_dpad_up] = handle_up_hold,
            [mux_input_dpad_down] = handle_down_hold,
            [mux_input_dpad_left] = handle_left_hold,
            [mux_input_dpad_right] = handle_right_hold,
        }
    };

    list_nav_set_callbacks(sample_prev, sample_next);
    init_input(&input_opts, 1);
    orientation_introduce("muxadjustscreen", screens[adjust_screen], lang.muxadjust.overview);

    mux_input_task(&input_opts);

    if (rebuild_timer) mux_timer_stop(rebuild_timer);
    rebuild_timer = NULL;
    content_strip_end();
    content_layout_folder_use(0);
    free_items(&items, &item_count);

    return 0;
}
