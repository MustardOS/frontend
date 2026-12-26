#include <stddef.h>
#include <string.h>
#include <common/base/options.h>
#include <common/config/config.h>
#include <common/display/theme.h>
#include <common/runtime/init.h>
#include <common/ui/common.h>
#include <common/ui/footer.h>
#include <common/ui/glyph.h>

#define FOOTER_SCROLL_PAUSE_MS   1500
#define FOOTER_SCROLL_PX_PER_SEC 60
#define FOOTER_SCROLL_PAD_RIGHT  16

extern int ui_count_static;

static const struct {
    const char *glyph;
    const char *swapped;
    size_t look;
} button_info[nav_btn_total] = {
    [nav_btn_ud] = {"ud", "ud", offsetof(struct theme_config, nav.ud)},
    [nav_btn_lr] = {"lr", "lr", offsetof(struct theme_config, nav.lr)},
    [nav_btn_a] = {"a", "b", offsetof(struct theme_config, nav.a)},
    [nav_btn_b] = {"b", "a", offsetof(struct theme_config, nav.b)},
    [nav_btn_c] = {"c", "c", offsetof(struct theme_config, nav.c)},
    [nav_btn_x] = {"x", "y", offsetof(struct theme_config, nav.x)},
    [nav_btn_y] = {"y", "x", offsetof(struct theme_config, nav.y)},
    [nav_btn_z] = {"z", "z", offsetof(struct theme_config, nav.z)},
    [nav_btn_menu] = {"menu", "menu", offsetof(struct theme_config, nav.menu)},
    [nav_btn_start] = {"start", "start", offsetof(struct theme_config, nav.menu)},
};

static struct {
    mux_item_t *glyph;
    mux_item_t *text;
} footer[nav_btn_total];

static mux_px_t footer_last_content_w = -1;
static mux_px_t footer_last_inner_w = -1;
static const mux_item_t *footer_last_panel = NULL;

static const struct footer_glyph *button_look(const nav_button button) {
    return (const struct footer_glyph *) ((const char *) &theme + button_info[button].look);
}

static const char *button_glyph_name(const nav_button button) {
    return config.settings.remap.layout ? button_info[button].swapped : button_info[button].glyph;
}

const char *button_letter(const nav_button button) {
    static const char *letters[nav_btn_total] = {
        [nav_btn_a] = "A", [nav_btn_b] = "B", [nav_btn_x] = "X", [nav_btn_y] = "Y"
    };
    static const char *swapped[nav_btn_total] = {
        [nav_btn_a] = "B", [nav_btn_b] = "A", [nav_btn_x] = "Y", [nav_btn_y] = "X"
    };

    return config.settings.remap.layout ? swapped[button] : letters[button];
}

static void set_glyph_picture(mux_item_t *glyph, const char *glyph_name) {
    char path[MAX_BUFFER_SIZE] = "";
    char embed[MAX_BUFFER_SIZE] = "";
    if (!generate_image_embed(mux_dim, "footer", glyph_name, path, sizeof(path), embed, sizeof(embed))) return;

    const int size =
        resolve_glyph_size(config.settings.themeopt.glyph_size_footer, theme.glyph.footer, theme.footer.height * 3 / 4);
    append_glyph_size_hint(embed, sizeof(embed), size);
    set_footer_glyph_image(glyph, embed);
}

mux_item_t *create_footer_glyph(
    mux_item_t *parent, const char *glyph_name, const struct footer_glyph *look, const int add_hide_flag
) {
    mux_item_t *glyph = mux_image_new(parent);

    if (look->glyph_alpha > 0) set_glyph_picture(glyph, glyph_name);

    mux_set_width(glyph, MUX_HUG);
    mux_set_height(glyph, MUX_HUG);
    mux_set_anchor(glyph, MUX_AT_CENTRE);

    mux_look_image_alpha(glyph, look->glyph_alpha, MUX_BODY);
    mux_look_image_tint(glyph, mux_hex(look->glyph), MUX_BODY);
    mux_look_image_tint_alpha(glyph, look->glyph_recolour_alpha, MUX_BODY);

    mux_look_padding_left(glyph, theme.nav.spacing, MUX_BODY);
    mux_look_padding_right(glyph, 6, MUX_BODY);
    mux_look_padding_top(glyph, theme.font.footer_icon_pad_top * 2, MUX_BODY);
    mux_look_padding_bottom(glyph, theme.font.footer_icon_pad_bottom * 2, MUX_BODY);

    if (look->glyph_alpha == 0) mux_set_width(glyph, 0);
    if (add_hide_flag) mux_hide(glyph);

    return glyph;
}

