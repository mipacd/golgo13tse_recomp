# GPU postprocessing.
get_filename_component(GOLGO_GLSL_ROOT "${CMAKE_CURRENT_LIST_DIR}/.." ABSOLUTE)
include("${CMAKE_CURRENT_LIST_DIR}/Dependencies.cmake")
golgo_fetch_dependency(stb GOLGO_STB_SOURCE_DIR)
add_library(golgo13_native_shaders STATIC
  "${GOLGO_GLSL_ROOT}/src/host/shader_pipeline.cpp" "${GOLGO_GLSL_ROOT}/src/host/shader_preset.cpp"
  "${GOLGO_GLSL_ROOT}/src/native/sdl_shader_renderer.cpp")
target_include_directories(golgo13_native_shaders PUBLIC "${GOLGO_GLSL_ROOT}/src/host" "${GOLGO_GLSL_ROOT}/src/native"
  PRIVATE "${GOLGO_STB_SOURCE_DIR}")
configure_file("${GOLGO_STB_SOURCE_DIR}/LICENSE" "${CMAKE_BINARY_DIR}/dependency-licenses/stb.txt" COPYONLY)
target_link_libraries(golgo13_native_shaders PUBLIC SDL2::SDL2)
target_compile_definitions(golgo13_native_shaders INTERFACE GOLGO_NATIVE_SHADERS)
set_target_properties(golgo13_native_shaders PROPERTIES CXX_STANDARD 17 CXX_STANDARD_REQUIRED YES CXX_EXTENSIONS OFF)
