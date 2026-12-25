#include <ctype.h>
#include <dirent.h>
#include <limits.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <GLES2/gl2.h>
#include <common/config/config.h>
#include <common/display/language.h>
#include <common/storage/fileio.h>
#include <common/config/ini.h>
#include <common/runtime/init.h>
#include <common/runtime/log.h>
#include "colour.h"
#include "../core/perf.h"
#include "gl_dispatch.h"
#include "hw_render.h"
#include "../core/muxretro.h"
#include "../core/paths.h"
#include "../settings/settings.h"

typedef struct {
    int enabled;
    float matrix[9];
} colour_filter_matrix_t;

static char (*filter_names)[64];
static char (*filter_labels)[64];
static char (*filter_keys)[64];
static int filter_count = 0;

static char (*shader_names)[64];
static char (*shader_labels)[64];
static char (*shader_keys)[64];
static enum colour_shader_cost *shader_cost;
static enum colour_shader_cost *shader_cost_720p;
static enum colour_shader_cost *shader_cost_1080p;
static enum colour_shader_compatibility *shader_compatibility;
static int shader_count = 0;

static int filter_loaded_index = -1;
static colour_filter_matrix_t filter_current;

static const char *vs_src = "attribute vec2 a_pos;"
                            "attribute vec2 a_uv;"
                            "varying highp vec2 v_uv;"

                            "void main(){"
                            "    gl_Position = vec4(a_pos, 0.0, 1.0);"
                            "    v_uv = a_uv;"
                            "}";

static const char *fs_src = "#ifdef GL_FRAGMENT_PRECISION_HIGH\n"
                            "precision highp float;\n"
                            "#else\n"
                            "precision mediump float;\n"
                            "#endif\n"
                            "uniform sampler2D u_tex;"
                            "uniform vec2 u_sample_src_size;"
                            "uniform vec2 u_sample_dst_size;"
                            "uniform vec2 u_uv_extent;"
                            "uniform int u_area_scale_enabled;"
                            "uniform float u_brightness;"
                            "uniform float u_contrast;"
                            "uniform float u_saturation;"
                            "uniform float u_cosH;"
                            "uniform float u_sinH;"
                            "uniform int u_colour_enabled;"
                            "uniform int u_gamma_enabled;"
                            "uniform float u_gamma_inv;"
                            "uniform mat3 u_filter;"
                            "uniform int u_filter_enabled;"
                            "uniform int u_vig_shape;"
                            "uniform vec2 u_vig_centre;"
                            "uniform vec2 u_vig_scale;"
                            "uniform vec2 u_vig_ramp;"
                            "uniform float u_vig_tone;"
                            "uniform float u_vig_amount;"
                            "\n#ifdef GL_FRAGMENT_PRECISION_HIGH\n"
                            "varying highp vec2 v_uv;\n"
                            "#else\n"
                            "varying mediump vec2 v_uv;\n"
                            "#endif\n"

                            "vec3 apply_colour(vec3 c) {"
                            "    if (u_colour_enabled == 0) {"
                            "        if (u_filter_enabled != 0) { c = clamp(u_filter * c, 0.0, 1.0); }"
                            "        if (u_gamma_enabled != 0) { c = pow(c, vec3(u_gamma_inv)); }"
                            "        return c;"
                            "    }"
                            "    c += u_brightness;"
                            "    c = (c - 0.5) * u_contrast + 0.5;"
                            "    float l = dot(c, vec3(0.2126, 0.7152, 0.0722));"
                            "    c = mix(vec3(l), c, u_saturation);"
                            "    mat3 hueMat = mat3("
                            "        0.299 + 0.701*u_cosH + 0.168*u_sinH, 0.587 - 0.587*u_cosH + 0.330*u_sinH, "
                            "0.114 - 0.114*u_cosH - 0.497*u_sinH,"
                            "        0.299 - 0.299*u_cosH - 0.328*u_sinH, 0.587 + 0.413*u_cosH + 0.035*u_sinH, "
                            "0.114 - 0.114*u_cosH + 0.292*u_sinH,"
                            "        0.299 - 0.300*u_cosH + 1.250*u_sinH, 0.587 - 0.588*u_cosH - 1.050*u_sinH, "
                            "0.114 + 0.886*u_cosH - 0.203*u_sinH"
                            "    );"
                            "    c = clamp(hueMat * c, 0.0, 1.0);"
                            "    if (u_filter_enabled != 0) { c = clamp(u_filter * c, 0.0, 1.0); }"
                            "    if (u_gamma_enabled != 0) { c = pow(c, vec3(u_gamma_inv)); }"
                            "    return c;"
                            "}"

                            "vec3 apply_vignette(vec3 c) {"
                            "    if (u_vig_shape == 0) { return c; }"
                            "    vec2 p = (v_uv - u_vig_centre) * u_vig_scale;"
                            "    float d;"
                            "    if (u_vig_shape == 2) {"
                            "        vec2 q = min(abs(p), 1.5);"
                            "        q = q * q;"
                            "        q = q * q;"
                            "        q = q * q;"
                            "        d = sqrt(sqrt(sqrt(sqrt(dot(q, q)))));"
                            "    }"
                            "    else if (u_vig_shape == 3) {"
                            "        vec2 q = min(abs(p), 1.5);"
                            "        q = q * q;"
                            "        d = sqrt(sqrt(dot(q, q)));"
                            "    }"
                            "    else if (u_vig_shape == 4) {"
                            "        float seg = 1.2566371;"
                            "        float a = mod(atan(p.y, p.x) + 6.2831853, seg) - seg * 0.5;"
                            "        d = length(p) / (1.0 - 0.7 * (abs(a) / (seg * 0.5)));"
                            "    }"
                            "    else if (u_vig_shape == 5) {"
                            "        float q = p.y * 1.5 - 0.5;"
                            "        d = max(abs(p.x) * 1.2 - q * 0.5, q);"
                            "    }"
                            "    else { d = length(p); }"
                            "    float t = clamp(d * u_vig_ramp.x + u_vig_ramp.y, 0.0, 1.0);"
                            "    t = t * t * (3.0 - 2.0 * t);"
                            "    return mix(c, vec3(u_vig_tone), t * u_vig_amount);"
                            "}"

                            "vec2 area_scaled_uv() {"
                            "    if (u_area_scale_enabled == 0) { return v_uv; }"
                            "    vec2 scale = u_sample_dst_size / u_sample_src_size;"
                            "    vec2 invscale = u_sample_src_size / u_sample_dst_size;"
                            "    vec2 pixel = (v_uv / u_uv_extent) * u_sample_dst_size;"
                            "    vec2 pixel_tl = floor(pixel);"
                            "    vec2 pixel_br = ceil(pixel);"
                            "    vec2 texel_tl = floor(invscale * pixel_tl);"
                            "    vec2 texel_br = floor(invscale * pixel_br);"
                            "    vec2 mod_texel = texel_br + vec2(0.5);"
                            "    mod_texel -= (vec2(1.0) - step(texel_br, texel_tl))"
                            "                 * (scale * texel_br - pixel_tl);"
                            "    return (mod_texel / u_sample_src_size) * u_uv_extent;"
                            "}"

                            "void main(){"
                            "    vec4 t = texture2D(u_tex, area_scaled_uv());"
                            "    gl_FragColor = vec4(apply_vignette(apply_colour(t.bgr)), 1.0);"
                            "}";

static const char *plain_vs_src = "attribute vec2 a_pos;\n"
                                  "attribute vec2 a_uv;\n"
                                  "#ifdef AREA_SCALE\n"
                                  "uniform vec2 u_to_texel;\n"
                                  "uniform vec2 u_half_step;\n"
                                  "uniform vec2 u_from_texel;\n"
                                  "varying highp vec4 v_edge;\n"
                                  "#else\n"
                                  "varying highp vec2 v_uv;\n"
                                  "#endif\n"
                                  "void main() {\n"
                                  "    gl_Position = vec4(a_pos, 0.0, 1.0);\n"
                                  "#ifdef AREA_SCALE\n"
                                  "    vec2 edge = a_uv * u_to_texel + u_half_step;\n"
                                  "    v_edge = vec4(edge, (edge + 0.5) * u_from_texel);\n"
                                  "#else\n"
                                  "    v_uv = a_uv;\n"
                                  "#endif\n"
                                  "}\n";

static const char *plain_fs_src =
    "#ifdef GL_FRAGMENT_PRECISION_HIGH\n"
    "precision highp float;\n"
    "#else\n"
    "precision mediump float;\n"
    "#endif\n"
    "uniform sampler2D u_tex;\n"
    "#ifdef AREA_SCALE\n"
    "uniform vec2 u_scale;\n"
    "uniform vec2 u_from_texel;\n"
    "varying vec4 v_edge;\n"
    "#else\n"
    "varying vec2 v_uv;\n"
    "#endif\n"
    "void main() {\n"
    "#ifdef AREA_SCALE\n"
    "    vec2 part = fract(v_edge.xy);\n"
    "    vec2 uv = v_edge.zw - (part + clamp(1.0 - part * u_scale, 0.0, 1.0)) * u_from_texel;\n"
    "#else\n"
    "    vec2 uv = v_uv;\n"
    "#endif\n"
    "#ifdef NATIVE_ORDER\n"
    "    gl_FragColor = vec4(texture2D(u_tex, uv).rgb, 1.0);\n"
    "#else\n"
    "    gl_FragColor = vec4(texture2D(u_tex, uv).bgr, 1.0);\n"
    "#endif\n"
    "}\n";

static const char *shader_vs_src = "attribute vec2 a_pos;\n"
                                   "attribute vec2 a_uv;\n"
                                   "varying highp vec2 v_uv;\n"
                                   "void main() {\n"
                                   "    gl_Position = vec4(a_pos, 0.0, 1.0);\n"
                                   "    v_uv = a_uv;\n"
                                   "}\n";

static const char *shader_fs_preamble = "#ifdef GL_FRAGMENT_PRECISION_HIGH\n"
                                        "precision highp float;\n"
                                        "#else\n"
                                        "precision mediump float;\n"
                                        "#endif\n"
                                        "uniform sampler2D u_tex;\n"
                                        "uniform vec2 u_resolution;\n"
                                        "uniform vec2 u_native_resolution;\n"
                                        "uniform vec2 u_source_resolution;\n"
                                        "uniform vec2 u_texture_resolution;\n"
                                        "uniform vec2 u_source_uv_extent;\n"
                                        "uniform float u_time;\n"
                                        "uniform int u_frame;\n"
                                        "varying vec2 v_uv;\n";

static GLuint prog = 0;
static GLint a_pos = -1, a_uv = -1;
static GLint u_tex = -1, u_brightness = -1, u_contrast = -1, u_saturation = -1;
static GLint u_sample_src_size = -1, u_sample_dst_size = -1, u_uv_extent = -1, u_area_scale_enabled = -1;
static GLint u_cos_h = -1, u_sin_h = -1, u_filter = -1, u_filter_enabled = -1;
static GLint u_colour_enabled = -1, u_gamma_enabled = -1, u_gamma_inv = -1;
static GLint u_vig_shape = -1, u_vig_centre = -1, u_vig_scale = -1;
static GLint u_vig_ramp = -1, u_vig_tone = -1, u_vig_amount = -1;
static int prog_attempted = 0;

