#include <stdio.h>
#include <string.h>
#include <stdint.h>
#include <common/runtime/init.h>
#include <common/runtime/perf.h>
#include <common/runtime/log.h>
#include <common/display/theme.h>
#include <common/config/config.h>
#include <common/storage/fileio.h>
#include <common/display/image.h>
#include <common/ui/glyph.h>
#include <common/ui/cache.h>

int resolve_glyph_size(const int16_t runtime_size, const int16_t section_size, const int auto_px) {
    const int size = runtime_size == -2 ? section_size : runtime_size;

    if (size < 0) return -1; // native
    if (size == 0) return auto_px;

    return size;
}

void append_glyph_size_hint(char *embed, const size_t embed_size, const int size) {
    if (size == 0 || !embed) return;

    const char *dot = strrchr(embed, '.');
    if (!dot || strncasecmp(dot, ".svg", 4) != 0) return;

    const size_t n = strlen(embed);
    snprintf(embed + n, embed_size - n, "?%dx%d", size, size);
}

void resolve_grid_glyph_hint(const struct theme_config *theme, int *hint_w, int *hint_h, int *box_w, int *box_h) {
    int16_t grid_glyph = config.settings.themeopt.glyph_size_grid;
    if (grid_glyph == -2) grid_glyph = theme->glyph.grid;

    if (grid_glyph < 0) {
        *hint_w = *hint_h = -1;
        *box_w = *box_h = 0;
    } else if (grid_glyph == 0) {
        *hint_w = theme->grid.cell.width * 3 / 4;
        *hint_h = theme->grid.cell.height * 3 / 4;
        *box_w = *hint_w;
        *box_h = *hint_h;
    } else {
        *hint_w = *hint_h = grid_glyph;
        *box_w = *box_h = grid_glyph;
    }
}

void build_embed_path(char *embed, const size_t embed_size, const char *path, const int hint_w, const int hint_h) {
    const int written = snprintf(embed, embed_size, "%s", path);
    if (written < 0 || (size_t) written >= embed_size) {
        embed[0] = '\0';
        return;
    }

    const size_t len = strlen(path);
    if (len <= 4 || strcasecmp(path + len - 4, ".svg") != 0) return;

    snprintf(embed + written, embed_size - (size_t) written, "?%dx%d", hint_w, hint_h);
}

static void apply_glyph_scale_internal(
    mux_item_t *img, const char *embed, const int box_w, const int box_h, const int preserve_left
) {
    mux_image_set_zoom(img, MUX_FULL_SIZE);
    if (preserve_left) mux_clear_look(img, MUX_PROP_X, MUX_BODY);
    if (!embed || box_w <= 0 || box_h <= 0) return;

    const char *q = strchr(embed, '?');
    const size_t len = q ? (size_t) (q - embed) : strlen(embed);
    if (len >= 4 && strncasecmp(embed + len - 4, ".svg", 4) == 0) return;

    mux_image_info_t header;
    if (!mux_image_probe(embed, &header)) return;
    if (header.width <= 0 || header.height <= 0) return;

    const long zoom_w = (long) box_w * MUX_FULL_SIZE / header.width;
    const long zoom_h = (long) box_h * MUX_FULL_SIZE / header.height;
    long zoom = zoom_w < zoom_h ? zoom_w : zoom_h;

    if (zoom < 1) zoom = 1;
    if (zoom > 0xFFFF) zoom = 0xFFFF;

    mux_image_set_zoom(img, (uint16_t) zoom);

    if (preserve_left) {
        const int scaled_w = (int) header.width * zoom / MUX_FULL_SIZE;
        const int offset_x = (scaled_w - (int) header.width) / 2;
        mux_set_x(img, theme.list_default.glyph_padding_left + offset_x);
    }
}

void apply_glyph_scale(mux_item_t *img, const char *embed, const int box_w, const int box_h) {
    apply_glyph_scale_internal(img, embed, box_w, box_h, 0);
}

int glyph_explicit_px(const int16_t runtime_size, const int16_t section_size, const int16_t parent_height) {
    int size = runtime_size == -2 ? section_size : runtime_size;

    if (size == 0 && parent_height > 0) {
        size = (int16_t) (parent_height * 3 / 4);
    }

    return size > 0 ? size : 0;
}

void set_list_glyph_image(mux_item_t *img, const char *embed) {
    const uint64_t glyph_start = fe_perf_begin();

    mux_image_set(img, embed);
    const int px = glyph_explicit_px(config.settings.themeopt.glyph_size_list, theme.glyph.list, theme.mux.item.height);
    apply_glyph_scale_internal(img, embed, px, px, 1);

    fe_perf_end(fe_perf_stage_glyph, glyph_start);
}

