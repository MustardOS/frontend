#include <string.h>
#include <common/runtime/init.h>
#include <common/runtime/log.h>
#include "../core/core.h"
#include "coreinfo.h"

#define STATE_MAX_DEFAULT (512U * 1024U * 1024U)

static char active_name[128];
static int features[coreinfo_feature_count];
static enum coreinfo_feature_reason feature_reasons[coreinfo_feature_count];
static size_t state_max_bytes;
static int state_warmup_frames;
static enum coreinfo_state_load_policy state_load_policy;

static void apply_rule(const enum coreinfo_feature feature, const enum coreinfo_rule rule) {
    if (rule == coreinfo_rule_allow) return;

    features[feature] = 0;
    feature_reasons[feature] =
        rule == coreinfo_rule_blocked ? coreinfo_reason_packaged_rule : coreinfo_reason_core_unsupported;
}

static void apply_core(void) {
    for (size_t index = 0; index < coreinfo_core_count; index++) {
        const struct coreinfo_core *core = &coreinfo_cores[index];
        if (strcmp(core->name, active_name) != 0) continue;

        apply_rule(coreinfo_feature_save_states, core->save_states);
        apply_rule(coreinfo_feature_run_ahead, core->run_ahead);
        apply_rule(coreinfo_feature_netplay, core->netplay);
        if (core->state_max_bytes) state_max_bytes = core->state_max_bytes;
        state_warmup_frames = core->state_warmup_frames;
        state_load_policy = core->state_load_policy;
        return;
    }
}

void coreinfo_init(const char *core_path) {
    memset(active_name, 0, sizeof(active_name));
    for (int feature = 0; feature < coreinfo_feature_count; feature++) {
        features[feature] = 1;
        feature_reasons[feature] = coreinfo_reason_available;
    }
    state_max_bytes = STATE_MAX_DEFAULT;
    state_warmup_frames = 0;
    state_load_policy = coreinfo_state_load_core;

    if (!core_get_name(core_path, active_name, sizeof(active_name))) {
        LOG_WARN(mux_module, "Could not resolve core information name");
        return;
    }

    apply_core();
    if (!features[coreinfo_feature_save_states]) {
        if (features[coreinfo_feature_run_ahead]) {
            features[coreinfo_feature_run_ahead] = 0;
            feature_reasons[coreinfo_feature_run_ahead] = coreinfo_reason_requires_save_states;
        }
        if (features[coreinfo_feature_netplay]) {
            features[coreinfo_feature_netplay] = 0;
            feature_reasons[coreinfo_feature_netplay] = coreinfo_reason_requires_save_states;
        }
    }

    LOG_INFO(
        mux_module, "Core information '%s': states=%s run-ahead=%s netplay=%s state-limit=%zu warm-up=%d", active_name,
        features[coreinfo_feature_save_states] ? "enabled" : "disabled",
        features[coreinfo_feature_run_ahead] ? "enabled" : "disabled",
        features[coreinfo_feature_netplay] ? "enabled" : "disabled", state_max_bytes, state_warmup_frames
    );
}

int coreinfo_feature_enabled(const enum coreinfo_feature feature) {
    return feature < coreinfo_feature_count ? features[feature] : 0;
}

enum coreinfo_feature_reason coreinfo_feature_reason_for(const enum coreinfo_feature feature) {
    return feature < coreinfo_feature_count ? feature_reasons[feature] : coreinfo_reason_core_unsupported;
}

size_t coreinfo_state_max_bytes(void) {
    return state_max_bytes;
}

int coreinfo_state_warmup_frames(void) {
    return state_warmup_frames;
}

enum coreinfo_state_load_policy coreinfo_state_load_policy(void) {
    return state_load_policy;
}

const char *coreinfo_name(void) {
    return active_name;
}
