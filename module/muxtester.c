#include "muxshare.h"

#define STICK_AXE_MAX 32767
#define STICK_RAD_MIN 56
#define STICK_RAD_MAX 192
#define STICK_LBL_MIN 64
#define STICK_LBL_MAX 256
#define STICK_TRL_NUM 8

#define STICK_REDRAW_DELTA 128

#define STICK_OPA_OUT_SQR 20
#define STICK_OPA_OUT_CIR 90
#define STICK_OPA_AXIS    25
#define STICK_OPA_DZ_FILL 10
#define STICK_OPA_DZ_SQR  55
#define STICK_OPA_DZ_CIR  70
#define STICK_OPA_CENTRE  45

#define STICK_TRAIL_OPA_BASE  24
#define STICK_TRAIL_OPA_RANGE 96

#define STICK_PEAK_MIN_PCT 5
#define STICK_PEAK_MARKER  6

typedef struct {
    int16_t x;
    int16_t y;
} stick_sample_t;

typedef struct {
    mux_item_t *target;
    mux_item_t *label;

    int16_t x;
    int16_t y;
    int peak_x_pct;
    int peak_y_pct;

    stick_sample_t trail[STICK_TRL_NUM];
    int trail_count;
    int trail_index;
} stick_state_t;

static mux_px_t stick_radius_px;
static mux_px_t stick_deadzone_px;
static mux_px_t stick_dot_px;
static mux_px_t stick_edge_gap_px;
static mux_px_t stick_target_px;
static mux_px_t stick_label_gap_px;
static mux_px_t stick_panel_y_offset_px;
static mux_px_t stick_square_radius_px;

mux_item_t *ui_img_button;

static mux_item_t *ui_pnl_input_preview = NULL;
static mux_item_t *ui_pnl_stick_l = NULL;
static mux_item_t *ui_pnl_stick_r = NULL;

static stick_state_t stick_l = {0};
static stick_state_t stick_r = {0};

static int menu_icon_active = 0;
static int volume_up_active = 0;
static int volume_down_active = 0;

static const char *glyph[mux_input_count] = {
    // Gamepad buttons:
    [mux_input_a] = "btn_a",
    [mux_input_b] = "btn_b",
    [mux_input_c] = "btn_c",
    [mux_input_x] = "btn_x",
    [mux_input_y] = "btn_y",
    [mux_input_z] = "btn_z",
    [mux_input_l1] = "btn_l1",
    [mux_input_l2] = "btn_l2",
    [mux_input_l3] = "btn_l3",
    [mux_input_r1] = "btn_r1",
    [mux_input_r2] = "btn_r2",
    [mux_input_r3] = "btn_r3",
    [mux_input_select] = "btn_select",
    [mux_input_start] = "btn_start",
    [mux_input_switch] = "btn_switch",
    [mux_input_menu] = "btn_menu",

    // D-pad:
    [mux_input_dpad_up] = "dpad_up",
    [mux_input_dpad_down] = "dpad_down",
    [mux_input_dpad_left] = "dpad_left",
    [mux_input_dpad_right] = "dpad_right",

    [mux_input_ls_up] = NULL,
    [mux_input_ls_down] = NULL,
    [mux_input_ls_left] = NULL,
    [mux_input_ls_right] = NULL,
    [mux_input_rs_up] = NULL,
    [mux_input_rs_down] = NULL,
    [mux_input_rs_left] = NULL,
    [mux_input_rs_right] = NULL,

    // Volume buttons:
    [mux_input_vol_up] = "vol_up",
    [mux_input_vol_down] = "vol_down",
};

static int clamp_int(const int value, const int min, const int max) {
    if (value < min) return min;
    if (value > max) return max;

    return value;
}

static int axis_abs(const int16_t value) {
    const int v = value;

    return v < 0 ? -v : v;
}

static int axis_pct_signed(const int16_t value) {
    const int pct = (int) value * 100 / STICK_AXE_MAX;

    return clamp_int(pct, -100, 100);
}

static int axis_pct_abs(const int16_t value) {
    const int pct = axis_abs(value) * 100 / STICK_AXE_MAX;

    return clamp_int(pct, 0, 100);
}

static mux_px_t axis_to_px(const int16_t value) {
    int32_t px = (int32_t) value * stick_radius_px / STICK_AXE_MAX;

    if (px > stick_radius_px) px = stick_radius_px;
    if (px < -stick_radius_px) px = -stick_radius_px;

    return px;
}

