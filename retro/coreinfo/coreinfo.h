#pragma once

#include <stddef.h>

enum coreinfo_feature {
    coreinfo_feature_save_states = 0,
    coreinfo_feature_run_ahead,
    coreinfo_feature_netplay,
    coreinfo_feature_count
};

enum coreinfo_feature_reason {
    coreinfo_reason_available = 0,
    coreinfo_reason_core_unsupported,
    coreinfo_reason_packaged_rule,
    coreinfo_reason_requires_save_states
};

enum coreinfo_state_load_policy { coreinfo_state_load_core = 0, coreinfo_state_load_exact };

// Unsupported means the core cannot do it, blocked means Pickles turns it off for safety.
enum coreinfo_rule { coreinfo_rule_allow = 0, coreinfo_rule_unsupported, coreinfo_rule_blocked };

struct coreinfo_core {
    const char *name;
    enum coreinfo_rule save_states;
    enum coreinfo_rule run_ahead;
    enum coreinfo_rule netplay;
    size_t state_max_bytes;
    int state_warmup_frames;
    enum coreinfo_state_load_policy state_load_policy;
};

extern const struct coreinfo_core coreinfo_cores[];
extern const size_t coreinfo_core_count;

void coreinfo_init(const char *core_path);

int coreinfo_feature_enabled(enum coreinfo_feature feature);

enum coreinfo_feature_reason coreinfo_feature_reason_for(enum coreinfo_feature feature);

size_t coreinfo_state_max_bytes(void);

int coreinfo_state_warmup_frames(void);

enum coreinfo_state_load_policy coreinfo_state_load_policy(void);

const char *coreinfo_name(void);