typedef struct {
    GLuint id;
    GLint pos, uv;
    GLint tex, to_texel, half_step, scale, from_texel;
    int attempted;
} plain_program_t;

static plain_program_t plain_programs[2][2];
static int prog_ready = 0;

static GLuint shader_prog = 0;
static GLint sh_a_pos = -1, sh_a_uv = -1;
static GLint sh_u_tex = -1, sh_u_resolution = -1, sh_u_native_resolution = -1, sh_u_time = -1, sh_u_frame = -1;
static GLint sh_u_source_resolution = -1, sh_u_texture_resolution = -1, sh_u_source_uv_extent = -1;
static int shader_loaded_index = -1;
static int shader_frame_count = 0;

enum shader_filter_mode {
    shader_filter_inherit = 0,
    shader_filter_nearest,
    shader_filter_linear,
};

static enum shader_filter_mode shader_filter = shader_filter_linear;
static int shader_filter_declared = 0;
static int shader_direct_source = 0;
static int shader_contract_output_w = 0, shader_contract_output_h = 0;
static unsigned shader_contract_render_operations = 0;
static uint64_t shader_contract_pixels = 0;
static int shader_contract_preparation_copy = 0;
static int shader_contract_native_w = 0, shader_contract_native_h = 0;
static int shader_contract_source_w = 0, shader_contract_source_h = 0;
static float shader_contract_texture_w = 0.0f, shader_contract_texture_h = 0.0f;
static float shader_contract_uv_w = 0.0f, shader_contract_uv_h = 0.0f;

typedef struct {
    char name[32];
    char label[48];
    float value;
    float def;
    float min;
    float max;
    float step;
    GLint loc;
} shader_param_t;

static shader_param_t shader_params[COLOUR_SHADER_PARAM_MAX];
static int shader_params_count = 0;
static int shader_params_upload_dirty = 1;

typedef struct {
    int content_w, content_h, sample_src_w, sample_src_h, area_scale;
    int effects_enabled;
    int brightness, contrast, saturation, hueshift, gamma;
    int vignette_shape, vignette_scaling, vignette_width, vignette_height;
    int vignette_offset_x, vignette_offset_y, vignette_softness, vignette_strength, vignette_colour;
    float uv_w, uv_h;
    colour_filter_matrix_t filter;
} colour_uniform_key_t;

typedef struct {
    int res_w, res_h, native_w, native_h, source_w, source_h;
    float texture_w, texture_h, uv_w, uv_h;
} shader_uniform_key_t;

static colour_uniform_key_t colour_uniform_key;
static shader_uniform_key_t shader_uniform_key;
static int colour_uniform_key_valid = 0;
static int shader_uniform_key_valid = 0;

static SDL_Texture *adjusted_tex = NULL;
static int adjusted_w = 0;
static int adjusted_h = 0;

static SDL_Texture *work_tex = NULL;
static int work_w = 0;
static int work_h = 0;

static SDL_Texture *output_tex = NULL;
static int output_w = 0;
static int output_h = 0;

static const gl_dispatch_t *gl;

static int name_cmp(const void *a, const void *b) {
    const int folded = strcasecmp(a, b);
    return folded ? folded : strcmp(a, b);
}

typedef struct {
    char name[64];
    char label[64];
    enum colour_shader_cost cost;
    enum colour_shader_cost cost_720p;
    enum colour_shader_cost cost_1080p;
    enum colour_shader_compatibility compatibility;
} preset_sort_entry;

static int preset_cmp(const void *left, const void *right) {
    const preset_sort_entry *a = left;
    const preset_sort_entry *b = right;
    int order = strcasecmp(a->label, b->label);
    if (!order) order = strcasecmp(a->name, b->name);
    return order ? order : strcmp(a->name, b->name);
}

static void sort_filter_presets(void) {
    if (filter_count <= 2) return;

    const int count = filter_count - 1;
    preset_sort_entry *entries = calloc((size_t) count, sizeof(*entries));
    if (!entries) return;

    for (int index = 0; index < count; index++) {
        memcpy(entries[index].name, filter_names[index + 1], sizeof(entries[index].name));
        memcpy(entries[index].label, filter_labels[index + 1], sizeof(entries[index].label));
    }

    qsort(entries, (size_t) count, sizeof(*entries), preset_cmp);
    for (int index = 0; index < count; index++) {
        memcpy(filter_names[index + 1], entries[index].name, sizeof(entries[index].name));
        memcpy(filter_labels[index + 1], entries[index].label, sizeof(entries[index].label));
    }

    free(entries);
}

static void sort_shader_presets(void) {
    if (shader_count <= 2) return;

    const int count = shader_count - 1;
    preset_sort_entry *entries = calloc((size_t) count, sizeof(*entries));
    if (!entries) return;

    for (int index = 0; index < count; index++) {
        const int source = index + 1;
        memcpy(entries[index].name, shader_names[source], sizeof(entries[index].name));
        memcpy(entries[index].label, shader_labels[source], sizeof(entries[index].label));
        entries[index].cost = shader_cost[source];
        entries[index].cost_720p = shader_cost_720p[source];
        entries[index].cost_1080p = shader_cost_1080p[source];
        entries[index].compatibility = shader_compatibility[source];
    }

    qsort(entries, (size_t) count, sizeof(*entries), preset_cmp);
    for (int index = 0; index < count; index++) {
        const int target = index + 1;
        memcpy(shader_names[target], entries[index].name, sizeof(entries[index].name));
        memcpy(shader_labels[target], entries[index].label, sizeof(entries[index].label));
        shader_cost[target] = entries[index].cost;
        shader_cost_720p[target] = entries[index].cost_720p;
        shader_cost_1080p[target] = entries[index].cost_1080p;
        shader_compatibility[target] = entries[index].compatibility;
    }

    free(entries);
}

static char *trim(char *s) {
    while (*s == ' ' || *s == '\t')
        s++;

    char *end = s + strlen(s);
    while (end > s && (end[-1] == ' ' || end[-1] == '\t'))
        end--;
    *end = '\0';

    return s;
}

static void load_filter_label(const char *stem, char *out, const size_t out_len) {
    snprintf(out, out_len, "%s", stem);

    char path[PATH_MAX];
    colour_filter_path(stem, path, sizeof(path));

    FILE *f = fopen(path, "r");
    if (!f) return;

    int in_profile = 0;
    char line[256];

    while (fgets(line, sizeof(line), f)) {
        line[strcspn(line, "\r\n")] = 0;
        if (line[0] == 0 || line[0] == '#') continue;

        if (line[0] == '[') {
            in_profile = strcmp(line, "[profile]") == 0;
            continue;
        }
        if (!in_profile) continue;

        char *eq = strchr(line, '=');
        if (!eq) continue;
        *eq = '\0';

        const char *key = trim(line);
        const char *value = trim(eq + 1);

        if (strcasecmp(key, "name") == 0 && *value) {
            snprintf(out, out_len, "%s", value);
            break;
        }
    }

    fclose(f);
}

static enum colour_shader_cost shader_cost_value(const char *value) {
    if (strcasecmp(value, "low") == 0) return colour_shader_cost_low;
    if (strcasecmp(value, "medium") == 0) return colour_shader_cost_medium;
    if (strcasecmp(value, "high") == 0) return colour_shader_cost_high;
    return colour_shader_cost_unknown;
}

static enum colour_shader_compatibility shader_compatibility_value(const char *value) {
    if (strcasecmp(value, "software") == 0) return colour_shader_compatibility_software;
    if (strcasecmp(value, "hardware") == 0) return colour_shader_compatibility_hardware;
    return colour_shader_compatibility_all;
}

static void load_shader_metadata(const int index) {
    const char *stem = shader_names[index];
    char *out = shader_labels[index];
    const size_t out_len = sizeof(shader_labels[index]);
    snprintf(out, out_len, "%s", stem);
    shader_cost[index] = colour_shader_cost_unknown;
    shader_cost_720p[index] = colour_shader_cost_unknown;
    shader_cost_1080p[index] = colour_shader_cost_unknown;
    shader_compatibility[index] = colour_shader_compatibility_all;

    if (index == 0) return;

    char path[PATH_MAX];
    colour_shader_path(stem, path, sizeof(path));

    FILE *f = fopen(path, "r");
    if (!f) return;

    char line[256];

    while (fgets(line, sizeof(line), f)) {
        line[strcspn(line, "\r\n")] = 0;

        char *s = trim(line);
        if (!*s) continue;
        if (strncmp(s, "//", 2) != 0) break;

        s = trim(s + 2);

        char *colon = strchr(s, ':');
        if (!colon) continue;
        *colon = '\0';

        const char *key = trim(s);
        const char *value = trim(colon + 1);

        if (strcasecmp(key, "name") == 0 && *value) {
            snprintf(out, out_len, "%s", value);
        } else if (strcasecmp(key, "cost") == 0) {
            shader_cost[index] = shader_cost_value(value);
        } else if (strcasecmp(key, "cost-720p") == 0) {
            shader_cost_720p[index] = shader_cost_value(value);
        } else if (strcasecmp(key, "cost-1080p") == 0) {
            shader_cost_1080p[index] = shader_cost_value(value);
        } else if (strcasecmp(key, "compatibility") == 0) {
            shader_compatibility[index] = shader_compatibility_value(value);
        }
    }

    fclose(f);
}

// Subdirectories are walked as well, and a preset found inside one is recorded as a
// relative path such as "CRT/scanlines". The name is only ever used to build a file path,
// so a subpath needs no special handling at the point of use. Depth is bounded so a
// symlink loop or a deeply nested collection cannot stall startup.
#define PRESET_SCAN_MAX_DEPTH 2

static int append_scanned(char (**scanned)[64], int *count, int *capacity, const char *relative) {
    if (*count == *capacity) {
        if (*capacity > INT_MAX / 2) return 0;
        const int next_capacity = *capacity > 0 ? *capacity * 2 : 32;
        if (next_capacity <= *capacity || (size_t) next_capacity > SIZE_MAX / sizeof(**scanned)) return 0;
        void *next = realloc(*scanned, (size_t) next_capacity * sizeof(**scanned));
        if (!next) return 0;
        *scanned = next;
        *capacity = next_capacity;
    }

    snprintf((*scanned)[*count], sizeof(**scanned), "%s", relative);
    (*count)++;
    return 1;
}