static uint32_t isqrt_u32(uint32_t value) {
    uint32_t bit = UINT32_C(1) << 30;
    uint32_t root = 0;

    while (bit > value)
        bit >>= 2;

    while (bit) {
        if (value >= root + bit) {
            value -= root + bit;
            root = (root >> 1) + bit;
        } else {
            root >>= 1;
        }

        bit >>= 2;
    }

    return root;
}

static int stick_deadzone_raw(void) {
    if (stick_radius_px <= 0) return 0;

    return stick_deadzone_px * STICK_AXE_MAX / stick_radius_px;
}

static int stick_magnitude_raw(const int16_t x, const int16_t y) {
    const uint32_t ax = (uint32_t) axis_abs(x);
    const uint32_t ay = (uint32_t) axis_abs(y);

    return (int) isqrt_u32(ax * ax + ay * ay);
}

static int stick_magnitude_pct(const int16_t x, const int16_t y) {
    const int pct = stick_magnitude_raw(x, y) * 100 / STICK_AXE_MAX;

    return clamp_int(pct, 0, 142);
}

static const char *stick_state_text(const int16_t x, const int16_t y) {
    const int ax = axis_abs(x);
    const int ay = axis_abs(y);
    const int dz = stick_deadzone_raw();
    const int mag = stick_magnitude_raw(x, y);

    if (mag <= dz / 3) return TRS("CENTRE");
    if (mag <= dz) return TRS("DEADZONE");

    if (ax > dz * 2 && ay <= ax / 8) return TRS("SNAP-X");
    if (ay > dz * 2 && ax <= ay / 8) return TRS("SNAP-Y");

    const int max_axis = ax > ay ? ax : ay;
    const int diff = ax > ay ? ax - ay : ay - ax;

    if (ax > dz && ay > dz && diff <= max_axis / 5) return TRS("DIAG");
    if (max_axis >= STICK_AXE_MAX * 95 / 100) return TRS("EDGE");

    return TRS("ACTIVE");
}

static void reset_stick_state(stick_state_t *stick) {
    if (!stick) return;

    stick->x = 0;
    stick->y = 0;

    stick->peak_x_pct = 0;
    stick->peak_y_pct = 0;

    stick->trail_count = 0;
    stick->trail_index = 0;
}

static void update_stick_peak(stick_state_t *stick) {
    const int x_pct = axis_pct_abs(stick->x);
    const int y_pct = axis_pct_abs(stick->y);

    if (x_pct > stick->peak_x_pct) stick->peak_x_pct = x_pct;
    if (y_pct > stick->peak_y_pct) stick->peak_y_pct = y_pct;
}

static void push_stick_sample(stick_state_t *stick) {
    if (stick->trail_count < STICK_TRL_NUM) {
        stick->trail[stick->trail_count].x = stick->x;
        stick->trail[stick->trail_count].y = stick->y;

        stick->trail_count++;

        stick->trail_index = stick->trail_count % STICK_TRL_NUM;
        return;
    }

    stick->trail[stick->trail_index].x = stick->x;
    stick->trail[stick->trail_index].y = stick->y;

    stick->trail_index = (stick->trail_index + 1) % STICK_TRL_NUM;
}

static void show_icon(const char *name) {
    char path[MAX_BUFFER_SIZE];
    char embed[MAX_BUFFER_SIZE];

    generate_image_embed(mux_dim, mux_module, name, path, sizeof(path), embed, sizeof(embed));

    if (file_exist(path)) {
        mux_image_set(ui_img_button, embed);
    } else {
        mux_image_set(ui_img_button, &ui_img_blank);
    }

    if (ui_pnl_input_preview) mux_show(ui_pnl_input_preview);
}

static void clear_icon(void) {
    mux_image_set(ui_img_button, &ui_img_blank);

    if (ui_pnl_input_preview) mux_hide(ui_pnl_input_preview);
}

static void handle_volume_input(void) {
    const int up = file_exist(INPUT_TEST_VOL_UP);
    const int down = file_exist(INPUT_TEST_VOL_DOWN);

    if (up && !volume_up_active) {
        mux_hide(ui_lbl_screen_message);
        show_icon("vol_up");
    } else if (down && !volume_down_active) {
        mux_hide(ui_lbl_screen_message);
        show_icon("vol_down");
    } else if (!up && !down && (volume_up_active || volume_down_active)) {
        clear_icon();
    }

    volume_up_active = up;
    volume_down_active = down;
}

typedef struct {
    mux_painter_t *ctx;
    mux_px_t x, y;
    mux_shadow_t shadow;
} board_t;

