#include "coredef.h"

static const struct coredef_option options[] = {
    {.key = "karashi_md_pad", .value = "6 button", .six_button = 1},
};

COREDEF_CORE(karashi, "karashi", options);