static int scan_presets_dir(
    const char *root, const char *prefix, const char *ext, char (**scanned)[64], int *scanned_count,
    int *scanned_capacity, const int depth
) {
    char dir_path[PATH_MAX];
    if (prefix && *prefix) {
        // The prefix is relative to the root and already ends in a separator
        snprintf(dir_path, sizeof(dir_path), "%s/%s", root, prefix);
    } else {
        snprintf(dir_path, sizeof(dir_path), "%s", root);
    }

    DIR *dir = opendir(dir_path);
    if (!dir) return 1;

    const size_t ext_len = strlen(ext);

    struct dirent *entry;
    int okay = 1;
    while (okay && (entry = readdir(dir)) != NULL) {
        if (entry->d_name[0] == '.') continue;

        char relative[64];
        if (prefix && *prefix) {
            if ((size_t) snprintf(relative, sizeof(relative), "%s%s", prefix, entry->d_name) >= sizeof(relative))
                continue;
        } else {
            if ((size_t) snprintf(relative, sizeof(relative), "%s", entry->d_name) >= sizeof(relative)) continue;
        }

        int is_dir = entry->d_type == DT_DIR;
        if (entry->d_type == DT_UNKNOWN) {
            char probe[PATH_MAX];
            snprintf(probe, sizeof(probe), "%s/%s", dir_path, entry->d_name);

            struct stat st;
            if (stat(probe, &st) != 0) continue;
            is_dir = S_ISDIR(st.st_mode);
        }

        if (is_dir) {
            if (depth + 1 >= PRESET_SCAN_MAX_DEPTH) continue;

            char nested[64];
            if ((size_t) snprintf(nested, sizeof(nested), "%s/", relative) >= sizeof(nested)) continue;

            okay = scan_presets_dir(root, nested, ext, scanned, scanned_count, scanned_capacity, depth + 1);
            continue;
        }

        const size_t name_len = strlen(relative);
        if (name_len <= ext_len || strcmp(relative + name_len - ext_len, ext) != 0) continue;

        const size_t stem_len = name_len - ext_len;
        if (stem_len == 0 || stem_len >= 64) continue;

        if (stem_len == 4 && strncmp(relative, "none", 4) == 0) continue;

        char stem[64];
        snprintf(stem, sizeof(stem), "%.*s", (int) stem_len, relative);
        okay = append_scanned(scanned, scanned_count, scanned_capacity, stem);
    }

    closedir(dir);
    return okay;
}

static int resolve_preset_path(
    const char *user_dir, const char *system_dir, const char *stem, const char *ext, char *out, const size_t out_size
) {
    if ((size_t) snprintf(out, out_size, "%s%s%s", user_dir, stem, ext) >= out_size) return 0;
    if (file_exist(out)) return 1;

    if ((size_t) snprintf(out, out_size, "%s%s%s", system_dir, stem, ext) >= out_size) return 0;
    if (file_exist(out)) return 1;

    static const char prefix[] = "MustardOS/";
    if (strncmp(stem, prefix, sizeof(prefix) - 1) != 0) return 1;
    return (size_t) snprintf(out, out_size, "%s%s%s", system_dir, stem + sizeof(prefix) - 1, ext) < out_size;
}

static int user_preset_path(const char *user_dir, const char *stem, const char *ext, char *out, const size_t out_size) {
    if (!stem || !*stem || strcasecmp(stem, "none") == 0) return 0;
    if ((size_t) snprintf(out, out_size, "%s%s%s", user_dir, stem, ext) >= out_size) return 0;

    return file_exist(out);
}

int colour_filter_is_user(const int index) {
    char path[PATH_MAX];
    return index > 0 && index < filter_count
           && user_preset_path(COLOUR_FILTER_USER_DIR, filter_names[index], ".ini", path, sizeof(path));
}

int colour_shader_is_user(const int index) {
    char path[PATH_MAX];
    return index > 0 && index < shader_count
           && user_preset_path(COLOUR_SHADER_USER_DIR, shader_names[index], ".frag", path, sizeof(path));
}

int colour_filter_delete(const int index) {
    char path[PATH_MAX];
    if (!colour_filter_is_user(index)) return 0;
    if (!user_preset_path(COLOUR_FILTER_USER_DIR, filter_names[index], ".ini", path, sizeof(path))) return 0;

    return remove(path) == 0;
}

int colour_shader_delete(const int index) {
    char path[PATH_MAX];
    if (!colour_shader_is_user(index)) return 0;
    if (!user_preset_path(COLOUR_SHADER_USER_DIR, shader_names[index], ".frag", path, sizeof(path))) return 0;

    return remove(path) == 0;
}

int colour_filter_path(const char *stem, char *out, const size_t out_size) {
    return resolve_preset_path(COLOUR_FILTER_USER_DIR, COLOUR_FILTER_DIR, stem, ".ini", out, out_size);
}

int colour_shader_path(const char *stem, char *out, const size_t out_size) {
    return resolve_preset_path(COLOUR_SHADER_USER_DIR, COLOUR_SHADER_DIR, stem, ".frag", out, out_size);
}

static int scan_presets(const char *dir_path, const char *user_dir, const char *ext, char (**names)[64]) {
    char (*scanned)[64] = NULL;
    int scanned_count = 0;
    int scanned_capacity = 0;

    if (!scan_presets_dir(dir_path, NULL, ext, &scanned, &scanned_count, &scanned_capacity, 0)) {
        free(scanned);
        return 0;
    }

    char (*downloaded)[64] = NULL;
    int downloaded_count = 0;
    int downloaded_capacity = 0;

    if (scan_presets_dir(user_dir, NULL, ext, &downloaded, &downloaded_count, &downloaded_capacity, 0)) {
        for (int i = 0; i < downloaded_count; i++) {
            int seen = 0;
            for (int j = 0; j < scanned_count && !seen; j++)
                seen = strcasecmp(scanned[j], downloaded[i]) == 0;

            static const char prefix[] = "MustardOS/";
            if (!seen && strncasecmp(downloaded[i], prefix, sizeof(prefix) - 1) == 0) {
                const char *stem = downloaded[i] + sizeof(prefix) - 1;
                for (int j = 0; j < scanned_count && !seen; j++) {
                    if (strchr(scanned[j], '/') || strcasecmp(scanned[j], stem) != 0) continue;
                    snprintf(scanned[j], sizeof(scanned[j]), "%s", downloaded[i]);
                    seen = 1;
                }
            }

            if (!seen && !append_scanned(&scanned, &scanned_count, &scanned_capacity, downloaded[i])) break;
        }
    }

    free(downloaded);

    if (scanned_count > 1) qsort(scanned, (size_t) scanned_count, sizeof(scanned[0]), name_cmp);

    char (*result)[64] = calloc((size_t) scanned_count + 1, sizeof(*result));
    if (!result) {
        free(scanned);
        return 0;
    }

    snprintf(result[0], sizeof(result[0]), "none");
    for (int i = 0; i < scanned_count; i++)
        snprintf(result[i + 1], sizeof(result[i + 1]), "%s", scanned[i]);

    free(scanned);
    *names = result;
    return scanned_count + 1;
}

static int
build_preset_keys(char (*names)[64], const int count, const char *user_dir, const char *ext, char (**keys)[64]) {
    char (*result)[64] = calloc((size_t) count, sizeof(*result));
    if (count > 0 && !result) return 0;

    for (int index = 0; index < count; index++) {
        char user_path[PATH_MAX];
        const int user_file =
            (size_t) snprintf(user_path, sizeof(user_path), "%s%s%s", user_dir, names[index], ext) < sizeof(user_path)
            && file_exist(user_path);
        if (index == 0 || strchr(names[index], '/') || user_file)
            snprintf(result[index], sizeof(result[index]), "%s", names[index]);
        else {
            static const char prefix[] = "MustardOS/";
            const size_t name_length = strlen(names[index]);
            if (sizeof(prefix) + name_length <= sizeof(result[index])) {
                memcpy(result[index], prefix, sizeof(prefix) - 1);
                memcpy(result[index] + sizeof(prefix) - 1, names[index], name_length + 1);
            } else {
                snprintf(result[index], sizeof(result[index]), "%s", names[index]);
            }
        }
    }

    *keys = result;
    return 1;
}

void colour_init(void) {
    free(filter_names);
    free(filter_labels);
    free(filter_keys);
    free(shader_names);
    free(shader_labels);
    free(shader_keys);
    free(shader_cost);
    free(shader_cost_720p);
    free(shader_cost_1080p);
    free(shader_compatibility);
    filter_names = NULL;
    filter_labels = NULL;
    filter_keys = NULL;
    shader_names = NULL;
    shader_labels = NULL;
    shader_keys = NULL;
    shader_cost = NULL;
    shader_cost_720p = NULL;
    shader_cost_1080p = NULL;
    shader_compatibility = NULL;
    shader_loaded_index = -1;

    filter_count = scan_presets(COLOUR_FILTER_DIR, COLOUR_FILTER_USER_DIR, ".ini", &filter_names);
    filter_labels = calloc((size_t) filter_count, sizeof(*filter_labels));
    if (!filter_labels) filter_count = 0;
    for (int i = 0; i < filter_count; i++)
        load_filter_label(filter_names[i], filter_labels[i], sizeof(filter_labels[0]));

    sort_filter_presets();
    if (!build_preset_keys(filter_names, filter_count, COLOUR_FILTER_USER_DIR, ".ini", &filter_keys)) filter_count = 0;

    shader_count = scan_presets(COLOUR_SHADER_DIR, COLOUR_SHADER_USER_DIR, ".frag", &shader_names);
    shader_labels = calloc((size_t) shader_count, sizeof(*shader_labels));
    shader_cost = calloc((size_t) shader_count, sizeof(*shader_cost));
    shader_cost_720p = calloc((size_t) shader_count, sizeof(*shader_cost_720p));
    shader_cost_1080p = calloc((size_t) shader_count, sizeof(*shader_cost_1080p));
    shader_compatibility = calloc((size_t) shader_count, sizeof(*shader_compatibility));
    if (!shader_labels || !shader_cost || !shader_cost_720p || !shader_cost_1080p || !shader_compatibility)
        shader_count = 0;
    for (int i = 0; i < shader_count; i++)
        load_shader_metadata(i);

    sort_shader_presets();
    if (!build_preset_keys(shader_names, shader_count, COLOUR_SHADER_USER_DIR, ".frag", &shader_keys)) shader_count = 0;

    LOG_INFO(mux_module, "Colour: found %d filter preset(s), %d shader(s)", filter_count, shader_count);
}

int colour_filter_preset_count(void) {
    return filter_count > 0 ? filter_count : 1;
}

const char *colour_filter_preset_label(const int index) {
    if (index <= 0 || index >= filter_count) return lang.generic.none;
    return filter_labels[index];
}

const char *colour_filter_preset_key(const int index) {
    if (index < 0 || index >= filter_count) return "none";
    return filter_keys[index];
}

int colour_filter_preset_index(const char *key) {
    if (!key || !*key) return -1;
    for (int index = 0; index < filter_count; index++)
        if (strcmp(filter_keys[index], key) == 0 || strcmp(filter_names[index], key) == 0) return index;
    return -1;
}

int colour_shader_count(void) {
    return shader_count > 0 ? shader_count : 1;
}

const char *colour_shader_label(const int index) {
    if (index <= 0 || index >= shader_count) return lang.generic.none;
    return shader_labels[index];
}