static void
draw_box(const board_t *board, const int x, const int y, const int w, const int h, const mux_box_look_t *look) {
    const mux_rect_t area = {board->x + x, board->y + y, board->x + x + w - 1, board->y + y + h - 1};
    mux_box_look_t box = *look;
    if (board->shadow.enabled) {
        box.back_colour = box.border_colour = board->shadow.colour;
        box.back_alpha = (mux_alpha_t) (box.back_alpha * board->shadow.alpha / MUX_ALPHA_FULL);
        box.border_alpha = (mux_alpha_t) (box.border_alpha * board->shadow.alpha / MUX_ALPHA_FULL);
    }
    mux_draw_box(board->ctx, &box, &area);
}

static void draw_cross(
    const board_t *board, const int centre, const int reach, const mux_colour_t colour, const mux_alpha_t alpha
) {
    mux_box_look_t line;
    mux_box_look_init(&line);
    line.back_colour = colour;
    line.back_alpha = alpha;
    draw_box(board, centre - reach, centre, reach * 2, 1, &line);
    draw_box(board, centre, centre - reach, 1, reach * 2, &line);
}

static void draw_outer_guides(const board_t *board, const int target, const mux_colour_t ring_col) {
    mux_box_look_t box_look;

    mux_box_look_init(&box_look);
    box_look.back_alpha = MUX_ALPHA_NONE;
    box_look.border_width = 2;
    box_look.border_colour = ring_col;
    box_look.border_alpha = STICK_OPA_OUT_SQR;
    box_look.corner = stick_square_radius_px;
    draw_box(board, 1, 1, target - 2, target - 2, &box_look);

    mux_box_look_init(&box_look);
    box_look.back_alpha = MUX_ALPHA_NONE;
    box_look.border_width = 2;
    box_look.border_colour = ring_col;
    box_look.border_alpha = STICK_OPA_OUT_CIR;
    box_look.corner = MUX_ROUND;
    draw_box(board, 1, 1, target - 2, target - 2, &box_look);
}

static void draw_deadzone_guides(const board_t *board, int centre, int deadzone, mux_colour_t ring_col) {
    int inner = deadzone * 2;
    int inner_pos = centre - deadzone;

    mux_box_look_t box_look;

    mux_box_look_init(&box_look);
    box_look.back_colour = ring_col;
    box_look.back_alpha = STICK_OPA_DZ_FILL;
    box_look.border_width = 1;
    box_look.border_colour = ring_col;
    box_look.border_alpha = STICK_OPA_DZ_SQR;
    box_look.corner = stick_square_radius_px;
    draw_box(board, inner_pos, inner_pos, inner, inner, &box_look);

    mux_box_look_init(&box_look);
    box_look.back_colour = ring_col;
    box_look.back_alpha = STICK_OPA_DZ_FILL;
    box_look.border_width = 1;
    box_look.border_colour = ring_col;
    box_look.border_alpha = STICK_OPA_DZ_CIR;
    box_look.corner = MUX_ROUND;
    draw_box(board, inner_pos, inner_pos, inner, inner, &box_look);

    int centre_mark = deadzone / 3;
    if (centre_mark < 8) centre_mark = 8;

    draw_cross(board, centre, centre_mark, ring_col, STICK_OPA_CENTRE);
}

static void draw_stick_trail(
    const board_t *board, const stick_state_t *stick, const int centre, const int dot, const mux_colour_t dot_col
) {
    if (stick->trail_count <= 1) return;

    int trail_dot = dot / 2;
    if (trail_dot < 6) trail_dot = 6;

    const int start = stick->trail_count < STICK_TRL_NUM ? 0 : stick->trail_index;

    for (int i = 0; i < stick->trail_count; i++) {
        const int idx = (start + i) % STICK_TRL_NUM;
        const int alpha = STICK_TRAIL_OPA_BASE + (i + 1) * STICK_TRAIL_OPA_RANGE / stick->trail_count;

        const int x = centre + axis_to_px(stick->trail[idx].x) - trail_dot / 2;
        const int y = centre + axis_to_px(stick->trail[idx].y) - trail_dot / 2;

        mux_box_look_t box_look;
        mux_box_look_init(&box_look);

        box_look.back_colour = dot_col;
        box_look.back_alpha = (mux_alpha_t) alpha;
        box_look.border_width = 0;
        box_look.corner = MUX_ROUND;

        draw_box(board, x, y, trail_dot, trail_dot, &box_look);
    }
}

