cmake_minimum_required(VERSION 3.20)
project(PegglePvP C CXX)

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

add_executable(PeggleLauncher launcher/launcher.cpp)
target_link_libraries(PeggleLauncher PRIVATE user32 shell32)

# Practice opponent, for testing a match without a second player.
add_executable(PeggleBot tests/bot.cpp src/match.cpp src/net.cpp src/protocol.cpp)
target_link_libraries(PeggleBot PRIVATE ws2_32 user32)

# Borderless display mod: a separate DLL that also works without the multiplayer mod.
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