const char *colour_shader_key(const int index) {
    if (index < 0 || index >= shader_count) return "none";
    return shader_keys[index];
}

int colour_shader_index(const char *key) {
    if (!key || !*key) return -1;
    for (int index = 0; index < shader_count; index++)
        if (strcmp(shader_keys[index], key) == 0 || strcmp(shader_names[index], key) == 0) return index;
    return -1;
}

enum colour_shader_cost colour_shader_cost_for_output(const int index, const int width, const int height) {
    if (index <= 0 || index >= shader_count) return colour_shader_cost_unknown;

    const uint64_t pixels = (uint64_t) (width > 0 ? width : 0) * (uint64_t) (height > 0 ? height : 0);
    if (pixels >= UINT64_C(1920) * UINT64_C(1080) && shader_cost_1080p[index] != colour_shader_cost_unknown)
        return shader_cost_1080p[index];
    if (pixels >= UINT64_C(1280) * UINT64_C(720) && shader_cost_720p[index] != colour_shader_cost_unknown)
        return shader_cost_720p[index];
    return shader_cost[index];
}

enum colour_shader_compatibility colour_shader_compatibility_for_index(const int index) {
    if (index <= 0 || index >= shader_count) return colour_shader_compatibility_all;
    return shader_compatibility[index];
}

static int parse_float3(const char *line, float *a, float *b, float *c) {
    char *end;
    *a = strtof(line, &end);
    if (end == line) return 0;

    const char *p = end;
    *b = strtof(p, &end);
    if (end == p) return 0;

    p = end;
    *c = strtof(p, &end);
    if (end == p) return 0;

    return isfinite(*a) && isfinite(*b) && isfinite(*c);
}

static int load_filter_path(const char *path, colour_filter_matrix_t *out) {
    FILE *f = fopen(path, "r");
    if (!f) return 0;

    memset(out, 0, sizeof(*out));
    out->enabled = 1;

    int section_matrix = 0;
    int row = 0;
    int seen_matrix = 0;
    char line[128];

    while (fgets(line, sizeof(line), f)) {
        line[strcspn(line, "\r\n")] = 0;
        if (line[0] == 0 || line[0] == '#') continue;

        if (line[0] == '[') {
            section_matrix = strcmp(line, "[matrix]") == 0;
            if (section_matrix) seen_matrix = 1;
            continue;
        }

        if (section_matrix && row < 3) {
            float a, b, c;
            if (!parse_float3(line, &a, &b, &c)) {
                fclose(f);
                return 0;
            }

            out->matrix[row * 3 + 0] = a;
            out->matrix[row * 3 + 1] = b;
            out->matrix[row * 3 + 2] = c;
            row++;
        }
    }

    fclose(f);
    return seen_matrix && row == 3;
}

static int load_filter_file(const char *name, colour_filter_matrix_t *out) {
    char path[PATH_MAX];
    colour_filter_path(name, path, sizeof(path));
    return load_filter_path(path, out);
}

int colour_filter_file_valid(const char *path) {
    struct stat status;
    if (!path || lstat(path, &status) != 0 || !S_ISREG(status.st_mode) || status.st_size <= 0
        || status.st_size > COLOUR_PRESET_FILE_MAX)
        return 0;
    colour_filter_matrix_t parsed;
    return load_filter_path(path, &parsed);
}

int colour_shader_file_valid(const char *path) {
    if (!path) return 0;

    struct stat status;
    if (lstat(path, &status) != 0 || !S_ISREG(status.st_mode) || status.st_size <= 0
        || status.st_size > COLOUR_PRESET_FILE_MAX)
        return 0;

    FILE *file = fopen(path, "rb");
    if (!file) return 0;

    char *body = malloc((size_t) status.st_size + 1);
    if (!body) {
        fclose(file);
        return 0;
    }

    const size_t length = fread(body, 1, (size_t) status.st_size, file);
    const int read_ok = length == (size_t) status.st_size && !ferror(file);
    fclose(file);
    body[length] = '\0';

    const int valid = read_ok && !memchr(body, '\0', length) && strstr(body, "void main") != NULL;
    free(body);
    return valid;
}

static const colour_filter_matrix_t *current_filter(void) {
    const int index = session_settings.colour_filter;

    if (index == filter_loaded_index) return &filter_current;

    if (index <= 0 || index >= filter_count || strcmp(filter_names[index], "none") == 0) {
        memset(&filter_current, 0, sizeof(filter_current));
        filter_current.enabled = 0;
    } else if (!load_filter_file(filter_names[index], &filter_current)) {
        memset(&filter_current, 0, sizeof(filter_current));
        filter_current.enabled = 0;
    }

    filter_loaded_index = index;
    return &filter_current;
}

void colour_refresh(void) {
    filter_loaded_index = -1;
}

static int pass_suppressed;

static int preset_effects_enabled(void) {
    return !hw_render_bridge_active() || config.settings.advanced.hw_render_effects;
}

void colour_set_suppressed(const int suppressed) {
    pass_suppressed = suppressed;
}

int colour_shader_animated(void) {
    return shader_prog && (sh_u_time >= 0 || sh_u_frame >= 0);
}

int colour_pass_needed(void) {
    if (pass_suppressed) return 0;
    if (!preset_effects_enabled()) return 0;
    if (session_settings.colour_brightness != 0) return 1;
    if (session_settings.colour_contrast != 100) return 1;
    if (session_settings.colour_saturation != 100) return 1;
    if (session_settings.colour_hueshift != 0) return 1;
    if (session_settings.colour_gamma != 100) return 1;
    if (session_settings.colour_shader != 0) return 1;
    if (session_settings_vignette_active()) return 1;
    return current_filter()->enabled;
}

static int colour_adjustment_needed(void) {
    if (!preset_effects_enabled()) return 0;
    if (session_settings.colour_brightness != 0 || session_settings.colour_contrast != 100
        || session_settings.colour_saturation != 100 || session_settings.colour_hueshift != 0
        || session_settings.colour_gamma != 100 || session_settings_vignette_active())
        return 1;
    return current_filter()->enabled;
}

static GLuint compile_shader(const GLenum type, const char *src) {
    const GLuint shader = gl->CreateShader(type);
    gl->ShaderSource(shader, 1, &src, NULL);
    gl->CompileShader(shader);

    GLint ok = 0;
    gl->GetShaderiv(shader, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        char log[512];
        gl->GetShaderInfoLog(shader, sizeof(log), NULL, log);
        LOG_ERROR(mux_module, "Colour: shader compile failed: %s", log);
        gl->DeleteShader(shader);
        return 0;
    }

    return shader;
}

static int ensure_dispatch(void) {
    if (!gl) gl = gl_dispatch_acquire("Colour", gl_dispatch_colour);
    return gl != NULL;
}

static int ensure_program(void) {
    if (prog_attempted) return prog_ready;
    prog_attempted = 1;
    if (!ensure_dispatch()) return 0;

    const GLuint vs = compile_shader(GL_VERTEX_SHADER, vs_src);
    const GLuint fs = vs ? compile_shader(GL_FRAGMENT_SHADER, fs_src) : 0;

    if (!vs || !fs) {
        if (vs) gl->DeleteShader(vs);
        if (fs) gl->DeleteShader(fs);
        return 0;
    }

    prog = gl->CreateProgram();
    gl->AttachShader(prog, vs);
    gl->AttachShader(prog, fs);

    gl->BindAttribLocation(prog, 3, "a_pos");
    gl->BindAttribLocation(prog, 4, "a_uv");

    gl->LinkProgram(prog);

    gl->DeleteShader(vs);
    gl->DeleteShader(fs);

    GLint ok = 0;
    gl->GetProgramiv(prog, GL_LINK_STATUS, &ok);
    if (!ok) {
        char log[512];
        gl->GetProgramInfoLog(prog, sizeof(log), NULL, log);
        LOG_ERROR(mux_module, "Colour: program link failed: %s", log);
        gl->DeleteProgram(prog);
        prog = 0;
        return 0;
    }

    a_pos = gl->GetAttribLocation(prog, "a_pos");
    a_uv = gl->GetAttribLocation(prog, "a_uv");
    u_tex = gl->GetUniformLocation(prog, "u_tex");
    u_sample_src_size = gl->GetUniformLocation(prog, "u_sample_src_size");
    u_sample_dst_size = gl->GetUniformLocation(prog, "u_sample_dst_size");
    u_uv_extent = gl->GetUniformLocation(prog, "u_uv_extent");
    u_area_scale_enabled = gl->GetUniformLocation(prog, "u_area_scale_enabled");
    u_brightness = gl->GetUniformLocation(prog, "u_brightness");
    u_contrast = gl->GetUniformLocation(prog, "u_contrast");
    u_saturation = gl->GetUniformLocation(prog, "u_saturation");
    u_cos_h = gl->GetUniformLocation(prog, "u_cosH");
    u_sin_h = gl->GetUniformLocation(prog, "u_sinH");
    u_colour_enabled = gl->GetUniformLocation(prog, "u_colour_enabled");
    u_gamma_enabled = gl->GetUniformLocation(prog, "u_gamma_enabled");
    u_gamma_inv = gl->GetUniformLocation(prog, "u_gamma_inv");
    u_filter = gl->GetUniformLocation(prog, "u_filter");
    u_filter_enabled = gl->GetUniformLocation(prog, "u_filter_enabled");
    u_vig_shape = gl->GetUniformLocation(prog, "u_vig_shape");
    u_vig_centre = gl->GetUniformLocation(prog, "u_vig_centre");
    u_vig_scale = gl->GetUniformLocation(prog, "u_vig_scale");
    u_vig_ramp = gl->GetUniformLocation(prog, "u_vig_ramp");
    u_vig_tone = gl->GetUniformLocation(prog, "u_vig_tone");
    u_vig_amount = gl->GetUniformLocation(prog, "u_vig_amount");

    colour_uniform_key_valid = 0;
    prog_ready = 1;
    LOG_INFO(mux_module, "Colour: shader program ready");
    return 1;
}

static GLuint compile_plain_shader(const GLenum type, const int area_scale, const int native_order, const char *body) {
    const char *area = area_scale ? "#define AREA_SCALE\n" : "";
    const char *order = native_order ? "#define NATIVE_ORDER\n" : "";
    const size_t size = strlen(area) + strlen(order) + strlen(body) + 1;
    char *src = malloc(size);
    if (!src) return 0;

    snprintf(src, size, "%s%s%s", area, order, body);
    const GLuint shader = compile_shader(type, src);
    free(src);
    return shader;
}