static void draw_peak_markers(
    const board_t *board, const stick_state_t *stick, const int centre, const int radius, const mux_colour_t peak_col
) {
    if (stick->peak_x_pct < STICK_PEAK_MIN_PCT && stick->peak_y_pct < STICK_PEAK_MIN_PCT) return;

    mux_box_look_t marker;
    mux_box_look_init(&marker);

    marker.back_colour = peak_col;
    marker.back_alpha = MUX_ALPHA(60);
    marker.border_width = 0;
    marker.corner = MUX_ROUND;

    const int sz = STICK_PEAK_MARKER;
    const int half = sz / 2;

    if (stick->peak_x_pct >= STICK_PEAK_MIN_PCT) {
        const int px = centre + radius * stick->peak_x_pct / 100 - half;
        const int py = centre - half;
        draw_box(board, px, py, sz, sz, &marker);

        const int px_neg = centre - radius * stick->peak_x_pct / 100 - half;
        draw_box(board, px_neg, py, sz, sz, &marker);
    }

    if (stick->peak_y_pct >= STICK_PEAK_MIN_PCT) {
        const int px = centre - half;
        const int py = centre + radius * stick->peak_y_pct / 100 - half;
        draw_box(board, px, py, sz, sz, &marker);

        const int py_neg = centre - radius * stick->peak_y_pct / 100 - half;
        draw_box(board, px, py_neg, sz, sz, &marker);
    }
}

static void draw_stick_dot(
    const board_t *board, const int target, const int centre, const int dot, const int16_t x, const int16_t y,
    const mux_colour_t dot_col
) {
    int dot_x = centre + axis_to_px(x) - dot / 2;
    int dot_y = centre + axis_to_px(y) - dot / 2;

    if (dot_x < 0) dot_x = 0;
    if (dot_y < 0) dot_y = 0;

    if (dot_x > target - dot) dot_x = target - dot;
    if (dot_y > target - dot) dot_y = target - dot;

    mux_box_look_t box_look;
    mux_box_look_init(&box_look);

    box_look.back_colour = dot_col;
    box_look.back_alpha = MUX_ALPHA_FULL;
    box_look.border_width = 0;
    box_look.corner = MUX_ROUND;

    draw_box(board, dot_x, dot_y, dot, dot, &box_look);
}

static void draw_board(const board_t *board, const stick_state_t *stick) {
    const int target = stick_target_px;
    const int centre = target / 2;
    const mux_colour_t ring_col = mux_hex(theme.message.border);
    const mux_colour_t dot_col = mux_hex(theme.list_default.text);

    draw_outer_guides(board, target, ring_col);
    draw_cross(board, centre, centre, ring_col, STICK_OPA_AXIS);
    draw_deadzone_guides(board, centre, stick_deadzone_px, ring_col);
    draw_stick_trail(board, stick, centre, stick_dot_px, dot_col);
    draw_peak_markers(board, stick, centre, stick_radius_px, ring_col);
    draw_stick_dot(board, target, centre, stick_dot_px, stick->x, stick->y, dot_col);
}

static void draw_stick(mux_signal_t *event) {
    const stick_state_t *stick = event->data;
    if (stick_target_px <= 0 || stick_deadzone_px <= 0 || stick_dot_px <= 0) return;

    mux_rect_t area;
    mux_get_rect(event->item, &area);
    mux_painter_t *ctx = mux_signal_painter(event);
    const mux_shadow_t shadow = mux_get_image_shadow(event->item);
    if (shadow.enabled) draw_board(&(board_t) {ctx, area.left + shadow.x, area.top + shadow.y, shadow}, stick);
    draw_board(&(board_t) {.ctx = ctx, .x = area.left, .y = area.top}, stick);
}

static void set_stick_value_label(const stick_state_t *stick) {
    if (!stick->label) return;

    char value[160];
    snprintf(
        value, sizeof(value),
        "X:%6d %4d%%\n"
        "Y:%6d %4d%%\n"
        "M:%3d%% %s\n"
        "PX:%3d%% PY:%3d%%",
        stick->x, axis_pct_signed(stick->x), stick->y, axis_pct_signed(stick->y),
        stick_magnitude_pct(stick->x, stick->y), stick_state_text(stick->x, stick->y), stick->peak_x_pct,
        stick->peak_y_pct
    );

    mux_text_set(stick->label, value);
}

