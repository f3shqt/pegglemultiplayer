cmake_minimum_required(VERSION 3.20)
project(PegglePvP VERSION 108.0.0 LANGUAGES C CXX RC) # as kModVersion in src/pvp.h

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
function(add_version_info target file description type)
  set(FILE_NAME "${file}")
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

# The mod: PegglePvP.dll, in the folder "duel" of the build, with its launcher and the practice opponent.
set(DUEL_PARTS src/duel_match.cpp src/duel_wire.cpp src/duel_ui.cpp)
# Chaos Mode. Each effect has a file of its own.
set(CHAOS src/chaos/rules.cpp src/chaos/robin_hood.cpp
    src/chaos/bumper_cars.cpp src/chaos/bodyguard.cpp src/chaos/bucket_brigade.cpp src/chaos/runaway_peg.cpp
    src/chaos/musical_pegs.cpp src/chaos/encore.cpp src/chaos/twin_cannons.cpp src/chaos/power_shuffle.cpp src/chaos/hot_potato.cpp
    src/chaos/chain_reaction.cpp src/chaos/popcorn.cpp
    src/chaos/windy_day.cpp src/chaos/magnet_bucket.cpp
    src/chaos/rubber_room.cpp src/chaos/butterfingers.cpp src/chaos/peg_parade.cpp src/chaos/second_launch.cpp
    src/chaos/fever_rush.cpp src/chaos/tug_of_war.cpp src/chaos/fever_floor.cpp src/chaos/lights_out.cpp
    src/chaos/mystery_pegs.cpp
    src/chaos/chaos.h src/chaos/engine.h src/chaos/rules.h src/chaos/wheel.h)
set(DUEL_GAME src/duel_game.cpp ${CHAOS})
set(BOT src/bot.cpp src/bot.h src/pool/pool_player.h)
add_library(PeggleDuel SHARED
  src/duel_main.cpp ${BOT} ${DUEL_GAME} ${DUEL_PARTS} src/duel_trace.cpp src/smooth.cpp src/bigsurface.cpp src/bigpictures.cpp src/widescreen.cpp src/options.cpp src/borderless.cpp src/loading.cpp src/game.cpp src/net.cpp src/lobby.cpp src/protocol.cpp
  src/pool/pool_screen.cpp src/pool/pool_art.cpp src/pool/pool_play.cpp src/pool/pool_online.cpp src/pool/pool_trace.cpp
  src/chaos/wheel.cpp
  src/duel_pool.h src/pool/pool_online.h src/pool/pool_trace.h
  src/duel.h src/duel_board.h src/duel_game.h src/duel_hooks.h src/duel_solo.h src/loading.h src/duel_trace.h src/meter.h src/smooth.h src/turn_signal.h src/bigsurface.h src/bigpictures.h src/widescreen.h src/options.h src/borderless.h src/pvp.h src/socket.h src/lobby.h)
target_link_libraries(PeggleDuel PRIVATE minhook ws2_32 user32 gdi32 winmm)
add_executable(PeggleDuelLauncher launcher/launcher.cpp launcher/launcher.manifest)
target_link_options(PeggleDuelLauncher PRIVATE /MANIFESTUAC:NO) # it is in launcher.manifest
# Practice opponent for Duel. It has no board, so it joins and the host's game plays its shots.
add_executable(PeggleDuelBot tests/duel_bot.cpp ${BOT} src/duel_wire.cpp src/net.cpp src/lobby.cpp src/protocol.cpp
  src/pool/pool_online.cpp src/pool/pool_play.cpp)
target_link_libraries(PeggleDuelBot PRIVATE ws2_32 user32)
target_link_libraries(PeggleDuelLauncher PRIVATE user32 shell32 advapi32)
add_version_info(PeggleDuel PegglePvP.dll "Multiplayer mod for Peggle Deluxe" VFT_DLL)
add_version_info(PeggleDuelLauncher PeggleLauncher.exe "Starts Peggle Deluxe and loads the multiplayer mod into it" VFT_APP)
add_version_info(PeggleDuelBot PeggleBot.exe "Practice opponent for the Peggle multiplayer mod" VFT_APP)
set_target_properties(PeggleDuel PROPERTIES OUTPUT_NAME PegglePvP)
set_target_properties(PeggleDuelLauncher PROPERTIES OUTPUT_NAME PeggleLauncher)
set_target_properties(PeggleDuelBot PROPERTIES OUTPUT_NAME PeggleBot)
set_target_properties(PeggleDuel PeggleDuelLauncher PeggleDuelBot PROPERTIES
  RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/duel" ARCHIVE_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/duel")