void set_footer_glyph_image(mux_item_t *img, const char *embed) {
    mux_image_set(img, embed);
    const int px =
        glyph_explicit_px(config.settings.themeopt.glyph_size_footer, theme.glyph.footer, theme.footer.height);
    apply_glyph_scale(img, embed, px, px);
}

static int glyph_dir_exists(const char *base, const int with_dim, const char *mux_module) {
    char glyph_dir[MAX_BUFFER_SIZE];
    if (with_dim) {
        snprintf(glyph_dir, sizeof(glyph_dir), "%s/%sglyph/%s", base, mux_dim, mux_module);
    } else {
        snprintf(glyph_dir, sizeof(glyph_dir), "%s/glyph/%s", base, mux_module);
    }

    char cache_key[MAX_BUFFER_SIZE];
    snprintf(cache_key, sizeof(cache_key), "glyphdir:%s", glyph_dir);

    char cached_path[MAX_BUFFER_SIZE];
    const int cached = asset_cache_get(cache_key, cached_path, sizeof(cached_path));
    if (cached >= 0) return cached > 0;

    const int exists = dir_exist(glyph_dir);
    asset_cache_put(cache_key, glyph_dir, exists);

    return exists;
}

static const char *legacy_glyph_folder(const char *folder) {
    static const struct {
        const char *folder;
        const char *legacy;
    } moved[] = {
        {"muxadjust", "muxcustom"},
        {"muxmenuadjust", "muxcustom"},
    };

    for (size_t i = 0; i < A_SIZE(moved); i++) {
        if (strcmp(folder, moved[i].folder) == 0) return moved[i].legacy;
    }

    return NULL;
}

int get_glyph_file(const char *mux_module, const char *glyph_name, char *glyph_image_path, const size_t path_size) {
    char cache_key[MAX_BUFFER_SIZE];
    snprintf(cache_key, sizeof(cache_key), "glyph:%s/%s", mux_module, glyph_name);

    const int cached = asset_cache_get(cache_key, glyph_image_path, path_size);

    if (cached < 0) {
        const char *legacy = legacy_glyph_folder(mux_module);
        const struct {
            const char *base;
            const char *folder;
        } places[] = {
            {theme_base, mux_module},
            {theme_base, legacy},
            {INTERNAL_THEME, mux_module},
        };

        int ext_count;
        const char **exts = image_ext_list(&ext_count);

        glyph_image_path[0] = '\0';

        int found = 0;
        for (size_t p = 0; p < A_SIZE(places) && !found; p++) {
            if (!places[p].folder) continue;

            int dir_ok[2] = {-1, -1};
            for (int e = 0; e < ext_count && !found; e++) {
                for (int with_dim = 1; with_dim >= 0 && !found; with_dim--) {
                    if (dir_ok[with_dim] < 0) {
                        dir_ok[with_dim] = glyph_dir_exists(places[p].base, with_dim, places[p].folder);
                    }
                    if (!dir_ok[with_dim]) continue;

                    if (with_dim) {
                        snprintf(
                            glyph_image_path, path_size, "%s/%sglyph/%s/%s.%s", places[p].base, mux_dim,
                            places[p].folder, glyph_name, exts[e]
                        );
                    } else {
                        snprintf(
                            glyph_image_path, path_size, "%s/glyph/%s/%s.%s", places[p].base, places[p].folder,
                            glyph_name, exts[e]
                        );
                    }

                    LOG_DEBUG(mux_module, "Glyph path check: %s", glyph_image_path);
                    if (file_exist_nocase(glyph_image_path, glyph_image_path, path_size)) found = 1;
                }
            }
        }

        asset_cache_put(cache_key, glyph_image_path, found);
        if (!found) {
            LOG_DEBUG(mux_module, "Glyph not found: %s/%s", mux_module, glyph_name);
            return 0;
        }
    } else if (cached == 0) {
        LOG_DEBUG(mux_module, "Glyph not found (cached): %s/%s", mux_module, glyph_name);
        return 0;
    }

    LOG_DEBUG(mux_module, "Glyph found at: %s", glyph_image_path);
    return 1;
}

int get_glyph_path(
    const char *mux_module, const char *glyph_name, char *glyph_image_embed, const size_t glyph_image_embed_size
) {
    char glyph_image_path[MAX_BUFFER_SIZE];
    if (!get_glyph_file(mux_module, glyph_name, glyph_image_path, sizeof(glyph_image_path))) return 0;

    snprintf(glyph_image_embed, glyph_image_embed_size, "%s", glyph_image_path);
    append_glyph_size_hint(
        glyph_image_embed, glyph_image_embed_size,
        resolve_glyph_size(config.settings.themeopt.glyph_size_list, theme.glyph.list, theme.mux.item.height * 3 / 4)
    );

    return 1;
}