static const plain_program_t *plain_program(const int area_scale, const int native_order) {
    plain_program_t *plain = &plain_programs[area_scale ? 1 : 0][native_order ? 1 : 0];
    if (plain->attempted) return plain->id ? plain : NULL;
    plain->attempted = 1;

    const GLuint vs = compile_plain_shader(GL_VERTEX_SHADER, area_scale, native_order, plain_vs_src);
    const GLuint fs = vs ? compile_plain_shader(GL_FRAGMENT_SHADER, area_scale, native_order, plain_fs_src) : 0;

    if (!vs || !fs) {
        if (vs) gl->DeleteShader(vs);
        if (fs) gl->DeleteShader(fs);
        return NULL;
    }

    const GLuint id = gl->CreateProgram();
    gl->AttachShader(id, vs);
    gl->AttachShader(id, fs);
    gl->BindAttribLocation(id, 3, "a_pos");
    gl->BindAttribLocation(id, 4, "a_uv");
    gl->LinkProgram(id);
    gl->DeleteShader(vs);
    gl->DeleteShader(fs);

    GLint ok = 0;
    gl->GetProgramiv(id, GL_LINK_STATUS, &ok);
    if (!ok) {
        char log[512];
        gl->GetProgramInfoLog(id, sizeof(log), NULL, log);
        LOG_ERROR(mux_module, "Colour: plain program link failed: %s", log);
        gl->DeleteProgram(id);
        return NULL;
    }

    plain->pos = gl->GetAttribLocation(id, "a_pos");
    plain->uv = gl->GetAttribLocation(id, "a_uv");
    plain->tex = gl->GetUniformLocation(id, "u_tex");
    plain->to_texel = gl->GetUniformLocation(id, "u_to_texel");
    plain->half_step = gl->GetUniformLocation(id, "u_half_step");
    plain->scale = gl->GetUniformLocation(id, "u_scale");
    plain->from_texel = gl->GetUniformLocation(id, "u_from_texel");
    plain->id = id;
    return plain;
}

static void set_plain_uniforms(
    const plain_program_t *plain, const float dst_w, const float dst_h, const float src_w, const float src_h,
    const float uv_w, const float uv_h
) {
    if (plain->tex >= 0) gl->Uniform1i(plain->tex, 0);
    if (plain->to_texel >= 0) gl->Uniform2f(plain->to_texel, src_w / uv_w, src_h / uv_h);
    if (plain->half_step >= 0) gl->Uniform2f(plain->half_step, 0.5f * src_w / dst_w, 0.5f * src_h / dst_h);
    if (plain->scale >= 0) gl->Uniform2f(plain->scale, dst_w / src_w, dst_h / src_h);
    if (plain->from_texel >= 0) gl->Uniform2f(plain->from_texel, uv_w / src_w, uv_h / src_h);
}

static char *read_shader_file(const char *path) {
    FILE *f = fopen(path, "r");
    if (!f) {
        LOG_ERROR(mux_module, "Colour: cannot open shader: %s", path);
        return NULL;
    }

    fseek(f, 0, SEEK_END);
    const long sz = ftell(f);
    rewind(f);

    if (sz <= 0 || sz > COLOUR_PRESET_FILE_MAX) {
        LOG_ERROR(mux_module, "Colour: bad shader size (%ld bytes): %s", sz, path);
        fclose(f);
        return NULL;
    }

    char *buf = malloc((size_t) sz + 1);
    if (!buf) {
        fclose(f);
        return NULL;
    }

    const size_t n = fread(buf, 1, (size_t) sz, f);
    buf[n] = '\0';
    fclose(f);

    return buf;
}

// We'll pinch this methodology from RetroArch since it somewhat makes sense!
static int parse_shader_params(const char *src) {
    int count = 0;
    const char *p = src;

    while (count < COLOUR_SHADER_PARAM_MAX && (p = strstr(p, "#pragma parameter")) != NULL) {
        p += strlen("#pragma parameter");

        shader_param_t sp = {0};
        sp.loc = -1;

        while (*p == ' ' || *p == '\t')
            p++;

        size_t n = 0;
        while (*p && !isspace((unsigned char) *p) && n < sizeof(sp.name) - 1)
            sp.name[n++] = *p++;
        sp.name[n] = '\0';

        while (*p == ' ' || *p == '\t')
            p++;

        if (*p == '"') {
            p++;
            size_t l = 0;
            while (*p && *p != '"' && l < sizeof(sp.label) - 1)
                sp.label[l++] = *p++;
            sp.label[l] = '\0';
            if (*p == '"') p++;
        }

        char *end;
        sp.def = strtof(p, &end);
        if (end == p) continue;
        p = end;
        sp.min = strtof(p, &end);
        if (end == p) continue;
        p = end;
        sp.max = strtof(p, &end);
        if (end == p) continue;
        p = end;
        sp.step = strtof(p, &end);
        if (end != p) p = end;

        if (!sp.name[0] || sp.max <= sp.min) continue;
        if (!sp.label[0]) snprintf(sp.label, sizeof(sp.label), "%s", sp.name);
        if (sp.step <= 0.0f) sp.step = (sp.max - sp.min) / 20.0f;
        if (sp.def < sp.min) sp.def = sp.min;
        if (sp.def > sp.max) sp.def = sp.max;

        sp.value = sp.def;
        shader_params[count++] = sp;
    }

    return count;
}

static void blank_shader_params(char *src) {
    char *p = src;

    while ((p = strstr(p, "#pragma parameter")) != NULL) {
        while (*p && *p != '\n')
            *p++ = ' ';
    }
}

static int shader_filter_value(const char *value, enum shader_filter_mode *mode) {
    while (*value == ' ' || *value == '\t')
        value++;

    if (strncasecmp(value, "linear", 6) == 0 || strncasecmp(value, "true", 4) == 0 || strncmp(value, "1", 1) == 0) {
        *mode = shader_filter_linear;
        return 1;
    }
    if (strncasecmp(value, "nearest", 7) == 0 || strncasecmp(value, "false", 5) == 0 || strncmp(value, "0", 1) == 0) {
        *mode = shader_filter_nearest;
        return 1;
    }
    if (strncasecmp(value, "inherit", 7) == 0) {
        *mode = shader_filter_inherit;
        return 1;
    }

    return 0;
}

static enum shader_filter_mode parse_shader_filter(const char *src, int *declared) {
    enum shader_filter_mode mode = shader_filter_linear;
    const char *line = src;

    *declared = 0;

    while (*line) {
        const char *end = strchr(line, '\n');
        const size_t len = end ? (size_t) (end - line) : strlen(line);
        const char *p = line;
        while ((size_t) (p - line) < len && (*p == ' ' || *p == '\t'))
            p++;

        const char *value = NULL;
        if ((size_t) (p - line) + 10 <= len && strncasecmp(p, "// Filter:", 10) == 0) {
            value = p + 10;
        } else if ((size_t) (p - line) + 14 <= len && strncasecmp(p, "#pragma filter", 14) == 0) {
            value = p + 14;
            if (strncasecmp(value, "_linear", 7) == 0) value += 7;
        }

        if (value && shader_filter_value(value, &mode)) {
            *declared = 1;
            return mode;
        }
        if (!end) break;
        line = end + 1;
    }

    return mode;
}

static void blank_shader_filter_pragmas(char *src) {
    char *line = src;

    while (*line) {
        char *end = strchr(line, '\n');
        char *p = line;
        while (*p && *p != '\n' && (*p == ' ' || *p == '\t'))
            p++;

        if (strncasecmp(p, "#pragma filter", 14) == 0)
            while (*p && *p != '\n')
                *p++ = ' ';

        if (!end) break;
        line = end + 1;
    }
}

static int parse_shader_direct_source(const char *src) {
    const char *line = src;
    while (*line) {
        const char *end = strchr(line, '\n');
        const size_t len = end ? (size_t) (end - line) : strlen(line);
        const char *p = line;
        while ((size_t) (p - line) < len && (*p == ' ' || *p == '\t'))
            p++;
        if ((size_t) (p - line) + 29 <= len && strncasecmp(p, "#pragma pickles_direct_source", 29) == 0) return 1;
        if (!end) break;
        line = end + 1;
    }
    return 0;
}

static void blank_shader_direct_source_pragmas(char *src) {
    char *line = src;
    while (*line) {
        char *end = strchr(line, '\n');
        char *p = line;
        while (*p && *p != '\n' && (*p == ' ' || *p == '\t'))
            p++;
        if (strncasecmp(p, "#pragma pickles_direct_source", 29) == 0)
            while (*p && *p != '\n')
                *p++ = ' ';
        if (!end) break;
        line = end + 1;
    }
}

static void shader_params_ini_path(char *out, const size_t len, const char *stem) {
    snprintf(out, len, "%s/%s.ini", RETRO_SHP_PATH, stem);
}

static void shader_params_load(const char *stem) {
    char path[PATH_MAX];
    shader_params_ini_path(path, sizeof(path), stem);

    mini_t *ini = mini_try_load(path);
    if (!ini) return;

    for (int i = 0; i < shader_params_count; i++) {
        shader_param_t *sp = &shader_params[i];
        float v = get_ini_float(ini, "parameters", sp->name, sp->def);
        if (v < sp->min) v = sp->min;
        if (v > sp->max) v = sp->max;
        sp->value = v;
    }

    mini_free(ini);
}

static int shader_loaded_valid(void) {
    return shader_loaded_index > 0 && shader_loaded_index < shader_count;
}

static void shader_params_apply_session(void) {
    if (!shader_loaded_valid()) return;
    if (strcmp(session_settings.shader_params_for, shader_keys[shader_loaded_index]) != 0) return;

    for (int i = 0; i < session_settings.shader_param_count && i < SESSION_SHADER_PARAM_MAX; i++) {
        const struct session_shader_param *saved = &session_settings.shader_params[i];

        for (int p = 0; p < shader_params_count; p++) {
            shader_param_t *sp = &shader_params[p];
            if (strcmp(sp->name, saved->name) != 0) continue;

            float v = saved->value;
            if (v < sp->min) v = sp->min;
            if (v > sp->max) v = sp->max;
            sp->value = v;
            break;
        }
    }

    shader_params_upload_dirty = 1;
}

static void shader_params_store_session(void) {
    if (!shader_loaded_valid()) return;

    memset(session_settings.shader_params_for, 0, sizeof(session_settings.shader_params_for));
    memset(session_settings.shader_params, 0, sizeof(session_settings.shader_params));
    snprintf(
        session_settings.shader_params_for, sizeof(session_settings.shader_params_for), "%s",
        shader_keys[shader_loaded_index]
    );

    int count = 0;
    for (int i = 0; i < shader_params_count && count < SESSION_SHADER_PARAM_MAX; i++) {
        if (strlen(shader_params[i].name) >= SESSION_SHADER_PARAM_NAME) continue;

        snprintf(
            session_settings.shader_params[count].name, sizeof(session_settings.shader_params[count].name), "%s",
            shader_params[i].name
        );
        session_settings.shader_params[count].value = shader_params[i].value;
        count++;
    }
    session_settings.shader_param_count = count;
}

void colour_shader_params_resync(void) {
    if (!shader_loaded_valid()) return;

    for (int i = 0; i < shader_params_count; i++)
        shader_params[i].value = shader_params[i].def;

    shader_params_load(shader_names[shader_loaded_index]);
    shader_params_apply_session();
}

int colour_shader_param_count(void) {
    return shader_params_count;
}

const char *colour_shader_param_label(const int index) {
    if (index < 0 || index >= shader_params_count) return "";
    return shader_params[index].label;
}

