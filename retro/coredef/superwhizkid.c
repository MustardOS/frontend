#include "coredef.h"

static const struct coredef_option options[] = {
    {.key = "superwhizkid_flicker_reduction", .value = "auto"},
};

COREDEF_CORE(superwhizkid, "superwhizkid", options);
