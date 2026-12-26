#include <common/ui/empty_state.h>
#include <common/base/options.h>
#include <common/ui/common.h>
#include <common/ui/glyph.h>

#define EMPTY_STATE_WIDTH_PCT 80

static mux_item_t *panel = NULL;
static mux_item_t *lbl_headline = NULL;
static mux_item_t *lbl_guidance = NULL;
static mux_item_t *action_row = NULL;
static mux_item_t *action_glyph = NULL;
static mux_item_t *action_label = NULL;

void empty_state_reset(void) {
    panel = NULL;

    lbl_headline = NULL;
    lbl_guidance = NULL;

    action_row = NULL;
    action_glyph = NULL;
    action_label = NULL;
}

static int usable(void) {
    if (panel && mux_exists(panel)) return 1;
    if (!ui_screen || !mux_exists(ui_screen)) return 0;

    empty_state_init(&theme, &device, ui_screen);
    return panel != NULL;
}

void empty_state_init(struct theme_config *t, struct mux_device *d, mux_item_t *parent) {
    panel = NULL;

    lbl_headline = NULL;
    lbl_guidance = NULL;

    action_row = NULL;
    action_glyph = NULL;
    action_label = NULL;

    panel = mux_box_new(parent);
    mux_set_width(panel, d->mux.width * EMPTY_STATE_WIDTH_PCT / 100);
    mux_set_height(panel, MUX_HUG);
    mux_set_anchor(panel, MUX_AT_CENTRE);
    mux_clear_trait(panel, MUX_SCROLLS);
    mux_hide(panel);

    mux_look_back_alpha(panel, MUX_ALPHA_NONE, MUX_BODY);
    mux_look_border_width(panel, 0, MUX_BODY);
    mux_look_padding(panel, 0, MUX_BODY);
    mux_look_row_gap(panel, 10, MUX_BODY);

    mux_set_layout(panel, MUX_AS_FLOW);
    mux_set_flow(panel, MUX_FLOW_DOWN);
    mux_set_pack(panel, MUX_PACK_CENTRE, MUX_PACK_CENTRE, MUX_PACK_CENTRE);

    lbl_headline = mux_text_new(panel);
    mux_set_width(lbl_headline, MUX_PERCENT(100));
    mux_text_set_fit(lbl_headline, MUX_FIT_WRAP);
    mux_look_text_colour(lbl_headline, mux_hex(t->list_default.text), MUX_BODY);
    mux_look_text_alpha(lbl_headline, t->list_default.text_alpha, MUX_BODY);
    mux_look_text_side(lbl_headline, MUX_TEXT_CENTRE, MUX_BODY);
    mux_text_set(lbl_headline, "");

    // TODO: Will eventually have to make this theme based - it's the helpful description
    // TODO: underneath the main "Content not found" messages etc.
    lbl_guidance = mux_text_new(panel);
    mux_set_width(lbl_guidance, MUX_PERCENT(100));
    mux_text_set_fit(lbl_guidance, MUX_FIT_WRAP);
    mux_look_text_colour(lbl_guidance, mux_hex(t->list_default.text), MUX_BODY);
    mux_look_text_alpha(lbl_guidance, 150, MUX_BODY);
    mux_look_text_side(lbl_guidance, MUX_TEXT_CENTRE, MUX_BODY);
    mux_text_set(lbl_guidance, "");

    action_row = mux_box_new(panel);
    mux_set_width(action_row, MUX_HUG);
    mux_set_height(action_row, MUX_HUG);
    mux_clear_trait(action_row, MUX_SCROLLS);
    mux_look_back_alpha(action_row, MUX_ALPHA_NONE, MUX_BODY);
    mux_look_border_width(action_row, 0, MUX_BODY);
    mux_look_padding(action_row, 0, MUX_BODY);
    mux_set_flow(action_row, MUX_FLOW_ACROSS);
    mux_set_pack(action_row, MUX_PACK_CENTRE, MUX_PACK_CENTRE, MUX_PACK_CENTRE);
    mux_hide(action_row);

    action_glyph = create_button_glyph(action_row, nav_btn_x);
    action_label = create_button_text(action_row, nav_btn_x, "");
    mux_text_set(action_label, "");
}

void empty_state_show_action(const char *headline, const char *guidance, const nav_button button, const char *label) {
    empty_state_show(headline, guidance);

    if (!usable() || !label || !label[0]) return;

    set_button_glyph(action_glyph, button);

    mux_text_set(action_label, label);
    mux_show(action_row);
}

void empty_state_show(const char *headline, const char *guidance) {
    if (!usable()) return;

    mux_hide(action_row);
    mux_text_set(lbl_headline, headline ? headline : "");

    if (guidance && guidance[0]) {
        mux_text_set(lbl_guidance, guidance);
        mux_show(lbl_guidance);
    } else {
        mux_hide(lbl_guidance);
    }

    mux_show(panel);
    mux_to_front(panel);
}

void empty_state_hide(void) {
    if (!panel || !mux_exists(panel)) return;

    mux_hide(panel);
}