# Compares two recordings of a shot; see src/duel_trace.h.
add_executable(duel_trace_diff tools/duel_trace_diff.cpp)
add_executable(pool_trace_diff tools/pool_trace_diff.cpp) # the same for online pool, see src/pool/pool_trace.h


enable_testing()
function(pvp_test name)
  add_executable(${name} tests/${name}.cpp ${ARGN})
  target_include_directories(${name} PRIVATE src)
  target_link_libraries(${name} PRIVATE ws2_32 user32 gdi32)
  add_test(NAME ${name} COMMAND ${name})
  set_tests_properties(${name} PROPERTIES TIMEOUT 240) # seconds, but the PC may be busy
endfunction()
pvp_test(test_net src/net.cpp src/lobby.cpp src/protocol.cpp)
pvp_test(test_joincode src/net.cpp src/lobby.cpp src/protocol.cpp)
pvp_test(test_lobby src/net.cpp src/lobby.cpp src/protocol.cpp) # more with the server: tests/lobby/test_mod.py
pvp_test(test_port_alone src/protocol.cpp src/lobby.cpp) # includes src/net.cpp itself
pvp_test(test_guest_queue src/protocol.cpp src/lobby.cpp) # local queues only. Never starts a connection
pvp_test(test_meter)

# Duel, and the mod around it
function(duel_test name)
  pvp_test(${name} ${ARGN})
endfunction()
duel_test(test_duel_match src/duel_match.cpp src/duel_wire.cpp src/net.cpp src/lobby.cpp src/protocol.cpp)
# The same simulated matches without the socket test or the network implementation.
add_executable(test_duel_match_offline tests/test_duel_match.cpp src/duel_match.cpp src/duel_wire.cpp src/protocol.cpp)
target_compile_definitions(test_duel_match_offline PRIVATE PVP_MATCH_OFFLINE)
add_test(NAME test_duel_match_offline COMMAND test_duel_match_offline)
set_tests_properties(test_duel_match_offline PROPERTIES TIMEOUT 240)
duel_test(test_duel_sim src/duel_match.cpp src/duel_wire.cpp src/protocol.cpp)
# Rapid deterministic regression pass, one thread. Keep the 15,000-seed soak intact.
add_custom_target(test_duel_sim_quick)
add_dependencies(test_duel_sim_quick test_duel_sim)
add_test(NAME test_duel_sim_quick COMMAND test_duel_sim --threads 1 --count 128)
set_tests_properties(test_duel_sim_quick PROPERTIES TIMEOUT 120)
duel_test(test_duel_bot ${BOT} src/duel_match.cpp src/duel_wire.cpp src/net.cpp src/lobby.cpp src/protocol.cpp src/pool/pool_online.cpp src/pool/pool_play.cpp) # includes tests/duel_bot.cpp itself
set_tests_properties(test_duel_bot PROPERTIES TIMEOUT 120)   # plays by the clock
# What a stranger can send: random and damaged messages at every decoder and at whole sessions, 127.0.0.1 only.
# test_fuzz [seed] [part] [percent] [saved boards...]
duel_test(test_fuzz src/duel_match.cpp src/duel_wire.cpp src/net.cpp src/lobby.cpp src/protocol.cpp src/pool/pool_online.cpp src/pool/pool_play.cpp src/pool/pool_trace.cpp)
target_link_libraries(test_fuzz PRIVATE psapi)
set_tests_properties(test_fuzz PROPERTIES TIMEOUT 240)
duel_test(test_duel_ui src/net.cpp src/lobby.cpp src/protocol.cpp) # includes src/duel_ui.cpp itself
set_tests_properties(test_duel_sim PROPERTIES TIMEOUT 1500) # minutes, if it may use only one core
duel_test(test_duel_glue ${BOT} src/duel_wire.cpp src/loading.cpp src/lobby.cpp src/pool/pool_play.cpp src/pool/pool_online.cpp src/pool/pool_trace.cpp) # includes src/duel_main.cpp itself
pvp_test(test_pool_screen src/pool/pool_play.cpp src/pool/pool_online.cpp) # includes src/pool/pool_screen.cpp itself
pvp_test(test_crash_log)
pvp_test(test_launcher) # includes launcher/launcher.cpp itself; never looks for Peggle
target_link_libraries(test_launcher PRIVATE shell32 advapi32)

