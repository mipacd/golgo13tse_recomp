# CPack's default source generator recursively archives the working tree,
# including ignored local ROMs and assets. Only the explicit source whitelist
# in tools/package_desktop_source.py is supported for source distributions.
if(CPACK_INSTALLED_DIRECTORIES)
  message(FATAL_ERROR "Recursive CPack source packaging is disabled. Run tools/package_desktop_source.py for the ROM-free source archive.")
endif()
