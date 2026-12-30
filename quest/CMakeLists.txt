cmake_minimum_required(VERSION 3.22)
project(TheFamiliaQuest C CXX)
get_filename_component(root "${CMAKE_CURRENT_SOURCE_DIR}/.." ABSOLUTE)
set(work "${root}/build/quest")
set(dep "${work}/deps")
set(gen "${work}/gen")
set(pc "${root}/third_party/pcrecomp")
set(CMAKE_POSITION_INDEPENDENT_CODE ON)
set(BUILD_TESTING OFF CACHE BOOL "")
set(SDL_STATIC OFF CACHE BOOL "")
set(SDL_TEST OFF CACHE BOOL "")
set(SDL_SHARED ON CACHE BOOL "")
set(CMAKE_DISABLE_FIND_PACKAGE_PkgConfig TRUE)
add_subdirectory(${dep}/SDL SDL EXCLUDE_FROM_ALL)
set(SDL2TTF_VENDORED ON CACHE BOOL "")
set(BUILD_SHARED_LIBS ON CACHE BOOL "" FORCE)
add_subdirectory(${dep}/ttf ttf EXCLUDE_FROM_ALL)
set(BUILD_SHARED_LIBS OFF CACHE BOOL "" FORCE)
add_subdirectory(${dep}/ogg ogg EXCLUDE_FROM_ALL)
set(OGG_INCLUDE_DIR ${dep}/ogg/include)
set(OGG_LIBRARY ogg)
include(FindPkgConfig)
add_subdirectory(${dep}/vorbis vorbis EXCLUDE_FROM_ALL)

include(ExternalProject)
get_filename_component(bin "${CMAKE_C_COMPILER}" DIRECTORY)
set(ff "${CMAKE_CURRENT_BINARY_DIR}/ffmpeg")
set(codecs avformat avcodec swscale swresample avutil)
foreach(lib IN LISTS codecs)
    list(APPEND movies "${ff}/lib/lib${lib}.so")
endforeach()
ExternalProject_Add(ffmpeg_android
    SOURCE_DIR "${dep}/ffmpeg" DOWNLOAD_COMMAND ""
    CONFIGURE_COMMAND <SOURCE_DIR>/configure --prefix=${ff}
        --enable-cross-compile --target-os=android --arch=aarch64
        --cc=${bin}/aarch64-linux-android33-clang
        --ar=${CMAKE_AR} --ranlib=${CMAKE_RANLIB} --nm=${CMAKE_NM} --strip=${CMAKE_STRIP}
        --enable-shared --disable-static --enable-pic --disable-everything
        --disable-autodetect --disable-network --disable-programs --disable-doc --disable-debug
        --disable-avdevice --disable-avfilter --disable-postproc
        --enable-demuxer=avi,bink --enable-protocol=file
        --enable-decoder=indeo5,adpcm_ms,bink,binkaudio_rdft,binkaudio_dct
        --extra-ldflags=-Wl,-z,max-page-size=16384
    BUILD_COMMAND make -j3 INSTALL_COMMAND make install BUILD_BYPRODUCTS ${movies})
add_custom_target(deps DEPENDS SDL2 SDL2_ttf vorbisfile ffmpeg_android)

set(loader ${dep}/loader/prefab/modules)
set(openxr ${loader}/openxr_loader/libs/android.arm64-v8a/libopenxr_loader.so)
if(NOT EXISTS "${gen}/dispatch.c" OR NOT EXISTS "${gen}/game/module.json")
    message(STATUS "No translated game found. Run tools/translate.py with --out build/quest/gen before building main.")
    return()
endif()
file(GLOB generated CONFIGURE_DEPENDS "${gen}/*/f_*.c")
add_library(guest OBJECT ${generated} ${gen}/dispatch.c ${gen}/probes.c)
target_compile_definitions(guest PRIVATE RECOMP_LOCAL_REGS RECOMP_NONVOLATILE_MEM)
target_compile_options(guest PRIVATE -O1 -g0 -w)
file(GLOB hle CONFIGURE_DEPENDS "${pc}/win32hle/*.c")
list(FILTER hle EXCLUDE REGEX "_selftest.c$")
file(GLOB runtime CONFIGURE_DEPENDS "${root}/runtime/*.c")
add_library(main SHARED ${runtime} ${hle} native/quest.c native/wheel.c native/display.c native/armory.c native/glass.c
    native/body.c native/body_mesh.c native/costume.c native/costume_quest.c native/grip.c native/haptics.c)