# 8-ball pool, without Peggle and without a window
function(pool_test name)
  pvp_test(${name} src/pool/pool_play.cpp src/pool/pool_play.h src/pool/pool_rules.h src/pool/pool_sim.h tests/pool_test.h src/pool/pool_player.h ${ARGN})
endfunction()
pool_test(test_pool_rules)
pool_test(test_pool_aim)
pool_test(test_pool_play)
pool_test(test_pool_games)
pool_test(test_pool_skill) # an argument: how many games
pool_test(test_pool_sim)
pool_test(test_pool_online src/pool/pool_online.cpp src/pool/pool_online.h src/pool/pool_trace.cpp) # an argument: how many games
# Two PCs whose processors are set differently: precision, rounding, the C library with and without SSE2. An argument: rounds
pool_test(test_pool_twopcs src/pool/pool_online.cpp src/pool/pool_online.h)
set_tests_properties(test_pool_twopcs PROPERTIES TIMEOUT 300)
# The same bits from every compiler setting. The options are for Release; Debug is one more setting by itself.
function(pool_same name)
  add_executable(${name} tests/test_pool_same.cpp)
  target_compile_options(${name} PRIVATE "$<$<CONFIG:Release>:${ARGN}>")
  add_test(NAME ${name} COMMAND ${name})
  set_tests_properties(${name} PROPERTIES TIMEOUT 60)
endfunction()
pool_same(test_pool_same)
pool_same(test_pool_same_od /Od)
pool_same(test_pool_same_x87 /arch:IA32 /fp:fast)
pool_same(test_pool_same_o1 /O1 /fp:strict)

# Two whole mods against each other, from the menu to the rematch, with a simulated Duel instead
# of Peggle. Each side is a DLL as in the game; the test loads two copies.
add_library(duel_side MODULE tests/duel_side.cpp ${BOT} src/loading.cpp ${DUEL_PARTS} src/net.cpp src/lobby.cpp src/protocol.cpp
  src/pool/pool_play.cpp src/pool/pool_online.cpp src/pool/pool_trace.cpp)
target_link_libraries(duel_side PRIVATE ws2_32 user32 gdi32)
add_executable(test_duel_online tests/test_duel_online.cpp src/net.cpp src/lobby.cpp src/protocol.cpp)
target_include_directories(test_duel_online PRIVATE src)
target_link_libraries(test_duel_online PRIVATE ws2_32 user32)
add_dependencies(test_duel_online duel_side)
add_test(NAME test_duel_online COMMAND test_duel_online $<TARGET_FILE:duel_side>)
set_tests_properties(test_duel_online PROPERTIES TIMEOUT 300)
add_executable(test_duel_practice tests/test_duel_practice.cpp) # one such mod, which plays the bot
target_link_libraries(test_duel_practice PRIVATE ws2_32 user32 iphlpapi)
add_dependencies(test_duel_practice duel_side)
add_test(NAME test_duel_practice COMMAND test_duel_practice $<TARGET_FILE:duel_side>)
set_tests_properties(test_duel_practice PROPERTIES TIMEOUT 120)

# Same bot journey, with a simulated menu clock, a private settings folder and
# no network implementation. The full integration test above remains separate.
add_library(duel_side_offline MODULE tests/duel_side.cpp tests/duel_offline_ui.cpp
  ${BOT} src/duel_match.cpp src/duel_wire.cpp src/protocol.cpp
  src/pool/pool_play.cpp src/pool/pool_online.cpp src/pool/pool_trace.cpp)
