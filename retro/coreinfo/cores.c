#include "coreinfo.h"

#define NO_SAVE_STATES .save_states = coreinfo_rule_unsupported

// Cores that need something other than every feature on. A core that is not listed gets the
// defaults, and still loses save states when it reports nothing to save.
const struct coreinfo_core coreinfo_cores[] = {
    {"arduous", NO_SAVE_STATES},
    {"bennugd", NO_SAVE_STATES},
    {"cannonball", NO_SAVE_STATES},
    {"daphne", NO_SAVE_STATES},
    {"dosbox_core", NO_SAVE_STATES},
    {"dosbox_svn", NO_SAVE_STATES},
    {"easyrpg", NO_SAVE_STATES},
    {"emux_chip8", NO_SAVE_STATES},
    {"emux_gb", NO_SAVE_STATES},
    {"emux_nes", NO_SAVE_STATES},
    {"emux_sms", NO_SAVE_STATES},
    {"flycastvl", .save_states = coreinfo_rule_blocked, .run_ahead = coreinfo_rule_blocked,
     .netplay = coreinfo_rule_blocked, .state_load_policy = coreinfo_state_load_exact},
    {"freej2me", NO_SAVE_STATES},
    {"frodo", NO_SAVE_STATES},
    {"galaksija", NO_SAVE_STATES},
    {"gme", NO_SAVE_STATES},
    {"gw", NO_SAVE_STATES},
    {"karashi", .netplay = coreinfo_rule_unsupported, .state_max_bytes = 1572864},
    {"lowresnx", NO_SAVE_STATES},
    {"lutro", NO_SAVE_STATES},
    {"mame2003_midway", .save_states = coreinfo_rule_blocked, .run_ahead = coreinfo_rule_blocked,
     .netplay = coreinfo_rule_blocked},
    {"mame2010", NO_SAVE_STATES},
    {"minivmac", NO_SAVE_STATES},
    {"mupen64plus_next", .state_warmup_frames = 1},
    {"nxengine", NO_SAVE_STATES},
    {"openlara", NO_SAVE_STATES},
    {"picante8", .run_ahead = coreinfo_rule_unsupported, .netplay = coreinfo_rule_unsupported},
    {"pocketcdg", NO_SAVE_STATES},
    {"same_cdi", NO_SAVE_STATES},
    {"scummvm", NO_SAVE_STATES},
    {"tyrquake", NO_SAVE_STATES},
    {"vemulator", NO_SAVE_STATES},
    {"virtualjaguar", NO_SAVE_STATES},
    {"vitaquake2", NO_SAVE_STATES},
    {"vitaquake2-rogue", NO_SAVE_STATES},
    {"vitaquake2-xatrix", NO_SAVE_STATES},
    {"vitaquake2-zaero", NO_SAVE_STATES},
};

const size_t coreinfo_core_count = sizeof(coreinfo_cores) / sizeof(coreinfo_cores[0]);