void colour_shader_param_value_text(const int index, char *buf, const size_t len) {
    if (index < 0 || index >= shader_params_count) {
        if (len) buf[0] = '\0';
        return;
    }

    const shader_param_t *sp = &shader_params[index];

    const char *fmt = sp->step >= 1.0f     ? "%.0f"
                      : sp->step >= 0.1f   ? "%.1f"
                      : sp->step >= 0.01f  ? "%.2f"
                      : sp->step >= 0.001f ? "%.3f"
                                           : "%.4f";
    snprintf(buf, len, fmt, (double) sp->value);
}

void colour_shader_param_cycle(const int index, const int direction) {
    if (index < 0 || index >= shader_params_count || direction == 0) return;

    shader_param_t *sp = &shader_params[index];

    float v = sp->value + sp->step * (float) direction;
    if (v < sp->min) v = sp->min;
    if (v > sp->max) v = sp->max;

    const float snapped = sp->min + roundf((v - sp->min) / sp->step) * sp->step;
    if (snapped >= sp->min && snapped <= sp->max) v = snapped;

    if (v == sp->value) return;

    sp->value = v;
    shader_params_upload_dirty = 1;
    shader_params_store_session();
}

void colour_shader_params_reset(void) {
    for (int i = 0; i < shader_params_count; i++)
        shader_params[i].value = shader_params[i].def;

    shader_params_upload_dirty = 1;
    shader_params_store_session();
}

static void ensure_shader_program(void) {
    const int index = preset_effects_enabled() ? session_settings.colour_shader : 0;
    if (index == shader_loaded_index) return;
    shader_loaded_index = index;

    if (shader_prog) {
        gl->DeleteProgram(shader_prog);
        shader_prog = 0;
    }
    sh_a_pos = sh_a_uv = -1;
    sh_u_tex = sh_u_resolution = sh_u_native_resolution = sh_u_time = sh_u_frame = -1;
    sh_u_source_resolution = sh_u_texture_resolution = sh_u_source_uv_extent = -1;
    shader_filter = shader_filter_linear;
    shader_filter_declared = 0;
    shader_direct_source = 0;
    shader_contract_output_w = shader_contract_output_h = 0;
    shader_contract_native_w = shader_contract_native_h = 0;
    shader_contract_source_w = shader_contract_source_h = 0;
    shader_contract_texture_w = shader_contract_texture_h = 0.0f;
    shader_contract_uv_w = shader_contract_uv_h = 0.0f;
    shader_params_count = 0;
    shader_params_upload_dirty = 1;
    shader_uniform_key_valid = 0;

    if (index <= 0 || index >= shader_count) return;

    char path[PATH_MAX];
    colour_shader_path(shader_names[index], path, sizeof(path));

    char *body = read_shader_file(path);
    if (!body) return;

    char *strip = body;
    while (*strip == ' ' || *strip == '\t' || *strip == '\n' || *strip == '\r')
        strip++;
    if (strncmp(strip, "#version", 8) == 0) {
        char *eol = strchr(strip, '\n');
        LOG_WARN(mux_module, "Colour: ignoring #version in %s", path);
        strip = eol ? eol + 1 : strip + strlen(strip);
    }

    shader_params_count = parse_shader_params(strip);
    shader_filter = parse_shader_filter(strip, &shader_filter_declared);
    shader_direct_source = parse_shader_direct_source(strip);
    blank_shader_params(strip);
    blank_shader_filter_pragmas(strip);
    blank_shader_direct_source_pragmas(strip);

    const size_t total = strlen(shader_fs_preamble) + strlen(strip) + 1;
    char *full_src = malloc(total);
    if (!full_src) {
        free(body);
        return;
    }
    snprintf(full_src, total, "%s%s", shader_fs_preamble, strip);
    free(body);

    const GLuint vs = compile_shader(GL_VERTEX_SHADER, shader_vs_src);
    const GLuint fs = vs ? compile_shader(GL_FRAGMENT_SHADER, full_src) : 0;
    free(full_src);

    if (!vs || !fs) {
        if (vs) gl->DeleteShader(vs);
        if (fs) gl->DeleteShader(fs);
        return;
    }

    shader_prog = gl->CreateProgram();
    gl->AttachShader(shader_prog, vs);
    gl->AttachShader(shader_prog, fs);

    gl->BindAttribLocation(shader_prog, 3, "a_pos");
    gl->BindAttribLocation(shader_prog, 4, "a_uv");

    gl->LinkProgram(shader_prog);

    gl->DeleteShader(vs);
    gl->DeleteShader(fs);

    GLint ok = 0;
    gl->GetProgramiv(shader_prog, GL_LINK_STATUS, &ok);
    if (!ok) {
        char log[512];
        gl->GetProgramInfoLog(shader_prog, sizeof(log), NULL, log);
        LOG_ERROR(mux_module, "Colour: user shader link failed: %s", log);
        gl->DeleteProgram(shader_prog);
        shader_prog = 0;
        return;
    }

    sh_a_pos = gl->GetAttribLocation(shader_prog, "a_pos");
    sh_a_uv = gl->GetAttribLocation(shader_prog, "a_uv");
    sh_u_tex = gl->GetUniformLocation(shader_prog, "u_tex");
    sh_u_resolution = gl->GetUniformLocation(shader_prog, "u_resolution");
    sh_u_native_resolution = gl->GetUniformLocation(shader_prog, "u_native_resolution");
    sh_u_source_resolution = gl->GetUniformLocation(shader_prog, "u_source_resolution");
    sh_u_texture_resolution = gl->GetUniformLocation(shader_prog, "u_texture_resolution");
    sh_u_source_uv_extent = gl->GetUniformLocation(shader_prog, "u_source_uv_extent");
    sh_u_time = gl->GetUniformLocation(shader_prog, "u_time");
    sh_u_frame = gl->GetUniformLocation(shader_prog, "u_frame");

    for (int i = 0; i < shader_params_count; i++)
        shader_params[i].loc = gl->GetUniformLocation(shader_prog, shader_params[i].name);

    shader_params_load(shader_names[index]);
    shader_params_apply_session();

    LOG_INFO(
        mux_module, "Colour: user shader ready: %s (%d parameter%s, %s filtering, %s)", shader_names[index],
        shader_params_count, shader_params_count == 1 ? "" : "s",
        shader_filter == shader_filter_linear    ? "linear"
        : shader_filter == shader_filter_nearest ? "nearest"
                                                 : "inherited",
        shader_filter_declared ? "declared" : "global default"
    );
}

static int ensure_target(
    SDL_Renderer *renderer, SDL_Texture **tex, int *tw, int *th, const int w, const int h, const Uint32 format
) {
    if (w <= 0 || h <= 0) return 0;
    if (*tex && w == *tw && h == *th) return 1;

    if (*tex) {
        SDL_DestroyTexture(*tex);
        *tex = NULL;
    }

    *tex = SDL_CreateTexture(renderer, format, SDL_TEXTUREACCESS_TARGET, w, h);
    if (!*tex) {
        LOG_ERROR(mux_module, "Colour: failed to create render target: %s", SDL_GetError());
        *tw = 0;
        *th = 0;
        return 0;
    }

    *tw = w;
    *th = h;
    return 1;
}

static void set_vignette_uniforms(const int content_w, const int content_h) {
    const int active = content_w > 0 && content_h > 0 && preset_effects_enabled() && session_settings_vignette_active();

    if (u_vig_shape >= 0) gl->Uniform1i(u_vig_shape, active ? session_settings.vignette_shape : 0);
    if (!active) return;

    // Frame stretches the shape to the picture, Aspect keeps it true by measuring off the shorter side
    const int aspect = session_settings.vignette_scaling == vignette_scale_aspect;
    const float shorter = (float) (content_w < content_h ? content_w : content_h);
    const float scale_w = aspect ? shorter / (float) content_w : 1.0f;
    const float scale_h = aspect ? shorter / (float) content_h : 1.0f;

    const float half_w = (float) session_settings.vignette_width * scale_w / 200.0f;
    const float half_h = (float) session_settings.vignette_height * scale_h / 200.0f;
    const float offset_x = (float) session_settings.vignette_offset_x / 100.0f;
    const float offset_y = (float) session_settings.vignette_offset_y / 100.0f;

    const float inner = 1.0f - (float) session_settings.vignette_softness / 100.0f;
    const float range = 1.0f - inner > 0.001f ? 1.0f - inner : 0.001f;
    const float amount = (float) session_settings.vignette_strength / 100.0f;
    const float tone = session_settings.vignette_colour == vignette_colour_white ? 1.0f : 0.0f;

    if (u_vig_centre >= 0) gl->Uniform2f(u_vig_centre, 0.5f + offset_x, 0.5f + offset_y);
    if (u_vig_scale >= 0) gl->Uniform2f(u_vig_scale, 1.0f / half_w, 1.0f / half_h);
    if (u_vig_ramp >= 0) gl->Uniform2f(u_vig_ramp, 1.0f / range, -inner / range);
    if (u_vig_tone >= 0) gl->Uniform1f(u_vig_tone, tone);
    if (u_vig_amount >= 0) gl->Uniform1f(u_vig_amount, amount);
}