set_target_properties(duel_side_offline PROPERTIES LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/practice")
target_compile_definitions(duel_side_offline PRIVATE PVP_PRACTICE_OFFLINE)
target_link_libraries(duel_side_offline PRIVATE user32 gdi32)
add_executable(test_duel_practice_offline tests/test_duel_practice.cpp)
target_compile_definitions(test_duel_practice_offline PRIVATE PVP_PRACTICE_OFFLINE)
add_dependencies(test_duel_practice_offline duel_side_offline)
add_test(NAME test_duel_practice_offline COMMAND test_duel_practice_offline $<TARGET_FILE:duel_side_offline>)
set_tests_properties(test_duel_practice_offline PROPERTIES TIMEOUT 120)

# These run the game's own code from a copy of its memory (see tests/test_game.cpp). It belongs to
# Peggle, so it is not part of the project; without it they check little or nothing.
set(PEGGLE_IMAGE "" CACHE FILEPATH "Memory of popcapgame1.exe 1.01: 0x2F1000 bytes from 0x400000")
function(image_test name) # each includes the source file that it tests
  add_executable(${name} tests/${name}.cpp)
  target_link_libraries(${name} PRIVATE minhook user32 winmm)
  target_link_options(${name} PRIVATE /BASE:0x20000000 /DYNAMICBASE:NO /FIXED) # keeps 0x400000 free
  file(MAKE_DIRECTORY "${CMAKE_BINARY_DIR}/${name}.files")
  add_test(NAME ${name} COMMAND ${name} ${PEGGLE_IMAGE} WORKING_DIRECTORY "${CMAKE_BINARY_DIR}/${name}.files")
  set_tests_properties(${name} PROPERTIES TIMEOUT 240) # seconds, but the PC may be busy
endfunction()
image_test(test_game)
image_test(test_duel_trace)
image_test(test_duel_computer) # the same made-up game, and Peggle's own computer player
image_test(test_pool_art)
image_test(test_smooth) # uses the made-up board of test_duel_trace
image_test(test_loading)
image_test(test_bigsurface) # draws with the graphics card, but only on surfaces off the screen; uses the made-up board too
set_tests_properties(test_bigsurface PROPERTIES TIMEOUT 180)
image_test(test_options) # the same way of drawing
image_test(test_widescreen) # and this one, with the pool table too
target_sources(test_widescreen PRIVATE src/pool/pool_play.cpp src/pool/pool_online.cpp src/pool/pool_trace.cpp)
set_tests_properties(test_widescreen PROPERTIES TIMEOUT 180)
image_test(test_borderless) # its windows are never shown
target_link_libraries(test_borderless PRIVATE gdi32)
image_test(test_duel_game)
foreach(with_duel test_duel_game test_duel_computer)
  target_sources(${with_duel} PRIVATE ${CHAOS} tests/no_wheel.cpp src/pool/pool_art.cpp)
endforeach()

# Whole Duels with the game's own rules, for the effects of Chaos Mode. Only by hand, with the copy of the memory above.
set(CHAOS_RULES ${CHAOS}) # without the wheel: it goes by the clock, and nothing depends on it
list(REMOVE_ITEM CHAOS_RULES src/chaos/wheel.cpp src/chaos/rules.cpp) # chaos_written.cpp includes rules.cpp
add_executable(test_chaos_lab EXCLUDE_FROM_ALL tests/test_chaos_lab.cpp tests/chaos_bench.h
  tests/chaos_pictures.cpp tests/chaos_written.cpp src/pool/pool_art.cpp ${CHAOS_RULES})
target_link_libraries(test_chaos_lab PRIVATE minhook user32 winmm)
target_link_options(test_chaos_lab PRIVATE /BASE:0x20000000 /DYNAMICBASE:NO /FIXED)
# Run the gameplay and local save/restore checks without the damaged-board sweep.
if(PEGGLE_IMAGE)
  add_custom_target(test_duel_gameplay)
  add_dependencies(test_duel_gameplay test_duel_game)
  add_test(NAME test_duel_gameplay COMMAND test_duel_game "${PEGGLE_IMAGE}" --play-only
    WORKING_DIRECTORY "${CMAKE_BINARY_DIR}/test_duel_game.files")
  set_tests_properties(test_duel_gameplay PROPERTIES TIMEOUT 120)
endif()
