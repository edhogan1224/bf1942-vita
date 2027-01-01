cmake_minimum_required(VERSION 3.20)
project(BF1942Vita C CXX)
include("${VITASDK}/share/vita.cmake" REQUIRED)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(ROOT ${CMAKE_CURRENT_SOURCE_DIR}/..)
add_compile_options(-mtune=cortex-a9 -mfpu=neon)
# newlib hides alloca in its own header and has memalign but not posix_memalign
add_compile_options($<$<COMPILE_LANGUAGE:CXX>:-include${CMAKE_CURRENT_SOURCE_DIR}/shim/vita_compat.h>)
include_directories(${ROOT}/sdk-overlay/include ${CMAKE_CURRENT_SOURCE_DIR}/shim)
link_directories(${ROOT}/sdk-overlay/lib)
foreach(o OVERRIDE_CXX_FLAGS INTERPROCEDURAL_OPTIMIZATION ENABLE_ALL_WARNINGS ENABLE_INSTALL ENABLE_OBJECT_STREAM
        DEBUG_RENDERER_IN_DEBUG_AND_RELEASE PROFILER_IN_DEBUG_AND_RELEASE JPH_USE_DX12 JPH_USE_VK JPH_USE_MTL JPH_USE_CPU_COMPUTE)
  set(${o} OFF CACHE BOOL "" FORCE)
endforeach()
add_subdirectory(${ROOT}/external/JoltPhysics/Build jolt SYSTEM)
target_compile_options(Jolt PRIVATE -w)
set(E ${ROOT}/upstream/engine)
add_library(obf STATIC ${E}/rfa.cpp ${E}/vfs.cpp ${E}/dds.cpp ${E}/terrain.cpp ${E}/con_script.cpp ${E}/sm.cpp ${E}/scene.cpp
  ${E}/tm.cpp ${E}/anim.cpp ${E}/anim_states.cpp ${E}/physics.cpp ${E}/damage.cpp ${E}/conquest.cpp ${E}/game.cpp ${E}/controls.cpp ${E}/sai.cpp
  ${E}/nav.cpp ${E}/ship_nav.cpp ${E}/water.cpp ${E}/audio.cpp ${E}/sound.cpp ${E}/hud.cpp ${E}/effects.cpp ${E}/menu.cpp ${E}/campaign.cpp ${E}/front.cpp ${E}/ingame.cpp ${E}/briefing.cpp
  ${E}/big_menu.cpp ${E}/big_front.cpp ${E}/big_battle.cpp ${E}/net.cpp ${E}/net_events.cpp ${E}/net_ghosts.cpp ${E}/net_session.cpp ${E}/net_game.cpp)
target_include_directories(obf PUBLIC ${E})
target_link_libraries(obf PUBLIC Jolt)
# The renderer: vita/engine replaces upstream's render.cpp (texture arrays and GLSL 330 do not exist in vitaGL)
add_library(obf_render STATIC engine/render_vita.cpp engine/printf_vita.cpp)
# data far from the code: vita-elf-create puts its import tables between the two and fails when the gap happens to be small
target_link_options(obf_render INTERFACE -Wl,--wrap=printf -Wl,--section-start=.init_array=0x81800000)
target_include_directories(obf_render PUBLIC engine)
target_compile_options(obf_render PRIVATE -O2 -Wall -Wextra)
target_link_libraries(obf_render PUBLIC SceKernelThreadMgr_stub)
target_link_libraries(obf_render PUBLIC obf)

# Hardware probe: generated battlefield, real physics, no game data
set(VITA_MKSFOEX_FLAGS "${VITA_MKSFOEX_FLAGS} -d ATTRIBUTE2=12")
add_executable(bf_probe probe/main.cpp)
target_compile_options(bf_probe PRIVATE -O2 -fno-rtti)
target_link_libraries(bf_probe PRIVATE Jolt vitaGL vitashark SceShaccCgExt mathneon taihen_stub SceShaccCg_stub SceLibKernel_stub
  SceKernelThreadMgr_stub SceAppMgr_stub SceAppUtil_stub SceCommonDialog_stub SceGxm_stub SceDisplay_stub SceSysmodule_stub
  SceKernelDmacMgr_stub SceCtrl_stub ScePower_stub pthread z m)
vita_create_self(probe.self bf_probe UNSAFE)
vita_create_vpk(bf_probe.vpk BFVP00001 probe.self VERSION 01.00 NAME "BF1942 Vita probe")

