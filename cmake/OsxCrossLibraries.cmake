# Loaded after CMake's compiler/platform rules by the OSXCross toolchain.
# Apple's libtool (or llvm-libtool-darwin) splits universal objects into proper
# architecture-specific archives and creates the symbol indexes for each slice.
if(NOT EXISTS "${CMAKE_LIBTOOL}")
  message(FATAL_ERROR "OSXCross Darwin libtool is missing: ${CMAKE_LIBTOOL}")
endif()
foreach(language C CXX OBJC OBJCXX)
  set(CMAKE_${language}_CREATE_STATIC_LIBRARY
    "\"${CMAKE_LIBTOOL}\" -static -o <TARGET> <LINK_FLAGS> <OBJECTS>")
endforeach()
