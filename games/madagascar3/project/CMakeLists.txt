# game - ReXGlue Recompiled Project
#
# SDK boilerplate lives in generated/rexglue.cmake.

cmake_minimum_required(VERSION 3.25)
project(game LANGUAGES CXX)
# Native layers shared by the ports (../../../shared).
set(PORTS_SHARED "${CMAKE_CURRENT_SOURCE_DIR}/../../../shared" CACHE PATH
    "Native layers shared by the ports (tools/build_local.py passes it when it builds a copy of project/)")
# This game's own sources first (port_game.h and the headers the shared files include).
include_directories(${CMAKE_CURRENT_SOURCE_DIR}/src ${PORTS_SHARED}/src ${PORTS_SHARED}/src/native_audio ${PORTS_SHARED}/src/native_gpu ${PORTS_SHARED}/src/platform)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# port_input (third_party/port_input): the sound output the player chose in the launcher. Compiled as C++:
# these projects enable no C compiler.
set(PORT_INPUT_DIR "${PORTS_SHARED}/../third_party/port_input")
include_directories(${PORT_INPUT_DIR})
set_source_files_properties(${PORT_INPUT_DIR}/port_input.c PROPERTIES LANGUAGE CXX)

find_package(rexglue 0.12 REQUIRED)
rexglue_project(port OUTPUT_DIR generated/default)

# Sources
set(MADAGASCAR3_SOURCES
    src/main.cpp
    ${PORTS_SHARED}/src/native_gpu/gpu_hooks.cpp
    ${PORTS_SHARED}/src/native_audio/audio_exports.cpp
    ${PORTS_SHARED}/src/native_audio/audio_system.cpp
    ${PORT_INPUT_DIR}/port_input.c
    ${PORTS_SHARED}/src/native_audio/xma_engine.cpp
    ${PORTS_SHARED}/src/native_audio/xma_commands.cpp
    ${PORTS_SHARED}/src/pc_settings.cpp
    ${PORTS_SHARED}/src/io_compat.cpp
    src/pc_theme.cpp
    ${PORTS_SHARED}/src/pc_font.cpp
)

if(WIN32)
    add_executable(game WIN32 ${MADAGASCAR3_SOURCES})
else()
    add_executable(game ${MADAGASCAR3_SOURCES})
endif()

rexglue_setup_target(game)
# PDB with public symbols (sub_XXXXXXXX names) for crash stacks; no debug info in objects.
if(WIN32)
    target_link_options(game PRIVATE -Xlinker /DEBUG)
endif()

# Host decoder/output; do not instantiate the SDK APU through the app factory.
# libavcodec/libavutil for the XMA decoder: static libraries from the SDK 0.10.1 package (tools/build_local.py,
# kit.json "ffmpeg_libs"); SDK 0.12 keeps its own FFmpeg inside rexkernel.
set(FFMPEG_LIB_DIR "" CACHE PATH "Folder with the static libavcodec and libavutil")
if(WIN32)
    target_link_libraries(game PRIVATE "${FFMPEG_LIB_DIR}/libavcodec.lib" "${FFMPEG_LIB_DIR}/libavutil.lib" "${FFMPEG_LIB_DIR}/mspack.lib" bcrypt)
else()
    target_link_libraries(game PRIVATE "${FFMPEG_LIB_DIR}/libavcodec.a" "${FFMPEG_LIB_DIR}/libavutil.a" "${FFMPEG_LIB_DIR}/libmspack.a")
endif()
# The native audio output opens its own SDL3 stream (the SDK's SDL3, staged next to the executable).
target_link_libraries(game PRIVATE SDL3::SDL3-shared)
# Public headers of the SDK's FFmpeg build (LGPL 2.1): tools/build_local.py puts them in third_party/ffmpeg;
# the author's workspace shares the Battlefield 2 copy.
if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/third_party/ffmpeg/include/libavcodec/avcodec.h")
    target_include_directories(game PRIVATE third_party/ffmpeg/include)
else()
    target_include_directories(game PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}/../../battlefield2/project/third_party/ffmpeg/include")
endif()

# Offline native shader generation is independent of the Xenos GPU plugin.
# Draw/resource hooks remain to be recovered before replacing that plugin.
add_library(madagascar3_native_shaders STATIC ${PORTS_SHARED}/src/native_gpu/xenos_hlsl.cpp)
target_include_directories(madagascar3_native_shaders PUBLIC src/native_gpu)
add_library(madagascar3_native_gpu STATIC
    ${PORTS_SHARED}/src/native_gpu/renderer.cpp
    ${PORTS_SHARED}/src/native_gpu/textures.cpp)
target_include_directories(madagascar3_native_gpu PRIVATE src/native_gpu)
target_link_libraries(madagascar3_native_gpu PUBLIC madagascar3_native_shaders
    rex::sdk)
if(WIN32)
    target_link_libraries(madagascar3_native_gpu PUBLIC d3d11 dxgi d3dcompiler winmm)
endif()
target_link_libraries(game PRIVATE madagascar3_native_gpu)
if(WIN32)
    add_executable(madagascar3_shaderc ${PORTS_SHARED}/src/native_gpu/shaderc.cpp)
    target_link_libraries(madagascar3_shaderc PRIVATE madagascar3_native_shaders d3dcompiler)
endif()

# The settings menu's face: PT Sans (ParaType Free Font License / OFL), as the game uses.
add_custom_command(TARGET game POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E make_directory "$<TARGET_FILE_DIR:game>/fonts"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different "${CMAKE_CURRENT_SOURCE_DIR}/fonts/PT_Sans-Web-Bold.ttf"
            "${CMAKE_CURRENT_SOURCE_DIR}/fonts/PT_Sans-Web-Regular.ttf" "${CMAKE_CURRENT_SOURCE_DIR}/fonts/OFL.txt"
            "$<TARGET_FILE_DIR:game>/fonts/")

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
    foreach(_native_target IN ITEMS game madagascar3_native_gpu)
        if(TARGET ${_native_target})
            target_link_libraries(${_native_target} PRIVATE native_shader_compiler)
        endif()
    endforeach()
endif()
