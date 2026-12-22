#pragma once
#include "startup_support.h"

// Adopt the already initialized KOS environment without resetting its GPU.
void STARTUP_Adopt_KOS_Video(uint32_t cable_type, uint32_t console_region);