static void set_colour_uniforms(
    const int content_w, const int content_h, const int sample_src_w, const int sample_src_h, const float uv_w,
    const float uv_h, const int area_scale
) {
    static const colour_filter_matrix_t disabled_filter = {0};
    const colour_filter_matrix_t *filter = preset_effects_enabled() ? current_filter() : &disabled_filter;
    colour_uniform_key_t key = {0};
    key.content_w = content_w;
    key.content_h = content_h;
    key.sample_src_w = sample_src_w;
    key.sample_src_h = sample_src_h;
    key.area_scale = area_scale;
    key.effects_enabled = preset_effects_enabled();
    key.brightness = session_settings.colour_brightness;
    key.contrast = session_settings.colour_contrast;
    key.saturation = session_settings.colour_saturation;
    key.hueshift = session_settings.colour_hueshift;
    key.gamma = session_settings.colour_gamma;
    key.vignette_shape = session_settings.vignette_shape;
    key.vignette_scaling = session_settings.vignette_scaling;
    key.vignette_width = session_settings.vignette_width;
    key.vignette_height = session_settings.vignette_height;
    key.vignette_offset_x = session_settings.vignette_offset_x;
    key.vignette_offset_y = session_settings.vignette_offset_y;
    key.vignette_softness = session_settings.vignette_softness;
    key.vignette_strength = session_settings.vignette_strength;
    key.vignette_colour = session_settings.vignette_colour;
    key.uv_w = uv_w;
    key.uv_h = uv_h;
    key.filter = *filter;

    if (colour_uniform_key_valid && memcmp(&key, &colour_uniform_key, sizeof(key)) == 0) return;
    colour_uniform_key = key;
    colour_uniform_key_valid = 1;

    const float brightness = (float) session_settings.colour_brightness / 100.0f;
    const float contrast = (float) session_settings.colour_contrast / 100.0f;
    const float saturation = (float) session_settings.colour_saturation / 100.0f;
    const float hue_rad = (float) session_settings.colour_hueshift * (float) M_PI / 180.0f;
    const float gamma = (float) session_settings.colour_gamma / 100.0f;

    const int colour_enabled = session_settings.colour_brightness != 0 || session_settings.colour_contrast != 100
                               || session_settings.colour_saturation != 100 || session_settings.colour_hueshift != 0;
    if (u_tex >= 0) gl->Uniform1i(u_tex, 0);
    if (u_sample_src_size >= 0) gl->Uniform2f(u_sample_src_size, (float) sample_src_w, (float) sample_src_h);
    if (u_sample_dst_size >= 0) gl->Uniform2f(u_sample_dst_size, (float) content_w, (float) content_h);
    if (u_uv_extent >= 0) gl->Uniform2f(u_uv_extent, uv_w, uv_h);
    if (u_area_scale_enabled >= 0) gl->Uniform1i(u_area_scale_enabled, area_scale);
    if (u_brightness >= 0) gl->Uniform1f(u_brightness, brightness);
    if (u_contrast >= 0) gl->Uniform1f(u_contrast, contrast);
    if (u_saturation >= 0) gl->Uniform1f(u_saturation, saturation);
    if (u_cos_h >= 0) gl->Uniform1f(u_cos_h, cosf(hue_rad));
    if (u_sin_h >= 0) gl->Uniform1f(u_sin_h, sinf(hue_rad));
    if (u_colour_enabled >= 0) gl->Uniform1i(u_colour_enabled, colour_enabled);
    if (u_gamma_enabled >= 0) gl->Uniform1i(u_gamma_enabled, session_settings.colour_gamma != 100);
    if (u_gamma_inv >= 0) gl->Uniform1f(u_gamma_inv, 1.0f / gamma);
    if (u_filter_enabled >= 0) gl->Uniform1i(u_filter_enabled, filter->enabled);
    if (u_filter >= 0) gl->UniformMatrix3fv(u_filter, 1, GL_FALSE, filter->matrix);

    set_vignette_uniforms(content_w, content_h);
}

static void set_shader_uniforms(
    const int res_w, const int res_h, const int source_w, const int source_h, const float uv_w, const float uv_h
) {
    int native_w = 0, native_h = 0;
    video_bridge_get_frame_size(&native_w, &native_h);
    if (native_w <= 0) native_w = source_w;
    if (native_h <= 0) native_h = source_h;

    const float texture_w = uv_w > 0.0f ? (float) source_w / uv_w : (float) source_w;
    const float texture_h = uv_h > 0.0f ? (float) source_h / uv_h : (float) source_h;

    const shader_uniform_key_t key = {
        .res_w = res_w,
        .res_h = res_h,
        .native_w = native_w,
        .native_h = native_h,
        .source_w = source_w,
        .source_h = source_h,
        .texture_w = texture_w,
        .texture_h = texture_h,
        .uv_w = uv_w,
        .uv_h = uv_h,
    };

    shader_contract_output_w = res_w;
    shader_contract_output_h = res_h;
    shader_contract_native_w = native_w;
    shader_contract_native_h = native_h;
    shader_contract_source_w = source_w;
    shader_contract_source_h = source_h;
    shader_contract_texture_w = texture_w;
    shader_contract_texture_h = texture_h;
    shader_contract_uv_w = uv_w;
    shader_contract_uv_h = uv_h;

    if (!shader_uniform_key_valid || memcmp(&key, &shader_uniform_key, sizeof(key)) != 0) {
        shader_uniform_key = key;
        shader_uniform_key_valid = 1;
        if (sh_u_tex >= 0) gl->Uniform1i(sh_u_tex, 0);
        if (sh_u_resolution >= 0) gl->Uniform2f(sh_u_resolution, (float) res_w, (float) res_h);
        if (sh_u_native_resolution >= 0) gl->Uniform2f(sh_u_native_resolution, (float) native_w, (float) native_h);
        if (sh_u_source_resolution >= 0) gl->Uniform2f(sh_u_source_resolution, (float) source_w, (float) source_h);
        if (sh_u_texture_resolution >= 0) gl->Uniform2f(sh_u_texture_resolution, texture_w, texture_h);
        if (sh_u_source_uv_extent >= 0) gl->Uniform2f(sh_u_source_uv_extent, uv_w, uv_h);
    }
    if (sh_u_time >= 0) gl->Uniform1f(sh_u_time, (float) shader_frame_count);
    if (sh_u_frame >= 0) gl->Uniform1i(sh_u_frame, shader_frame_count);

    if (shader_params_upload_dirty) {
        for (int i = 0; i < shader_params_count; i++)
            if (shader_params[i].loc >= 0) gl->Uniform1f(shader_params[i].loc, shader_params[i].value);
        shader_params_upload_dirty = 0;
    }
}

static int draw_gl_pass(
    SDL_Texture *src, const int user_prog, const float l, const float r, const float t, const float b, const int vp_x,
    const int vp_y, const int vp_w, const int vp_h, const int res_w, const int res_h, const int area_scale,
    const enum shader_filter_mode sample_filter
) {
    int src_w = 0, src_h = 0;
    Uint32 src_format = SDL_PIXELFORMAT_UNKNOWN;
    if (!mu_texture_query(src, &src_format, NULL, &src_w, &src_h) || src_w <= 0 || src_h <= 0) return 0;

    const int native_order = src_format == SDL_PIXELFORMAT_RGB565;
    const plain_program_t *plain =
        user_prog || colour_adjustment_needed() ? NULL : plain_program(area_scale, native_order);
    if (!user_prog && !plain && (native_order || !ensure_program())) return 0;

    float texw = 1.0f, texh = 1.0f;
    gl->ActiveTexture(GL_TEXTURE0);
    if (!mu_gl_bind_texture(src, gl->BindTexture, &texw, &texh)) return 0;

    SDL_ScaleMode original_scale = SDL_SCALEMODE_NEAREST;
    const int restore_filter = SDL_GetTextureScaleMode(src, &original_scale);
    const enum shader_filter_mode forced_filter = area_scale ? shader_filter_linear : sample_filter;
    if (forced_filter != shader_filter_inherit) {
        const GLint gl_filter = forced_filter == shader_filter_linear ? GL_LINEAR : GL_NEAREST;
        gl->TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, gl_filter);
        gl->TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, gl_filter);
    }

    const GLfloat v_at_top = 0.0f;
    const GLfloat v_at_bottom = texh;

    const GLfloat verts[] = {
        l, t, 0.0f, v_at_top,    // top left
        r, t, texw, v_at_top,    // top right
        l, b, 0.0f, v_at_bottom, // bottom left
        r, b, texw, v_at_bottom, // bottom right
    };

    gl->Viewport(vp_x, vp_y, vp_w, vp_h);

    const GLint pass_a_pos = user_prog ? sh_a_pos : plain ? plain->pos : a_pos;
    const GLint pass_a_uv = user_prog ? sh_a_uv : plain ? plain->uv : a_uv;

    gl->UseProgram(user_prog ? shader_prog : plain ? plain->id : prog);

    if (plain) {
        set_plain_uniforms(plain, (float) res_w, (float) res_h, (float) src_w, (float) src_h, texw, texh);
    } else if (user_prog) {
        set_shader_uniforms(res_w, res_h, src_w, src_h, texw, texh);
    } else {
        set_colour_uniforms(res_w, res_h, src_w, src_h, texw, texh, area_scale);
    }

    gl->BindBuffer(GL_ARRAY_BUFFER, 0);

    if (pass_a_pos >= 0) {
        gl->VertexAttribPointer(pass_a_pos, 2, GL_FLOAT, GL_FALSE, 4 * sizeof(GLfloat), verts);
        gl->EnableVertexAttribArray(pass_a_pos);
    }
    if (pass_a_uv >= 0) {
        gl->VertexAttribPointer(pass_a_uv, 2, GL_FLOAT, GL_FALSE, 4 * sizeof(GLfloat), verts + 2);
        gl->EnableVertexAttribArray(pass_a_uv);
    }

    gl->DrawArrays(GL_TRIANGLE_STRIP, 0, 4);

    if (forced_filter != shader_filter_inherit && restore_filter) {
        const GLint gl_filter = original_scale == SDL_SCALEMODE_LINEAR ? GL_LINEAR : GL_NEAREST;
        gl->TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, gl_filter);
        gl->TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, gl_filter);
    }

    if (pass_a_pos >= 0) gl->DisableVertexAttribArray(pass_a_pos);
    if (pass_a_uv >= 0) gl->DisableVertexAttribArray(pass_a_uv);

    mu_gl_unbind_texture(src, gl->BindTexture);
    return 1;
}

static int samples_directly(SDL_Renderer *renderer, SDL_Texture *tex, const SDL_Rect *src_rect, const int area_scale) {
    if (!area_scale || src_rect || shader_prog || colour_adjustment_needed()) return 0;

    Uint32 format = SDL_PIXELFORMAT_UNKNOWN;
    return mu_texture_query(tex, &format, NULL, NULL, NULL) && format == SDL_PIXELFORMAT_RGB565
           && mu_renderer_has_format(renderer, format) && plain_program(1, 1) != NULL;
}

static int
area_scale_needed(SDL_Texture *tex, const SDL_Rect *src_rect, const SDL_Rect *dest_rect, const int requested) {
    if (!requested || pass_suppressed || !tex || !dest_rect || dest_rect->w <= 0 || dest_rect->h <= 0) return 0;

    int src_w = 0, src_h = 0;
    if (src_rect) {
        src_w = src_rect->w;
        src_h = src_rect->h;
    } else if (!mu_texture_query(tex, NULL, NULL, &src_w, &src_h)) {
        return 0;
    }

    if (src_w <= 0 || src_h <= 0 || dest_rect->w < src_w || dest_rect->h < src_h) return 0;
    return dest_rect->w % src_w != 0 || dest_rect->h % src_h != 0;
}

