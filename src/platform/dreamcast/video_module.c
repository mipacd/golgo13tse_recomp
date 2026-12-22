// Keep the project adapter in the same translation unit as the downloaded
// video module: its cable/region variables intentionally have file scope.
#include "startup/startup_support.c"

void STARTUP_Adopt_KOS_Video(uint32_t cable_type, uint32_t console_region)
{
    STARTUP_cable_type = cable_type;
    STARTUP_console_region = console_region;
    cable_mode = cable_type << 8;
    video_region = console_region == 2;
}