foreach(t main guest)
    target_compile_definitions(${t} PRIVATE RECOMP_MEM_BASE=0x1000000000ull)
    target_include_directories(${t} PRIVATE ${pc}/recomp32 ${pc}/win32hle ${root}/runtime)
    target_compile_options(${t} PRIVATE -fno-strict-aliasing -fwrapv -ffp-contract=off -fvisibility=hidden)
endforeach()
add_dependencies(main ffmpeg_android)
configure_file(${dep}/ttf/SDL_ttf.h ${CMAKE_CURRENT_BINARY_DIR}/include/SDL2/SDL_ttf.h COPYONLY)
target_include_directories(main PRIVATE native ${ff}/include ${loader}/headers/include
    ${CMAKE_CURRENT_BINARY_DIR}/include ${CMAKE_CURRENT_BINARY_DIR}/SDL/include)
target_compile_definitions(main PRIVATE FAMILIA_QUEST)
target_link_options(main PRIVATE -Wl,--wrap=recomp_ls3df_10062030 -Wl,--wrap=recomp_ls3df_10072100
    -Wl,--wrap=recomp_ls3df_10009890
    -Wl,--wrap=recomp_game_005E0AD0 -Wl,--wrap=recomp_game_005E0D40
    -Wl,--wrap=recomp_game_005EAD50
    -Wl,--wrap=recomp_game_00603880
    -Wl,--wrap=recomp_game_005ED190 -Wl,--wrap=recomp_game_005ED400
    -Wl,--wrap=recomp_game_0057A710
    -Wl,--wrap=recomp_game_004F0620 -Wl,--wrap=recomp_game_005937B0
    -Wl,--wrap=recomp_game_005762A0 -Wl,--wrap=recomp_game_00586190
    -Wl,--wrap=recomp_game_0040F1B0
    -Wl,--wrap=recomp_game_00444D20
    -Wl,--wrap=recomp_game_00412140
    -Wl,--wrap=recomp_game_00508150
    -Wl,--wrap=recomp_game_00432D70
    -Wl,--wrap=recomp_game_005D5910 -Wl,--wrap=recomp_game_005D5920
    -Wl,--wrap=recomp_game_0044A0D0
    -Wl,--wrap=recomp_game_005A84A0 -Wl,--wrap=recomp_game_005FB060)
target_link_libraries(main PRIVATE guest SDL2 SDL2_ttf vorbisfile ${movies} ${openxr} android log GLESv3 EGL dl m)
set(jni "${work}/jni/arm64-v8a")
install(TARGETS main SDL2 SDL2_ttf LIBRARY DESTINATION "${jni}" COMPONENT apk)
install(FILES ${movies} ${openxr} DESTINATION "${jni}" COMPONENT apk)
install(FILES ${root}/packaging/shaders.seed ${gen}/modules.json DESTINATION "${work}/assets" COMPONENT apk)
set(licenses "${work}/assets/licenses")
install(FILES ${root}/LICENSE ${root}/THIRD_PARTY.md DESTINATION "${licenses}" COMPONENT apk)
function(notice file name)
    install(FILES "${file}" DESTINATION "${licenses}" RENAME "${name}.txt" COMPONENT apk)
endfunction()
notice(${pc}/LICENSE PCRecomp)
notice(${dep}/loader/META-INF/LICENSE OpenXR)
notice(${dep}/SDL/LICENSE.txt SDL2)
notice(${dep}/ttf/LICENSE.txt SDL2_ttf)
notice(${dep}/ttf/external/freetype/docs/FTL.TXT FreeType)
notice(${dep}/ffmpeg/COPYING.LGPLv2.1 FFmpeg)
notice(${dep}/ogg/COPYING Ogg)
notice(${dep}/vorbis/COPYING Vorbis)
