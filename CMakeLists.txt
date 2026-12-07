# nbajam_ofe - ReXGlue Recompiled Project
#
# SDK boilerplate lives in generated/rexglue.cmake.

cmake_minimum_required(VERSION 3.25)
project(nbajam_ofe LANGUAGES CXX)

# RC is only needed to carry the executable's icon (res/app.rc).
if(WIN32)
    enable_language(RC)
endif()

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

include(generated/rexglue.cmake)

set(OPENJAM_DEFAULT_RENDERER "vulkan" CACHE STRING "Default graphics backend")
set_property(CACHE OPENJAM_DEFAULT_RENDERER PROPERTY STRINGS vulkan d3d12 auto)
if(NOT OPENJAM_DEFAULT_RENDERER MATCHES "^(vulkan|d3d12|auto)$")
    message(FATAL_ERROR "OPENJAM_DEFAULT_RENDERER must be vulkan, d3d12, or auto")
endif()
if(OPENJAM_DEFAULT_RENDERER STREQUAL "vulkan" AND NOT REXGLUE_USE_VULKAN)
    message(FATAL_ERROR "OpenJam defaults to Vulkan. Build the patched Vulkan SDK described in BUILDING.md, or explicitly select -DOPENJAM_DEFAULT_RENDERER=d3d12.")
endif()

# Sources
option(REXPORT_CRASH_REPORT "Resolve guest call stacks on access violations" ON)
option(REXPORT_GUEST_PROFILER "Sampling profiler for locating guest code" ON)

set(NBAJAMOFE_SOURCES
    src/main.cpp
    src/menu_exit.cpp
    src/host.cpp
    src/guest_base.cpp
    src/kernel_usbcam_stubs.cpp
    src/nbajam_hooks.cpp
    src/nbajam_probes.cpp
    src/vp6_hooks.cpp
    src/dds_textures.cpp
    src/scripted_input.cpp
    src/apt_trace.cpp
    src/null_page.cpp
    src/unpack_container.cpp
    src/asset_fallback.cpp
    src/mod_saves.cpp
    src/save_migration.cpp
    src/mod_swap.cpp
    src/mod_picker.cpp
    src/host_pad.cpp
    src/window_title.cpp
    src/config_repair.cpp
    src/save_lookup.cpp
    src/video_settings.cpp
    src/video_tab.cpp
    src/render_capture.cpp
    src/graphics_backend.cpp
    src/frame_probe.cpp
    src/camera_probe.cpp
)

# The watchdog reads stuck threads through Windows' thread and exception
# APIs; elsewhere it is a placeholder. See src/watchdog_posix.cpp.
if(WIN32)
    list(APPEND NBAJAMOFE_SOURCES res/app.rc src/watchdog.cpp)
else()
    list(APPEND NBAJAMOFE_SOURCES src/watchdog_posix.cpp)
endif()

if(REXPORT_CRASH_REPORT AND WIN32)
    list(APPEND NBAJAMOFE_SOURCES src/crash_report.cpp)
endif()

# Inert unless NBAJAM_PROFILE_SECONDS is set in the environment.
if(REXPORT_GUEST_PROFILER AND WIN32)
    list(APPEND NBAJAMOFE_SOURCES src/guest_profiler.cpp)
endif()

if(WIN32)
    add_executable(nbajam_ofe WIN32 ${NBAJAMOFE_SOURCES})
else()
    add_executable(nbajam_ofe ${NBAJAMOFE_SOURCES})
endif()

# The port's own code builds for Windows and Linux alike (src/host.h), so it
# uses the standard fopen and getenv that Microsoft's runtime calls unsafe.
if(WIN32)
    target_compile_definitions(nbajam_ofe PRIVATE _CRT_SECURE_NO_WARNINGS)
endif()

# GPU_PLUGINS is required: the Xenos backend is loaded at runtime rather than
# linked, so nothing stages rexgpu-xenos*.dll beside the executable without
# it and the game comes up with no graphics backend. `rexglue init` does not
# emit this.
rexglue_setup_target(nbajam_ofe GPU_PLUGINS xenos)
target_compile_definitions(nbajam_ofe PRIVATE
    OPENJAM_DEFAULT_RENDERER="${OPENJAM_DEFAULT_RENDERER}")

# ReXGlue v0.10.0 translates vpkuwus/vpkuhus by writing the destination
# register one element at a time while still reading the sources, which is
# wrong whenever the destination is also a source. All three vpkuwus128 in
# this image are in the VP6 video decoder and all three alias, which is what
# made the EA Sports intro play with green corruption.
#
# This rewrites those instructions after codegen and before they are compiled.
# It is idempotent and leaves files alone when there is nothing to change, so
# it does not dirty the build. See tools/fix_vector_aliasing.py and BUILDING.md.
find_package(Python3 REQUIRED COMPONENTS Interpreter)
add_custom_target(nbajam_ofe_fix_vectors
    COMMAND ${Python3_EXECUTABLE} "${CMAKE_CURRENT_SOURCE_DIR}/tools/fix_vector_aliasing.py" --apply
    WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
    COMMENT "Repairing vector instructions whose destination is also a source"
    VERBATIM)
add_dependencies(nbajam_ofe_fix_vectors nbajam_ofe_codegen)
add_dependencies(nbajam_ofe_recomp nbajam_ofe_fix_vectors)

# Mappings for controllers SDL does not know out of the box, read from beside
# the executable (src/nbajam_ofe_app.h). Without it every launch warns that
# the file is missing and such pads do nothing. Source and licence in
# res/gamecontrollerdb.LICENSE.txt.
add_custom_command(TARGET nbajam_ofe POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${CMAKE_CURRENT_SOURCE_DIR}/res/gamecontrollerdb.txt"
        "$<TARGET_FILE_DIR:nbajam_ofe>/gamecontrollerdb.txt"
    VERBATIM)
