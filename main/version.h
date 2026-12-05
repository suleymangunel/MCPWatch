#pragma once
#include <stdio.h>

#include "esp_app_desc.h"

#define FW_NAME "MCPWatch"

// "v" + PROJECT_VER from CMakeLists.txt - the only place the version number is written
// (the release workflow checks the tag against it and writes the install page's manifest from it)
static inline const char *fw_version(void)
{
    static char v[40];
    if (!v[0]) snprintf(v, sizeof(v), "v%s", esp_app_get_description()->version);
    return v;
}
#define FW_VERSION fw_version()