static void colour_render_pass_internal(
    SDL_Renderer *renderer, SDL_Texture *tex, const SDL_Rect *src_rect, const SDL_Rect *dest_rect,
    const int request_area_scale
) {
    const uint64_t pass_start = perf_begin();
    shader_contract_render_operations = 0;
    shader_contract_pixels = 0;
    shader_contract_preparation_copy = 0;
    const int area_scale = area_scale_needed(tex, src_rect, dest_rect, request_area_scale);
    if (!colour_pass_needed() && !area_scale) {
        SDL_RenderTexture(renderer, tex, MU_FRECT(src_rect), MU_FRECT(dest_rect));
        shader_contract_render_operations = 1;
        shader_contract_pixels =
            dest_rect && dest_rect->w > 0 && dest_rect->h > 0 ? (uint64_t) dest_rect->w * (uint64_t) dest_rect->h : 0;
        perf_end(perf_stage_colour_pass, pass_start);
        return;
    }

    if (!ensure_dispatch()) {
        SDL_RenderTexture(renderer, tex, MU_FRECT(src_rect), MU_FRECT(dest_rect));
        shader_contract_render_operations = 1;
        shader_contract_pixels =
            dest_rect && dest_rect->w > 0 && dest_rect->h > 0 ? (uint64_t) dest_rect->w * (uint64_t) dest_rect->h : 0;
        perf_end(perf_stage_colour_pass, pass_start);
        return;
    }

    SDL_FlushRenderer(renderer);

    ensure_shader_program();
    const int use_shader = shader_prog != 0;

    SDL_Texture *prev_target = SDL_GetRenderTarget(renderer);
    SDL_Texture *gl_src = tex;

    if ((mux_retro_get_pixel_format() != RETRO_PIXEL_FORMAT_XRGB8888 || src_rect)
        && !samples_directly(renderer, tex, src_rect, area_scale)) {
        int source_w = dest_rect->w;
        int source_h = dest_rect->h;
        if (use_shader || area_scale) {
            if (src_rect) {
                source_w = src_rect->w;
                source_h = src_rect->h;
            } else if (!mu_texture_query(tex, NULL, NULL, &source_w, &source_h)) {
                source_w = dest_rect->w;
                source_h = dest_rect->h;
            }
        }

        if (!ensure_target(
                renderer, &adjusted_tex, &adjusted_w, &adjusted_h, source_w, source_h, SDL_PIXELFORMAT_ARGB8888
            )
            || !SDL_SetRenderTarget(renderer, adjusted_tex)) {
            SDL_RenderTexture(renderer, tex, MU_FRECT(src_rect), MU_FRECT(dest_rect));
            shader_contract_render_operations++;
            shader_contract_pixels += (uint64_t) dest_rect->w * (uint64_t) dest_rect->h;
            perf_end(perf_stage_colour_pass, pass_start);
            return;
        }
        SDL_RenderTexture(renderer, tex, MU_FRECT(src_rect), NULL);
        shader_contract_render_operations++;
        shader_contract_preparation_copy = 1;
        shader_contract_pixels += (uint64_t) source_w * (uint64_t) source_h;
        SDL_SetRenderTarget(renderer, prev_target);
        gl_src = adjusted_tex;
    }

    if (!ensure_target(
            renderer, &output_tex, &output_w, &output_h, dest_rect->w, dest_rect->h, SDL_PIXELFORMAT_ABGR8888
        )) {
        SDL_RenderTexture(renderer, tex, MU_FRECT(src_rect), MU_FRECT(dest_rect));
        shader_contract_render_operations++;
        shader_contract_pixels += (uint64_t) dest_rect->w * (uint64_t) dest_rect->h;
        perf_end(perf_stage_colour_pass, pass_start);
        return;
    }

    GLint prev_program = 0;
    gl->GetIntegerv(GL_CURRENT_PROGRAM, &prev_program);

    GLint prev_viewport[4] = {0};
    gl->GetIntegerv(GL_VIEWPORT, prev_viewport);

    const GLboolean prev_blend_enabled = gl->IsEnabled(GL_BLEND);
    const GLboolean prev_scissor_enabled = gl->IsEnabled(GL_SCISSOR_TEST);

    gl->Disable(GL_BLEND);
    gl->Disable(GL_SCISSOR_TEST);

    int drew = 0;

    if (use_shader && shader_direct_source && !area_scale && !src_rect
        && mux_retro_get_pixel_format() == RETRO_PIXEL_FORMAT_XRGB8888 && !colour_adjustment_needed()) {
        if (SDL_SetRenderTarget(renderer, output_tex)) {
            shader_frame_count++;
            drew = draw_gl_pass(
                gl_src, 1, -1.0f, 1.0f, -1.0f, 1.0f, 0, 0, dest_rect->w, dest_rect->h, dest_rect->w, dest_rect->h, 0,
                shader_filter
            );
            shader_contract_render_operations++;
            shader_contract_pixels += (uint64_t) dest_rect->w * (uint64_t) dest_rect->h;
        }
    } else if (use_shader) {
        int source_w = 0;
        int source_h = 0;
        SDL_ScaleMode source_scale = SDL_SCALEMODE_NEAREST;

        if (mu_texture_query(gl_src, NULL, NULL, &source_w, &source_h) && source_w > 0 && source_h > 0
            && ensure_target(renderer, &work_tex, &work_w, &work_h, source_w, source_h, SDL_PIXELFORMAT_ABGR8888)) {
            if (!SDL_GetTextureScaleMode(gl_src, &source_scale)) source_scale = SDL_SCALEMODE_NEAREST;
            SDL_SetTextureScaleMode(work_tex, source_scale);

            if (SDL_SetRenderTarget(renderer, work_tex)) {
                // Prepare colour and channel order without changing the shader's source-pixel grid.
                const int colour_ok = draw_gl_pass(
                    gl_src, 0, -1.0f, 1.0f, -1.0f, 1.0f, 0, 0, source_w, source_h, source_w, source_h, 0,
                    shader_filter_inherit
                );
                shader_contract_render_operations++;
                shader_contract_preparation_copy = 1;
                shader_contract_pixels += (uint64_t) source_w * (uint64_t) source_h;

                if (colour_ok && SDL_SetRenderTarget(renderer, output_tex)) {
                    shader_frame_count++;
                    drew = draw_gl_pass(
                        work_tex, 1, -1.0f, 1.0f, -1.0f, 1.0f, 0, 0, dest_rect->w, dest_rect->h, dest_rect->w,
                        dest_rect->h, 0, shader_filter
                    );
                    shader_contract_render_operations++;
                    shader_contract_pixels += (uint64_t) dest_rect->w * (uint64_t) dest_rect->h;
                }
            }
        }
    }

    int drew_direct = 0;
    if (!drew && !use_shader && !prev_target) {
        int out_w = 0;
        int out_h = 0;

        if (SDL_GetCurrentRenderOutputSize(renderer, &out_w, &out_h) && out_h > 0) {
            drew_direct = draw_gl_pass(
                gl_src, 0, -1.0f, 1.0f, 1.0f, -1.0f, dest_rect->x, out_h - dest_rect->y - dest_rect->h, dest_rect->w,
                dest_rect->h, dest_rect->w, dest_rect->h, area_scale, shader_filter_inherit
            );
            shader_contract_render_operations++;
            shader_contract_pixels += (uint64_t) dest_rect->w * (uint64_t) dest_rect->h;
        }
    }

    if (!drew && !drew_direct && SDL_SetRenderTarget(renderer, output_tex)) {
        drew = draw_gl_pass(
            gl_src, 0, -1.0f, 1.0f, -1.0f, 1.0f, 0, 0, dest_rect->w, dest_rect->h, dest_rect->w, dest_rect->h,
            area_scale, shader_filter_inherit
        );
        shader_contract_render_operations++;
        shader_contract_pixels += (uint64_t) dest_rect->w * (uint64_t) dest_rect->h;
    }

    gl->UseProgram((GLuint) prev_program);
    gl->Viewport(prev_viewport[0], prev_viewport[1], prev_viewport[2], prev_viewport[3]);
    if (prev_blend_enabled) gl->Enable(GL_BLEND);
    if (prev_scissor_enabled) gl->Enable(GL_SCISSOR_TEST);

    SDL_SetRenderTarget(renderer, prev_target);

    if (drew_direct) {
        perf_end(perf_stage_colour_pass, pass_start);
        return;
    }

    if (drew)
        SDL_RenderTexture(renderer, output_tex, NULL, MU_FRECT(dest_rect));
    else
        SDL_RenderTexture(renderer, tex, MU_FRECT(src_rect), MU_FRECT(dest_rect));
    shader_contract_render_operations++;
    shader_contract_pixels += (uint64_t) dest_rect->w * (uint64_t) dest_rect->h;
    perf_end(perf_stage_colour_pass, pass_start);
}

void colour_prepare(const int area_scale) {
    if ((!colour_pass_needed() && !area_scale) || !ensure_dispatch()) return;

    ensure_shader_program();
    const int scaled = area_scale && !shader_prog;
    const int native_order = scaled && mux_retro_get_pixel_format() != RETRO_PIXEL_FORMAT_XRGB8888;
    if (colour_adjustment_needed() || !plain_program(scaled, native_order)) ensure_program();
}

void colour_render_pass(SDL_Renderer *renderer, SDL_Texture *tex, const SDL_Rect *src_rect, const SDL_Rect *dest_rect) {
    colour_render_pass_internal(renderer, tex, src_rect, dest_rect, 0);
}

void colour_render_pass_area_scaled(
    SDL_Renderer *renderer, SDL_Texture *tex, const SDL_Rect *src_rect, const SDL_Rect *dest_rect
) {
    colour_render_pass_internal(renderer, tex, src_rect, dest_rect, 1);
}

void colour_shader_export_contract(FILE *stream) {
    if (!stream) return;

    const int active = shader_prog != 0 && shader_loaded_index > 0 && shader_loaded_index < shader_count;
    const char *name = active ? shader_names[shader_loaded_index] : "none";
    const char *filter = shader_filter == shader_filter_linear    ? "linear"
                         : shader_filter == shader_filter_nearest ? "nearest"
                                                                  : "inherit";

    fprintf(stream, "shader_active,%d\n", active);
    fprintf(stream, "shader_name,%s\n", name);
    fprintf(stream, "shader_filter,%s\n", filter);
    fprintf(stream, "shader_filter_source,%s\n", shader_filter_declared ? "declared" : "global_default");
    fprintf(stream, "shader_direct_source,%d\n", shader_direct_source);
    fprintf(stream, "shader_u_tex,0\n");
    fprintf(stream, "shader_u_resolution,%dx%d\n", shader_contract_output_w, shader_contract_output_h);
    fprintf(stream, "shader_u_native_resolution,%dx%d\n", shader_contract_native_w, shader_contract_native_h);
    fprintf(stream, "shader_u_source_resolution,%dx%d\n", shader_contract_source_w, shader_contract_source_h);
    fprintf(stream, "shader_u_texture_resolution,%.4fx%.4f\n", shader_contract_texture_w, shader_contract_texture_h);
    fprintf(stream, "shader_u_source_uv_extent,%.6fx%.6f\n", shader_contract_uv_w, shader_contract_uv_h);
    fprintf(stream, "shader_u_frame,%d\n", shader_frame_count);
    fprintf(stream, "shader_u_time,%.1f\n", (double) shader_frame_count);
    fprintf(stream, "shader_parameter_count,%d\n", shader_params_count);
    fprintf(stream, "shader_render_operations,%u\n", shader_contract_render_operations);
    fprintf(stream, "shader_processed_pixels,%llu\n", (unsigned long long) shader_contract_pixels);
    fprintf(stream, "shader_preparation_copy,%d\n", shader_contract_preparation_copy);
    for (int i = 0; i < shader_params_count; i++)
        fprintf(stream, "shader_parameter_%s,%.6f\n", shader_params[i].name, (double) shader_params[i].value);
}

unsigned colour_shader_render_operations(void) {
    return shader_contract_render_operations;
}

uint64_t colour_shader_processed_pixels(void) {
    return shader_contract_pixels;
}
