# Retain this cache key so old command lines and artifact audits keep working.
# There is only one shipping engine; stale reference caches must fail explicitly.
set(GOLGO_BACKEND "native" CACHE STRING "Native semantic engine")
set_property(CACHE GOLGO_BACKEND PROPERTY STRINGS native)
if(NOT GOLGO_BACKEND STREQUAL "native")
  message(FATAL_ERROR
    "GOLGO_BACKEND='${GOLGO_BACKEND}' is no longer supported. "
    "The NESRecomp cycle/compat backends have been retired. "
    "Configure a fresh build directory or pass -DGOLGO_BACKEND=native.")
endif()
