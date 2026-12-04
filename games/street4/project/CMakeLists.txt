# ReXGlue port (SDK 0.12): the executable (app, settings) and the game module, a DLL with the D3D hooks.

cmake_minimum_required(VERSION 3.25)
project(game LANGUAGES CXX)
# Native layers shared by the ports (../../../shared).
set(PORTS_SHARED "${CMAKE_CURRENT_SOURCE_DIR}/../../../shared" CACHE PATH
    "Native layers shared by the ports (tools/build_local.py passes it when it builds a copy of project/)")
# This game's own sources first (port_game.h and the headers the shared files include).
include_directories(${CMAKE_CURRENT_SOURCE_DIR}/src ${CMAKE_CURRENT_SOURCE_DIR}/src/native ${PORTS_SHARED}/src ${PORTS_SHARED}/src/native ${PORTS_SHARED}/src/platform)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# port_input (third_party/port_input): the sound output the player chose in the launcher. Compiled as C++:
# these projects enable no C compiler.
set(PORT_INPUT_DIR "${PORTS_SHARED}/../third_party/port_input")
include_directories(${PORT_INPUT_DIR})
set_source_files_properties(${PORT_INPUT_DIR}/port_input.c PROPERTIES LANGUAGE CXX)

find_package(rexglue 0.12 REQUIRED)
rexglue_project(port OUTPUT_DIR generated/default)

# Launcher: native graphics system (no GPU plugin) and PC options.
set(PORT_SOURCES
    src/main.cpp
    ${PORTS_SHARED}/src/pc_settings.cpp
    ${PORTS_SHARED}/src/io_compat.cpp
    src/pc_theme.cpp
    ${PORTS_SHARED}/src/pc_font.cpp
)

if(WIN32)
    add_executable(game WIN32 ${PORT_SOURCES})
else()
    add_executable(game ${PORT_SOURCES})
endif()
target_include_directories(game PRIVATE src)

# No GPU_PLUGINS: the Xenos emulation plugin is intentionally not staged.
rexglue_setup_target(game)

# Static libavcodec/libavutil (XMA) and libmspack (the menu font's LZX archive) from the SDK 0.10.1 package
# (tools/build_local.py, kit.json "ffmpeg_libs"); SDK 0.12 keeps its own FFmpeg inside rexkernel.
set(FFMPEG_LIB_DIR "" CACHE PATH "Folder with the static libavcodec, libavutil and libmspack")
if(WIN32)
    set(PORT_MSPACK_LIB "${FFMPEG_LIB_DIR}/mspack.lib")
else()
    set(PORT_MSPACK_LIB "${FFMPEG_LIB_DIR}/libmspack.a")
endif()
target_link_libraries(game PRIVATE "${PORT_MSPACK_LIB}")

# Hand-written native versions of game functions are not published: they live in the git-ignored
# src/native/local/game_natives.cpp, which replaces the published src/native/game_natives.cpp when it exists.
set(PORT_GAME_NATIVES src/native/game_natives.cpp)
if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/src/native/local/game_natives.cpp")
  set(PORT_GAME_NATIVES src/native/local/game_natives.cpp)
endif()

# Hooks on functions of the game module must be compiled into that module.
if(TARGET port_fifadllzf_xex)
    target_sources(port_fifadllzf_xex PRIVATE
        src/kernel_extra.cpp
        src/menu_hooks.cpp
        ${PORTS_SHARED}/src/native/d3d_hooks.cpp
        ${PORTS_SHARED}/src/native/renderer.cpp
        ${PORTS_SHARED}/src/native/shader_translator.cpp
        ${PORTS_SHARED}/src/native/texture_loader.cpp
        ${PORTS_SHARED}/src/native/native_audio.cpp
        ${PORT_INPUT_DIR}/port_input.c
        ${PORTS_SHARED}/src/native/game_log.cpp
        ${PORT_GAME_NATIVES}
        ${PORTS_SHARED}/src/pc_settings.cpp
        src/pc_theme.cpp
        ${PORTS_SHARED}/src/pc_font.cpp
    )
    target_include_directories(port_fifadllzf_xex PRIVATE src src/native)
    # XMA decoding: static libavcodec/libavutil from the SDK 0.10.1 package (tools/build_local.py, kit.json
    # "ffmpeg_libs"); headers from the matching commit in third_party/ffmpeg.
    target_include_directories(port_fifadllzf_xex PRIVATE ../third_party/ffmpeg)
    if(WIN32)
        target_link_libraries(port_fifadllzf_xex PRIVATE "${FFMPEG_LIB_DIR}/libavcodec.lib" "${FFMPEG_LIB_DIR}/libavutil.lib" bcrypt)
    else()
        target_link_libraries(port_fifadllzf_xex PRIVATE "${FFMPEG_LIB_DIR}/libavcodec.a" "${FFMPEG_LIB_DIR}/libavutil.a")
    endif()
    target_link_libraries(port_fifadllzf_xex PRIVATE "${PORT_MSPACK_LIB}" SDL3::SDL3-shared)
    if(WIN32)
        target_link_libraries(port_fifadllzf_xex PRIVATE d3d11 dxgi xaudio2 ole32 bcrypt)
    endif()
endif()


# Offline shader translator check (tool; never runs the game).
if(WIN32)
    add_executable(street4_shader_test tools/shader_test.cpp ${PORTS_SHARED}/src/native/shader_translator.cpp)
    target_include_directories(street4_shader_test PRIVATE src ${CMAKE_PREFIX_PATH}/include)
    target_compile_definitions(street4_shader_test PRIVATE NOMINMAX)
endif()

# Null indirect calls of the game module are skipped (shared/src/native/null_indirect_call.h), appended to
# its precompiled header after the generated one.
if(TARGET port_fifadllzf_xex)
    target_precompile_headers(port_fifadllzf_xex PRIVATE "${PORTS_SHARED}/src/native/null_indirect_call.h")
endif()

# Vulkan option of the settings menu: DXVK's d3d11.dll/dxgi.dll in vulkan\ next to the
# executable (pc_settings.cpp loads them by full path when "API grafica" is Vulkan).
set(DXVK_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../../third_party/dxvk-3.1.1" CACHE PATH
    "DXVK release for Windows (x64/d3d11.dll, x64/dxgi.dll, LICENSE)")
if(WIN32 AND EXISTS "${DXVK_DIR}/x64/d3d11.dll")
    add_custom_command(TARGET game POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E make_directory "$<TARGET_FILE_DIR:game>/vulkan"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different "${DXVK_DIR}/x64/d3d11.dll" "${DXVK_DIR}/x64/dxgi.dll"
                "$<TARGET_FILE_DIR:game>/vulkan/")
    if(EXISTS "${DXVK_DIR}/LICENSE")
        add_custom_command(TARGET game POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_if_different "${DXVK_DIR}/LICENSE"
                    "$<TARGET_FILE_DIR:game>/vulkan/LICENSE.dxvk.txt")
    endif()
endif()

# Native HLSL compiler for Linux (no Windows compiler DLL).
include(${PORTS_SHARED}/src/platform/native_shader_compiler.cmake)
if(TARGET native_shader_compiler)
    foreach(_native_target IN ITEMS game port_fifadllzf_xex)
        if(TARGET ${_native_target})
            target_link_libraries(${_native_target} PRIVATE native_shader_compiler)
        endif()
    endforeach()
endif()