static void update_stick_canvas(stick_state_t *stick, const int16_t x, const int16_t y) {
    if (!stick || !stick->target) return;

    const int dx = (int) x - (int) stick->x;
    const int dy = (int) y - (int) stick->y;

    if (dx > -STICK_REDRAW_DELTA && dx < STICK_REDRAW_DELTA && dy > -STICK_REDRAW_DELTA && dy < STICK_REDRAW_DELTA)
        return;

    stick->x = x;
    stick->y = y;

    update_stick_peak(stick);
    push_stick_sample(stick);

    mux_repaint(stick->target);
    set_stick_value_label(stick);
}

static void handle_input(const mux_input_type type, const mux_input_action action) {
    if (action == mux_input_press) {
        if (!glyph[type]) return;

        mux_hide(ui_lbl_screen_message);
        show_icon(glyph[type]);
    } else if (action == mux_input_release) {
        if (glyph[type]) clear_icon();
    }
}

static void handle_analogue(const int16_t ls_x, const int16_t ls_y, const int16_t rs_x, const int16_t rs_y) {
    update_stick_canvas(&stick_l, ls_x, ls_y);
    if (device.board.has_stick >= 2) update_stick_canvas(&stick_r, rs_x, rs_y);
}

static void handle_idle(void) {
    ui_common_handle_idle();
    handle_volume_input();

    if (board_is(board_special_g350) && g350_menu_pressed) {
        if (!menu_icon_active) {
            show_icon("btn_menu");
            menu_icon_active = 1;
        }
    } else if (menu_icon_active) {
        clear_icon();
        menu_icon_active = 0;
    }
}

static void handle_quit(void) {
    write_text_to_file(MUOS_PDI_LOAD, "w", CHAR, "tester");
    if (config.boot.factory_reset) load_mux("installer");

    mux_input_stop();
}

static void create_input_preview_panel(mux_item_t *parent, const int shorter) {
    int preview = shorter / 4;

    if (preview < 96) preview = 96;
    if (preview > 240) preview = 240;

    ui_pnl_input_preview = mux_box_new(parent);
    mux_clear_looks(ui_pnl_input_preview);
    mux_set_size(ui_pnl_input_preview, preview, preview);
    mux_place(ui_pnl_input_preview, MUX_AT_CENTRE, 0, -32);
    mux_look_corner(ui_pnl_input_preview, stick_square_radius_px * 2, MUX_BODY);
    mux_look_back_colour(ui_pnl_input_preview, mux_hex(0x000000), MUX_BODY);
    mux_look_back_alpha(ui_pnl_input_preview, 0, MUX_BODY);
    mux_look_border_width(ui_pnl_input_preview, 0, MUX_BODY);
    mux_look_border_alpha(ui_pnl_input_preview, MUX_ALPHA_NONE, MUX_BODY);
    mux_clear_trait(ui_pnl_input_preview, MUX_SCROLLS);
    mux_hide(ui_pnl_input_preview);
}

static mux_item_t *
create_stick_target(mux_item_t *parent, const mux_anchor_t align, const mux_px_t x_offset, stick_state_t *stick) {
    if (!stick) return NULL;

    const mux_px_t panel_h = stick_target_px + stick_label_gap_px;

    mux_item_t *panel = mux_box_new(parent);
    mux_clear_looks(panel);
    mux_set_size(panel, stick_target_px, panel_h);
    mux_place(panel, align, x_offset, stick_panel_y_offset_px);
    mux_look_back_alpha(panel, MUX_ALPHA_NONE, MUX_BODY);
    mux_clear_trait(panel, MUX_SCROLLS);

    stick->target = mux_box_new(panel);
    mux_clear_looks(stick->target);
    mux_set_size(stick->target, stick_target_px, stick_target_px);
    mux_clear_trait(stick->target, MUX_SCROLLS);
    mux_listen(stick->target, MUX_ON_PAINT, draw_stick, stick);

    stick->label = mux_text_new(panel);
    mux_set_width(stick->label, stick_target_px);
    mux_text_set_fit(stick->label, MUX_FIT_WRAP);
    mux_look_text_side(stick->label, MUX_TEXT_CENTRE, MUX_BODY);
    mux_look_line_gap(stick->label, 0, MUX_BODY);
    mux_look_text_colour(stick->label, mux_hex(theme.list_default.text), MUX_BODY);
    mux_look_text_alpha(stick->label, theme.list_default.text_alpha, MUX_BODY);
    mux_place(stick->label, MUX_AT_BOTTOM, 0, 0);

    set_stick_value_label(stick);

    return panel;
}

