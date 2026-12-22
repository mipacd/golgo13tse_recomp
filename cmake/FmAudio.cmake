# Optional authored FM music renderer.
get_filename_component(GOLGO_FM_ROOT "${CMAKE_CURRENT_LIST_DIR}/.." ABSOLUTE)
if(NOT TARGET golgo13_fm)
  include("${CMAKE_CURRENT_LIST_DIR}/Dependencies.cmake")
  golgo_fetch_dependency(ymfm GOLGO_YMFM_SOURCE_DIR)
  include("${CMAKE_CURRENT_LIST_DIR}/FmPortability.cmake")
  golgo_prepare_fm_sources("${GOLGO_YMFM_SOURCE_DIR}" GOLGO_FM_BUILD_SOURCE_DIR)
  add_library(golgo13_fm STATIC "${GOLGO_FM_ROOT}/src/host/fm_music.cpp"
    "${GOLGO_FM_BUILD_SOURCE_DIR}/ymfm_opn.cpp" "${GOLGO_FM_BUILD_SOURCE_DIR}/ymfm_opl.cpp"
    "${GOLGO_FM_BUILD_SOURCE_DIR}/ymfm_adpcm.cpp" "${GOLGO_FM_BUILD_SOURCE_DIR}/ymfm_ssg.cpp"
    "${GOLGO_FM_BUILD_SOURCE_DIR}/ymfm_pcm.cpp")
  target_include_directories(golgo13_fm PRIVATE "${GOLGO_FM_BUILD_SOURCE_DIR}")
  configure_file("${GOLGO_YMFM_SOURCE_DIR}/LICENSE" "${CMAKE_BINARY_DIR}/dependency-licenses/YMFM.txt" COPYONLY)
  set_target_properties(golgo13_fm PROPERTIES CXX_STANDARD 17 CXX_STANDARD_REQUIRED YES CXX_EXTENSIONS OFF)
endif()
