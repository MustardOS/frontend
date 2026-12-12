#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <common/display/theme_base.h>
#include <common/base/options.h>
#include <common/config/config.h>
#include <common/runtime/init.h>
#include <common/storage/fileio.h>
#include <common/base/strutil.h>
#include <common/runtime/log.h>

const char *theme_base;

int theme_version_compatible(const char *theme_version) {
    if (!theme_version || !*theme_version) return 0;
    if (str_startswith(config.system.version, theme_version)) return 1;

    FILE *compat = fopen(OPT_PATH "share/conf/theme.compat", "r");
    if (!compat) return 0;

    char line[MAX_BUFFER_SIZE];
    int compatible = 0;
    while (!compatible && fgets(line, sizeof(line), compat)) {
        line[strcspn(line, "\r\n")] = '\0';
        compatible = line[0] && str_startswith(line, theme_version);
    }

    fclose(compat);
    return compatible;
}

const char *get_theme_base(void) {
    static char storage_theme[MAX_BUFFER_SIZE];
    char theme_version_file[MAX_BUFFER_SIZE];

    const char *paths[2];
    int path_count = 0;

    if (!config.boot.factory_reset && strcasecmp(config.theme.active, "MustardOS") != 0) {
        const int written =
            snprintf(storage_theme, sizeof(storage_theme), RUN_STORAGE_PATH "theme/%s", config.theme.active);
        if (written > 0 && (size_t) written < sizeof(storage_theme)) paths[path_count++] = storage_theme;
    }

    paths[path_count++] = INTERNAL_THEME;

    for (int p = 0; p < path_count; p++) {
        snprintf(theme_version_file, sizeof(theme_version_file), "%s/version.txt", paths[p]);
        if (!file_exist(theme_version_file)) continue;

        char *theme_version = read_line_char_from(theme_version_file, 1);
        if (!theme_version || !*theme_version) {
            free(theme_version);
            continue;
        }

        if (theme_version_compatible(theme_version)) {
            free(theme_version);
            return paths[p];
        }

        LOG_WARN(mux_module, "Incompatible Theme Detected (%s): %s", paths[p], theme_version);
        free(theme_version);
        break;
    }

    LOG_WARN(mux_module, "Missing or incompatible theme version, falling back to internal");
    return INTERNAL_THEME;
}
