#include <common/display/theme.h>
#include "ui_muxpass.h"

mux_item_t *ui_pass_rollers[PASSCODE_LEN];

static const char *roller_opts = "0\n1\n2\n3\n4\n5\n6\n7\n8\n9\nA\nB\nC\nD\nE\nF";

static mux_item_t *make_pass_roller(mux_item_t *parent, const mux_font_t *roller_font) {
    mux_item_t *r = mux_wheel_new(parent);

    mux_wheel_set_list(r, roller_opts);
    mux_set_size(r, 80, 320);
    mux_set_anchor(r, MUX_AT_CENTRE);

    mux_look_letter_gap(r, 0, MUX_BODY);
    mux_look_line_gap(r, 24, MUX_BODY);
    mux_look_text_side(r, MUX_TEXT_CENTRE, MUX_BODY);
    if (roller_font) mux_look_font(r, roller_font, MUX_BODY);
    mux_look_corner(r, 0, MUX_BODY);
    mux_look_back_colour(r, mux_hex(0xFFFFFF), MUX_BODY);
    mux_look_back_alpha(r, 0, MUX_BODY);
    mux_look_border_edges(r, MUX_EDGE_NONE, MUX_BODY);

    mux_look_outline_width(r, 2, MUX_BODY | MUX_FOCUSED);
    mux_look_outline_gap(r, 5, MUX_BODY | MUX_FOCUSED);

    apply_pass_theme(r);

    return r;
}

void init_muxpass(mux_item_t *ui_pnl_content, const mux_font_t *roller_font) {
    mux_set_flow(ui_pnl_content, MUX_FLOW_ACROSS_WRAP);
    mux_set_pack(ui_pnl_content, MUX_PACK_EVENLY, MUX_PACK_CENTRE, MUX_PACK_CENTRE);

    for (size_t i = 0; i < PASSCODE_LEN; i++) {
        ui_pass_rollers[i] = make_pass_roller(ui_pnl_content, roller_font);
    }
}