static void init_elements(void) {
    header_and_footer_setup();

    const struct screen_dimension dims = get_device_dimensions();
    const int w = dims.width;
    const int h = dims.height;
    const int shorter = w < h ? w : h;

    const int chrome_reserve = h / 8 * 2;
    const int label_reserve = STICK_LBL_MIN;
    const int max_target_h = h - chrome_reserve - label_reserve;
    const int radius_from_h = max_target_h / 2;
    const int radius_from_w = shorter / 5;

    int radius = radius_from_h < radius_from_w ? radius_from_h : radius_from_w;
    radius = clamp_int(radius, STICK_RAD_MIN, STICK_RAD_MAX);

    stick_panel_y_offset_px = -16;

    stick_radius_px = radius;
    stick_target_px = radius * 2;

    stick_square_radius_px = clamp_int(radius / 12, 4, 16);
    stick_label_gap_px = clamp_int(radius * 3 / 2, STICK_LBL_MIN, STICK_LBL_MAX);

    int deadzone = radius / 4;
    if (deadzone < 18) deadzone = 18;
    stick_deadzone_px = deadzone;

    int dot = radius / 5;
    if (dot < 14) dot = 14;
    stick_dot_px = dot;

    int edge_gap = w / 40;
    if (edge_gap < 18) edge_gap = 18;
    if (edge_gap > 64) edge_gap = 64;
    stick_edge_gap_px = edge_gap;

    create_input_preview_panel(ui_screen, shorter);

    ui_img_button = mux_image_new(ui_screen);
    mux_image_set(ui_img_button, &ui_img_blank);
    mux_place(ui_img_button, MUX_AT_CENTRE, 0, -32);
    mux_look_image_tint(ui_img_button, mux_hex(theme.list_default.glyph_recolour), MUX_BODY);
    mux_look_image_tint_alpha(ui_img_button, theme.list_default.glyph_recolour_alpha, MUX_BODY);

    if (device.board.has_stick == 1) {
        reset_stick_state(&stick_l);

        ui_pnl_stick_l = create_stick_target(ui_screen, MUX_AT_LEFT, stick_edge_gap_px, &stick_l);

        if (ui_pnl_stick_l) mux_to_front(ui_pnl_stick_l);
    } else if (device.board.has_stick >= 2) {
        reset_stick_state(&stick_l);
        reset_stick_state(&stick_r);

        ui_pnl_stick_l = create_stick_target(ui_screen, MUX_AT_LEFT, stick_edge_gap_px, &stick_l);
        ui_pnl_stick_r = create_stick_target(ui_screen, MUX_AT_RIGHT, -stick_edge_gap_px, &stick_r);

        if (ui_pnl_stick_l) mux_to_front(ui_pnl_stick_l);
        if (ui_pnl_stick_r) mux_to_front(ui_pnl_stick_r);
    }

    if (ui_pnl_input_preview) mux_to_front(ui_pnl_input_preview);
    mux_to_front(ui_img_button);

    mux_text_set(ui_lbl_message, config.settings.remap.layout ? lang.muxtester.quit_alt : lang.muxtester.quit);
    mux_show(ui_pnl_message);
    mux_set_y(ui_pnl_message, -12);

    mux_hide(ui_pnl_footer);

    overlay_display();
}

int muxtester_main(void) {
    init_module(__func__);
    init_theme(0, 0);

    init_ui_common_screen(&theme, &device, &lang, lang.muxinfo.tester);

    mux_set_data(ui_screen, mux_module);
    mux_text_set(ui_lbl_datetime, get_datetime());

    load_wallpaper(ui_screen, NULL, ui_img_wall, wall_general);

    init_fonts();
    init_elements();

    init_timer(NULL, NULL);

    mux_input_options input_opts = {
        .hold_disabled = 1,
        .input_handler = handle_input,
        .idle_handler = handle_idle,
        .combo = {{
            .type_mask = BIT(mux_input_dpad_down) | BIT(config.settings.remap.layout ? mux_input_a : mux_input_b),
            .press_handler = handle_quit,
            .hold_handler = handle_quit,
        }},
        .combo_count = 1
    };

    init_input(&input_opts, 0);

    input_opts.remap_to_dpad = 0;
    input_opts.analogue_handler = device.board.has_stick ? handle_analogue : NULL;

    mux_input_task(&input_opts);

    remove(INPUT_TEST_ACTIVE);
    remove(INPUT_TEST_VOL_UP);
    remove(INPUT_TEST_VOL_DOWN);

    stick_l.target = NULL;
    stick_r.target = NULL;

    return 0;
}