mux_item_t *create_footer_text(mux_item_t *parent, const struct footer_glyph *look, const int add_hide_flag) {
    mux_item_t *text = mux_text_new(parent);

    mux_set_width(text, MUX_HUG);
    mux_set_height(text, MUX_HUG);
    mux_set_anchor(text, MUX_AT_CENTRE);
    mux_text_set(text, "");

    mux_look_text_colour(text, mux_hex(look->text), MUX_BODY);
    mux_look_text_alpha(text, look->text_alpha, MUX_BODY);

    mux_look_padding_left(text, 0, MUX_BODY);
    mux_look_padding_right(text, theme.nav.spacing, MUX_BODY);
    mux_look_padding_top(text, theme.font.footer_pad_top * 2, MUX_BODY);
    mux_look_padding_bottom(text, theme.font.footer_pad_bottom * 2, MUX_BODY);

    if (look->text_alpha == 0) mux_set_width(text, 0);
    if (add_hide_flag) mux_hide(text);

    return text;
}

mux_item_t *create_button_glyph(mux_item_t *parent, const nav_button button) {
    return create_footer_glyph(parent, button_glyph_name(button), button_look(button), 0);
}

mux_item_t *create_button_text(mux_item_t *parent, const nav_button button, const char *text) {
    mux_item_t *label = create_footer_text(parent, button_look(button), 0);
    mux_text_set(label, text);
    return label;
}

void create_button_hint(mux_item_t *parent, const nav_button button, const char *text) {
    if (!text || !text[0]) return;

    create_button_glyph(parent, button);
    create_button_text(parent, button, text);
}

void set_button_glyph(mux_item_t *glyph, const nav_button button) {
    set_glyph_picture(glyph, button_glyph_name(button));
}

void footer_reset(void) {
    memset(footer, 0, sizeof(footer));
}

static void add_button(const nav_button button) {
    if (footer[button].glyph) return;

    int32_t place = 0;
    for (nav_button before = nav_btn_end + 1; before < button; before++)
        if (footer[before].glyph) place += 2;

    footer[button].glyph = create_footer_glyph(ui_pnl_footer, button_glyph_name(button), button_look(button), 1);
    footer[button].text = create_footer_text(ui_pnl_footer, button_look(button), 1);

    mux_set_order(footer[button].glyph, place);
    mux_set_order(footer[button].text, place + 1);
}

void footer_recolour(void) {
    for (nav_button button = nav_btn_end + 1; button < nav_btn_total; button++) {
        if (!footer[button].glyph) continue;
        mux_look_image_tint(footer[button].glyph, mux_hex(button_look(button)->glyph), MUX_BODY);
        mux_look_text_colour(footer[button].text, mux_hex(button_look(button)->text), MUX_BODY);
    }
}

void footer_reload_glyphs(void) {
    for (nav_button button = nav_btn_end + 1; button < nav_btn_total; button++)
        if (footer[button].glyph) set_button_glyph(footer[button].glyph, button);

    footer_check_scroll();
}

void footer_force_visible(void) {
    for (nav_button button = nav_btn_end + 1; button < nav_btn_total; button++) {
        if (!footer[button].glyph) continue;
        if (!mux_image_get(footer[button].glyph)) set_button_glyph(footer[button].glyph, button);

        mux_look_image_alpha(footer[button].glyph, MUX_ALPHA_FULL, MUX_BODY);
        mux_look_text_alpha(footer[button].text, MUX_ALPHA_FULL, MUX_BODY);
        mux_set_width(footer[button].glyph, MUX_HUG);
        mux_set_width(footer[button].text, MUX_HUG);
    }
}

static int set_button_shown(const nav_button button, const int show) {
    if (!show && !footer[button].glyph) return 0;

    add_button(button);
    if (mux_is_hidden(footer[button].glyph) == !show) return 0;

    if (show) {
        mux_show(footer[button].glyph);
        mux_show(footer[button].text);
    } else {
        mux_hide(footer[button].glyph);
        mux_hide(footer[button].text);
    }

    return 1;
}

