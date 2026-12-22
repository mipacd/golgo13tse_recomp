# Shared by native and console hosts. These are build exclusions, not menu defaults.
if(CMAKE_SYSTEM_NAME MATCHES "^(Dreamcast|Nintendo3DS|Vita)$" OR GOLGO_PLATFORM MATCHES "^(Dreamcast|Vita|3DS|Win98)$")
  set(GOLGO_LOW_POWER ON CACHE BOOL "Reduced feature console target" FORCE)
endif()
option(GOLGO_LOW_POWER "Exclude GLSL filters and FM synthesizers; use float APU output" OFF)
if(GOLGO_LOW_POWER)
  add_compile_definitions(GOLGO_LOW_POWER CYC_FLOAT_AUDIO CYC_NO_FM CYC_MMC1_FAST)
endif()
