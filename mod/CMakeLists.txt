cmake_minimum_required(VERSION 3.20)
project(PegglePvP VERSION 0.3.1 LANGUAGES C CXX RC)

if(NOT MSVC OR NOT CMAKE_SIZEOF_VOID_P EQUAL 4)
  message(FATAL_ERROR "Peggle is a 32-bit game. Configure with Visual Studio and -A Win32.")
endif()

set(MINHOOK_DIR "" CACHE PATH "MinHook source folder (contains include/MinHook.h)")
if(NOT EXISTS "${MINHOOK_DIR}/include/MinHook.h")
  message(FATAL_ERROR "Set MINHOOK_DIR to a MinHook source folder.")
endif()

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
add_compile_options(/W4 /utf-8 "$<$<COMPILE_LANGUAGE:CXX>:/EHsc;/permissive->")

# The same source and compiler give the same files, so that a download can be checked:
# no build times, and no folder names from the PC that built them.
add_compile_options("$<$<COMPILE_LANGUAGE:C,CXX>:/experimental:deterministic;/pathmap:${CMAKE_CURRENT_SOURCE_DIR}=mod;/wd5049>")
add_link_options(/Brepro /INCREMENTAL:NO)
string(APPEND CMAKE_STATIC_LINKER_FLAGS " /Brepro")

# Name, version and description for Windows to show.
function(add_version_info target description type)
  if(type STREQUAL "VFT_DLL")
    set(FILE_NAME "${target}.dll")
  else()
    set(FILE_NAME "${target}.exe")
  endif()
  set(FILE_DESCRIPTION "${description}")
  set(FILE_TYPE "${type}")
  configure_file(version.rc.in "${CMAKE_CURRENT_BINARY_DIR}/${target}.rc" @ONLY)
  target_sources(${target} PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/${target}.rc")
endfunction()

add_library(minhook STATIC
  "${MINHOOK_DIR}/src/buffer.c"
  "${MINHOOK_DIR}/src/hook.c"
  "${MINHOOK_DIR}/src/trampoline.c"
  "${MINHOOK_DIR}/src/hde/hde32.c")
target_include_directories(minhook PUBLIC "${MINHOOK_DIR}/include")
target_compile_options(minhook PRIVATE /W0)

add_library(PegglePvP SHARED
  src/main.cpp src/game.cpp src/coop.cpp src/match.cpp src/net.cpp src/protocol.cpp src/ui.cpp src/pvp.h)
target_link_libraries(PegglePvP PRIVATE minhook ws2_32 user32 gdi32)
add_version_info(PegglePvP "Multiplayer mod for Peggle Deluxe" VFT_DLL)

add_executable(PeggleLauncher launcher/launcher.cpp launcher/launcher.manifest)
target_link_libraries(PeggleLauncher PRIVATE user32 shell32)
target_link_options(PeggleLauncher PRIVATE /MANIFESTUAC:NO) # it is in launcher.manifest
add_version_info(PeggleLauncher "Starts Peggle Deluxe and loads the multiplayer mod into it" VFT_APP)

# Practice opponent, for testing a match without a second player.
add_executable(PeggleBot tests/bot.cpp src/match.cpp src/net.cpp src/protocol.cpp)
target_link_libraries(PeggleBot PRIVATE ws2_32 user32)
add_version_info(PeggleBot "Practice opponent for the Peggle multiplayer mod" VFT_APP)

# Borderless display mod: a separate DLL that also works without the 1v1 mod.
if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/display/CMakeLists.txt")
  add_subdirectory(display)
endif()

enable_testing()
function(pvp_test name)
  add_executable(${name} tests/${name}.cpp ${ARGN})
  target_include_directories(${name} PRIVATE src)
  target_link_libraries(${name} PRIVATE ws2_32 user32 gdi32)
  add_test(NAME ${name} COMMAND ${name})
  set_tests_properties(${name} PROPERTIES TIMEOUT 60)
endfunction()
pvp_test(test_net src/net.cpp src/protocol.cpp)
pvp_test(test_joincode src/net.cpp src/protocol.cpp)
pvp_test(test_match src/match.cpp)
pvp_test(test_ball)
pvp_test(test_ui src/net.cpp src/protocol.cpp) # includes src/ui.cpp itself
pvp_test(test_glue src/match.cpp) # includes src/main.cpp itself