void apply_app_glyph(const char *app_folder, const char *glyph_name, mux_item_t *ui_lbl_item_glyph) {
    char cache_key[MAX_BUFFER_SIZE];
    snprintf(cache_key, sizeof(cache_key), "app_glyph:%s/%s", app_folder, glyph_name);

    char glyph_image_path[MAX_BUFFER_SIZE];
    const int cached = asset_cache_get(cache_key, glyph_image_path, sizeof(glyph_image_path));

    if (cached < 0) {
        int ext_count;
        const char **exts = image_ext_list(&ext_count);

        int found = 0;
        for (int e = 0; e < ext_count && !found; e++) {
            for (int with_dim = 1; with_dim >= 0 && !found; with_dim--) {
                if (with_dim) {
                    snprintf(
                        glyph_image_path, sizeof(glyph_image_path), "%s/glyph/%s%s.%s", app_folder, mux_dim, glyph_name,
                        exts[e]
                    );
                } else {
                    snprintf(
                        glyph_image_path, sizeof(glyph_image_path), "%s/glyph/%s.%s", app_folder, glyph_name, exts[e]
                    );
                }

                LOG_DEBUG(mux_module, "Application glyph path check: %s", glyph_image_path);
                if (file_exist_nocase(glyph_image_path, glyph_image_path, sizeof(glyph_image_path))) found = 1;
            }
        }

        asset_cache_put(cache_key, glyph_image_path, found);
        if (!found) {
            LOG_DEBUG(mux_module, "Application glyph not found: %s/%s", app_folder, glyph_name);
            return;
        }
    } else if (cached == 0) {
        LOG_DEBUG(mux_module, "Application glyph not found (cached): %s/%s", app_folder, glyph_name);
        return;
    }

    LOG_DEBUG(mux_module, "Application glyph found at: %s", glyph_image_path);

    char glyph_image_embed[MAX_BUFFER_SIZE];
    snprintf(glyph_image_embed, sizeof(glyph_image_embed), "%s", glyph_image_path);
    append_glyph_size_hint(
        glyph_image_embed, sizeof(glyph_image_embed),
        resolve_glyph_size(config.settings.themeopt.glyph_size_list, theme.glyph.list, theme.mux.item.height * 3 / 4)
    );

    set_list_glyph_image(ui_lbl_item_glyph, glyph_image_embed);
}

void get_app_grid_glyph(
    const char *app_folder, const char *glyph_name, const char *fallback_name, char *glyph_image_path,
    const size_t glyph_image_path_size
) {
    (void) fallback_name;

    if (!glyph_image_path || glyph_image_path_size == 0) return;
    if (!app_folder || !app_folder[0] || !glyph_name || !glyph_name[0]) return;

    char dim_clean[MAX_BUFFER_SIZE];
    dim_clean[0] = '\0';

    if (mux_dim[0]) {
        snprintf(dim_clean, sizeof(dim_clean), "%s", mux_dim);

        size_t len = strlen(dim_clean);
        while (len > 0 && dim_clean[len - 1] == '/') {
            dim_clean[--len] = '\0';
        }
    }

    char cache_key[MAX_BUFFER_SIZE];
    snprintf(cache_key, sizeof(cache_key), "app_grid:%s/%s/%s", app_folder, dim_clean, glyph_name);

    char image_path[MAX_BUFFER_SIZE];
    const int cached = asset_cache_get(cache_key, image_path, sizeof(image_path));

    if (cached < 0) {
        int ext_count;
        const char **exts = image_ext_list(&ext_count);

        int found = 0;
        for (int e = 0; e < ext_count && !found; e++) {
            if (dim_clean[0]) {
                snprintf(
                    image_path, sizeof(image_path), "%s/grid/%s/%s.%s", app_folder, dim_clean, glyph_name, exts[e]
                );
                LOG_DEBUG(mux_module, "Application grid image check: %s", image_path);
                if (file_exist_nocase(image_path, image_path, sizeof(image_path))) found = 1;
            }

            if (!found) {
                snprintf(image_path, sizeof(image_path), "%s/grid/%s.%s", app_folder, glyph_name, exts[e]);
                LOG_DEBUG(mux_module, "Application grid image check: %s", image_path);
                if (file_exist_nocase(image_path, image_path, sizeof(image_path))) found = 1;
            }
        }

        asset_cache_put(cache_key, image_path, found);
        if (!found) return;
    } else if (cached == 0) {
        return;
    }

    LOG_DEBUG(mux_module, "Application grid image found: %s", image_path);
    snprintf(glyph_image_path, glyph_image_path_size, "%s", image_path);
}
