#include <string.h>
#include <common/platform/device.h>
#include <common/platform/input.h>
#include "coredef.h"

#define COREDEF(IDENT) COREDEF_DECLARE(IDENT)
COREDEF_LIST
#undef COREDEF

static const struct coredef_core *const registry[] = {
#define COREDEF(IDENT) &coredef_##IDENT,
    COREDEF_LIST
#undef COREDEF
};

const char *coredef_lookup(const char *core_name, const char *key) {
    if (!core_name || !*core_name || !key || !*key) return NULL;

    for (size_t i = 0; i < sizeof(registry) / sizeof(registry[0]); i++) {
        const struct coredef_core *core = registry[i];
        if (strcmp(core->name, core_name) != 0) continue;

        for (size_t o = 0; o < core->count; o++) {
            const struct coredef_option *option = &core->options[o];
            if (option->slow_readback && !device.gpu.slow_readback) continue;
            if (option->six_button && !mux_input_board_has(mux_input_c)) continue;
            if (strcmp(option->key, key) == 0) return option->value;
        }

        return NULL;
    }

    return NULL;
}

int coredef_freeze_children(const char *core_name) {
    if (!core_name || !*core_name) return 0;

    for (size_t i = 0; i < sizeof(registry) / sizeof(registry[0]); i++)
        if (strcmp(registry[i]->name, core_name) == 0) return registry[i]->freeze_children;

    return 0;
}

int coredef_threaded_run(const char *core_name) {
    if (!core_name || !*core_name) return 0;

    for (size_t i = 0; i < sizeof(registry) / sizeof(registry[0]); i++)
        if (strcmp(registry[i]->name, core_name) == 0) return registry[i]->threaded_run;

    return 0;
}

int coredef_sound_paced(const char *core_name) {
    if (!core_name || !*core_name) return 0;

    for (size_t i = 0; i < sizeof(registry) / sizeof(registry[0]); i++)
        if (strcmp(registry[i]->name, core_name) == 0) return registry[i]->sound_paced;

    return 0;
}

const int *coredef_source_target(const char *core_name) {
    if (!core_name || !*core_name) return NULL;

    for (size_t i = 0; i < sizeof(registry) / sizeof(registry[0]); i++)
        if (strcmp(registry[i]->name, core_name) == 0) return registry[i]->source_target;

    return NULL;
}
