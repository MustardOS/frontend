#include "muxshare.h"

int muxsplash_main(char *splash_image, const int apply_recolour) {
    init_module(__func__);
    init_theme(0, 0);

    init_ui_common_screen(&theme, &device, &lang, "");
    mux_hide(ui_pnl_header);
    mux_hide(ui_pnl_footer);

    char init_wall[MAX_BUFFER_SIZE];
    snprintf(init_wall, sizeof(init_wall), "%s", splash_image);

    mux_image_info_t wall_hdr;
    if (mux_image_probe(init_wall, &wall_hdr)) {
        mux_image_set(ui_img_wall, init_wall);
    } else {
        mux_image_set(ui_img_wall, &ui_img_blank);
    }

    if (apply_recolour && theme.image_list.recolour_alpha > 0) {
        mux_look_image_tint(ui_img_wall, mux_hex(theme.image_list.recolour), MUX_BODY);
        mux_look_image_tint_alpha(ui_img_wall, theme.image_list.recolour_alpha, MUX_BODY);
    }

    watermark(ui_screen);

    overlay_image = mux_image_new(ui_screen);
    load_overlay_image(ui_screen, overlay_image);

    // Fill every display buffer, the panel keeps whichever one we exit on
    refresh_screen(ui_screen, 3);

    return 0;
}