static int set_button_text(const nav_button button, const char *text) {
    if (!text || !text[0]) return 0;

    add_button(button);
    if (strcmp(mux_text_get(footer[button].text), text) == 0) return 0;

    mux_text_set(footer[button].text, text);
    return 1;
}

void nav_show(const nav_button button, const int show) {
    if (set_button_shown(button, show)) footer_check_scroll();
}

void nav_show_text(const nav_button button, const char *text) {
    const int worded = set_button_text(button, text);
    if (set_button_shown(button, text != NULL) || worded) footer_check_scroll();
}

int nav_shown(const nav_button button) {
    return footer[button].glyph && !mux_is_hidden(footer[button].glyph);
}

void setup_nav(const struct nav_bar *buttons) {
    for (size_t i = 0; buttons[i].button != nav_btn_end; i++) {
        if (buttons[i].needs_items && !ui_count_static) continue;

        set_button_text(buttons[i].button, buttons[i].text);
        set_button_shown(buttons[i].button, 1);
    }

    footer_check_scroll();
}

void nav_hide_all(void) {
    for (nav_button button = nav_btn_end + 1; button < nav_btn_total; button++)
        set_button_shown(button, 0);

    footer_reset_scroll();
}

static void footer_scroll_anim_cb(void *item, const int32_t x) {
    mux_item_t *panel = item;
    const mux_px_t delta = mux_get_scrolled_x(panel) - (mux_px_t) x;
    if (delta != 0) mux_scroll_by(panel, delta, 0, MUX_JUMP);
}

static void footer_scroll_home(void) {
    mux_motion_stop(ui_pnl_footer, footer_scroll_anim_cb);

    const mux_px_t shifted = mux_get_scrolled_x(ui_pnl_footer);
    if (shifted != 0) mux_scroll_by(ui_pnl_footer, shifted, 0, MUX_JUMP);
}

void footer_reset_scroll(void) {
    if (ui_pnl_footer && mux_exists(ui_pnl_footer)) footer_scroll_home();

    footer_last_content_w = -1;
    footer_last_inner_w = -1;
    footer_last_panel = NULL;
}

void footer_check_scroll(void) {
    if (!ui_pnl_footer) return;

    if (ui_pnl_footer != footer_last_panel) {
        footer_last_panel = ui_pnl_footer;
        footer_last_content_w = -1;
        footer_last_inner_w = -1;
    }

    mux_layout_now(ui_pnl_footer);

    mux_px_t content_w = 0;
    const uint32_t children = mux_get_child_count(ui_pnl_footer);
    for (uint32_t i = 0; i < children; i++) {
        const mux_item_t *child = mux_get_child(ui_pnl_footer, (int32_t) i);
        if (!child || mux_has_any_trait(child, MUX_HIDDEN | MUX_FLOATS)) continue;
        content_w += mux_get_width(child);
    }

    const mux_px_t footer_w = mux_get_width(ui_pnl_footer);
    if (content_w == footer_last_content_w && footer_w == footer_last_inner_w) return;

    footer_last_content_w = content_w;
    footer_last_inner_w = footer_w;

    footer_scroll_home();

    const mux_px_t inner_w = footer_w - mux_get_look_padding_left(ui_pnl_footer, MUX_BODY)
                             - mux_get_look_padding_right(ui_pnl_footer, MUX_BODY);
    const mux_px_t overflow = content_w - inner_w + FOOTER_SCROLL_PAD_RIGHT;

    if (overflow <= 4) return;

    uint32_t scroll_ms = (uint32_t) (overflow * 1000 / FOOTER_SCROLL_PX_PER_SEC);
    if (scroll_ms < 400) scroll_ms = 400;

    mux_motion_start(&(mux_motion_t) {.target = ui_pnl_footer,
                                      .apply = footer_scroll_anim_cb,
                                      .to = overflow,
                                      .time = scroll_ms,
                                      .delay = FOOTER_SCROLL_PAUSE_MS,
                                      .back_time = scroll_ms,
                                      .back_delay = FOOTER_SCROLL_PAUSE_MS,
                                      .times = MUX_FOREVER,
                                      .again_delay = FOOTER_SCROLL_PAUSE_MS,
                                      .curve = mux_curve_in_out});
}
