include("$ENV{VITASDK}/share/vita.cmake" REQUIRED)
if(NOT GOLGO_LOW_POWER OR GOLGO_NATIVE_FM OR GOLGO_NATIVE_SHADERS)
  message(FATAL_ERROR "Vita requires the reduced native feature profile")
endif()
target_sources(golgo13_native PRIVATE vita_platform.cpp)
set_target_properties(golgo13_native PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}")
target_include_directories(golgo13_native PRIVATE "${CMAKE_CURRENT_LIST_DIR}")
target_compile_options(golgo13_native_runtime PRIVATE -O3 -fexceptions)
target_compile_options(golgo13_native PRIVATE -O3 -fexceptions)
target_link_options(golgo13_native PRIVATE -Wl,-Map=${CMAKE_BINARY_DIR}/golgo13-vita.map)
find_package(Python3 COMPONENTS Interpreter REQUIRED)
set(art "${CMAKE_CURRENT_BINARY_DIR}/livearea")
add_custom_command(OUTPUT "${art}/icon0.png" "${art}/bg.png" "${art}/startup.png"
  COMMAND "${Python3_EXECUTABLE}" "${ROOT}/tools/vita/create_livearea.py" "${art}"
  DEPENDS "${ROOT}/tools/vita/create_livearea.py")
add_custom_target(golgo13_vita_art DEPENDS "${art}/icon0.png" "${art}/bg.png" "${art}/startup.png")
add_dependencies(golgo13_native golgo13_vita_art)
vita_create_self(eboot.bin golgo13_native)
set(content FILE "${ROOT}/assets/prg.bin" prg.bin FILE "${ROOT}/assets/chr.bin" chr.bin
  FILE "${ROOT}/LICENSE" LICENSE FILE "${ROOT}/THIRD_PARTY_NOTICES.md" THIRD_PARTY_NOTICES.md
  FILE "${CMAKE_BINARY_DIR}/dependency-licenses/SDL2.txt" licenses/SDL2.txt
  FILE "${ROOT}/packaging/licenses/gcc/COPYING3" licenses/gcc/COPYING3
  FILE "${ROOT}/packaging/licenses/gcc/COPYING.RUNTIME" licenses/gcc/COPYING.RUNTIME
  FILE "${art}/icon0.png" sce_sys/icon0.png
  FILE "${art}/bg.png" sce_sys/livearea/contents/bg.png
  FILE "${art}/startup.png" sce_sys/livearea/contents/startup.png
  FILE "${CMAKE_CURRENT_LIST_DIR}/template.xml" sce_sys/livearea/contents/template.xml)
if(GOLGO_VITA_IPS)
  if(NOT EXISTS "${GOLGO_VITA_IPS}")
    message(FATAL_ERROR "Optional Vita IPS file is missing")
  endif()
  # VitaSDK's pack helper assembles command-line resource flags. Stage a simple
  # filename so user patch names containing spaces or parentheses stay valid.
  configure_file("${GOLGO_VITA_IPS}" "${CMAKE_CURRENT_BINARY_DIR}/content/decensor.ips" COPYONLY)
  list(APPEND content FILE "${CMAKE_CURRENT_BINARY_DIR}/content/decensor.ips" decensor.ips)
endif()
vita_create_vpk(Golgo13-Vita.vpk GOLG00013 eboot.bin VERSION "01.03" NAME "Golgo 13 Recomp" ${content})
add_custom_target(golgo13_vita_package_check ALL
  COMMAND "${Python3_EXECUTABLE}" "${ROOT}/tools/vita/verify_package.py" "${CMAKE_CURRENT_BINARY_DIR}/Golgo13-Vita.vpk"
  DEPENDS Golgo13-Vita.vpk-vpk
  COMMENT "Checking Vita installer-compatible LiveArea resources" VERBATIM)