# Engine test: the renderer on a made-up level, then upstream's unit tests, on the console. No game data.
add_executable(bf_engine enginetest/main.cpp ${E}/test_engine.cpp)
target_compile_options(bf_engine PRIVATE -O2)
set_source_files_properties(${E}/test_engine.cpp PROPERTIES COMPILE_OPTIONS "-UNDEBUG;-Dmain=engine_tests;-include;${CMAKE_CURRENT_SOURCE_DIR}/enginetest/fs_fix.h")
target_link_libraries(bf_engine PRIVATE obf_render obf Jolt vitaGL vitashark SceShaccCgExt mathneon taihen_stub SceShaccCg_stub SceLibKernel_stub
  SceKernelThreadMgr_stub SceAppMgr_stub SceAppUtil_stub SceCommonDialog_stub SceGxm_stub SceDisplay_stub SceSysmodule_stub
  SceKernelDmacMgr_stub SceCtrl_stub ScePower_stub pthread z m)
vita_create_self(engine.self bf_engine UNSAFE)
vita_create_vpk(bf_engine.vpk BFVE00001 engine.self VERSION 01.00 NAME "BF1942 Vita engine test")

# The game (bf_play, title BFVG00001): the whole engine with Vita controls and sound. No game data in the program;
# the bubble's pictures alone are made from the owner's files (below).
add_executable(bf_play game/main.cpp game/menus.cpp game/jobs.cpp)
# Test builds only: the game joins the server named in ux0:data/bf1942/join.txt. Off in a release.
option(BF_JOIN_FILE "read ux0:data/bf1942/join.txt and join that server (test builds)" OFF)
if(BF_JOIN_FILE)
  target_compile_definitions(bf_play PRIVATE BF_JOIN_FILE)
endif()
# Test builds only: another data folder than ux0:data/bf1942 (a fresh card tried without moving the owner's files).
set(BF_TEST_DATA "" CACHE STRING "data folder of a test build, e.g. ux0:data/bf1942t")
if(BF_TEST_DATA)
  target_compile_definitions(bf_play PRIVATE BF_TEST_DATA="${BF_TEST_DATA}")
endif()
set_source_files_properties(game/jobs.cpp PROPERTIES COMPILE_OPTIONS -fno-rtti)
target_compile_options(bf_play PRIVATE -O2 -Wall -Wextra)
target_link_libraries(bf_play PRIVATE obf_render obf Jolt vitaGL vitashark SceShaccCgExt mathneon taihen_stub SceShaccCg_stub SceLibKernel_stub
  SceKernelThreadMgr_stub SceAppMgr_stub SceAppUtil_stub SceCommonDialog_stub SceGxm_stub SceDisplay_stub SceSysmodule_stub
  SceKernelDmacMgr_stub SceCtrl_stub SceTouch_stub SceAudio_stub ScePower_stub SceNet_stub SceNetCtl_stub z m)  # pthread: -pthread (from Jolt) links all of it; named here as well, its parts that main.cpp asks for came in twice
vita_create_self(play.self bf_play UNSAFE)
# The bubble's pictures are the game's own art, made from the owner's files by tools/bubble_art.py into out/bubble
# (not in the repository). Without them the package is built with the SDK's plain bubble.
# The licences travel inside the package: it may be passed on without the files beside it.
set(LICENCES FILE ${CMAKE_SOURCE_DIR}/../LICENSE licenses/LICENSE.txt FILE ${CMAKE_SOURCE_DIR}/../SOURCE-OFFER.md licenses/SOURCE-OFFER.md)
file(GLOB LICENCE_TEXTS CONFIGURE_DEPENDS ${CMAKE_SOURCE_DIR}/../release/licenses/*.txt)
foreach(T ${LICENCE_TEXTS})
  get_filename_component(N ${T} NAME)
  list(APPEND LICENCES FILE ${T} licenses/${N})
endforeach()
set(BUBBLE ${CMAKE_SOURCE_DIR}/../out/bubble)
if(EXISTS ${BUBBLE}/icon0.png AND EXISTS ${BUBBLE}/bg0.png AND EXISTS ${BUBBLE}/startup.png AND EXISTS ${BUBBLE}/pic0.png)
  vita_create_vpk(bf_play.vpk BFVG00001 play.self VERSION 01.00 NAME "Battlefield 1942"
    FILE ${BUBBLE}/icon0.png sce_sys/icon0.png
    FILE ${BUBBLE}/pic0.png sce_sys/pic0.png
    FILE ${BUBBLE}/bg0.png sce_sys/livearea/contents/bg0.png
    FILE ${BUBBLE}/startup.png sce_sys/livearea/contents/startup.png
    FILE ${CMAKE_SOURCE_DIR}/game/livearea/template.xml sce_sys/livearea/contents/template.xml
    ${LICENCES})
else()
  vita_create_vpk(bf_play.vpk BFVG00001 play.self VERSION 01.00 NAME "Battlefield 1942" ${LICENCES})
endif()
