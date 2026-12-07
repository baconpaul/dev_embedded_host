cmake_minimum_required(VERSION 3.22)

if(APPLE)
    set(CMAKE_OSX_DEPLOYMENT_TARGET "11.0" CACHE STRING "minimum macOS")
endif()

project(dev_embedded_host VERSION 0.1.0 LANGUAGES C CXX)

if(APPLE)
    enable_language(OBJCXX)
endif()

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_OBJCXX_STANDARD 20)
set(CMAKE_OBJCXX_STANDARD_REQUIRED ON)
set(CMAKE_OBJCXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

if(MSVC)
    # /RTC1 will not build alongside the /O2 deh-painter needs in debug, so no target gets it
    foreach(lang C CXX)
        string(REPLACE "/RTC1" "" CMAKE_${lang}_FLAGS_DEBUG "${CMAKE_${lang}_FLAGS_DEBUG}")
    endforeach()
    add_compile_options(/utf-8 /permissive- /Zc:__cplusplus)
endif()
if(WIN32)
    add_compile_definitions(NOMINMAX WIN32_LEAN_AND_MEAN _CRT_SECURE_NO_WARNINGS)
endif()

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE Debug CACHE STRING "build type" FORCE)
endif()

set(DEH_SANITIZE "" CACHE STRING
    "sanitizers for every target: address, thread, undefined, or a comma list of them")
if(DEH_SANITIZE)
    if(MSVC)
        message(FATAL_ERROR "DEH_SANITIZE: not supported with MSVC")
    endif()
    string(REPLACE "," ";" deh_sanitizers "${DEH_SANITIZE}")
    foreach(s IN LISTS deh_sanitizers)
        if(NOT s MATCHES "^(address|thread|undefined)$")
            message(FATAL_ERROR "DEH_SANITIZE: unknown sanitizer '${s}'")
        endif()
    endforeach()
    if("address" IN_LIST deh_sanitizers AND "thread" IN_LIST deh_sanitizers)
        message(FATAL_ERROR "DEH_SANITIZE: address and thread cannot be combined")
    endif()
    # before any target, so the plugin, catch2 and every test are built the same way
    add_compile_options(-fsanitize=${DEH_SANITIZE} -fno-omit-frame-pointer)
    add_link_options(-fsanitize=${DEH_SANITIZE})
    # a finding fails the test rather than scrolling past
    if("undefined" IN_LIST deh_sanitizers)
        add_compile_options(-fno-sanitize-recover=undefined)
    endif()
endif()

find_package(Threads REQUIRED)

# clap, from its next branch for the embedded-hardware draft; headers only
add_library(deh-clap-headers INTERFACE)
target_include_directories(deh-clap-headers INTERFACE
    ${CMAKE_CURRENT_SOURCE_DIR}/lib/clap/include)

add_library(deh-warnings INTERFACE)
# msvc first: clang-cl reads -Wall as -Weverything
if(MSVC)
    target_compile_options(deh-warnings INTERFACE /W3)
elseif(CMAKE_CXX_COMPILER_ID MATCHES "Clang|GNU")
    target_compile_options(deh-warnings INTERFACE -Wall -Wextra -Wno-unused-parameter)
endif()

# software canvas for the host views and the example plugin; pic as it goes into a plugin too
add_library(deh-canvas STATIC src/canvas/canvas.cpp)
target_include_directories(deh-canvas PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_link_libraries(deh-canvas PRIVATE deh-warnings)
# hidden, so a plugin linking it exports only clap_entry
set_target_properties(deh-canvas PROPERTIES POSITION_INDEPENDENT_CODE ON
    CXX_VISIBILITY_PRESET hidden VISIBILITY_INLINES_HIDDEN ON)

# anti-aliased drawing and text for the host's own windows, with Inter embedded
set(DEH_FONT_TTF ${CMAKE_CURRENT_SOURCE_DIR}/lib/fonts/inter/Inter-SemiBold.ttf)
set(DEH_FONT_CPP ${CMAKE_CURRENT_BINARY_DIR}/generated/font_inter.cpp)
add_custom_command(OUTPUT ${DEH_FONT_CPP}
    COMMAND ${CMAKE_COMMAND} -DIN=${DEH_FONT_TTF} -DOUT=${DEH_FONT_CPP} -DNAME=kInterSemiBold
        -P ${CMAKE_CURRENT_SOURCE_DIR}/cmake/embed_file.cmake
    DEPENDS ${DEH_FONT_TTF} ${CMAKE_CURRENT_SOURCE_DIR}/cmake/embed_file.cmake
    VERBATIM)
add_library(deh-painter STATIC
    src/canvas/painter.cpp
    src/canvas/font.cpp
    src/canvas/stb_truetype_impl.c
    ${DEH_FONT_CPP})
target_include_directories(deh-painter PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/lib/stb)
# third party; its warnings are not ours to fix
set_source_files_properties(src/canvas/stb_truetype_impl.c PROPERTIES COMPILE_OPTIONS "-w")
target_link_libraries(deh-painter PUBLIC deh-canvas PRIVATE deh-warnings)
# per pixel maths; unoptimised it is too slow to drag a knob in a debug build
target_compile_options(deh-painter PRIVATE $<$<CONFIG:Debug>:$<IF:$<BOOL:${MSVC}>,/O2,-O2>>)

# platform neutral host: loading, instance, queues, midi, loops, null audio
add_library(deh-core STATIC
    src/core/embedded/device.cpp
    src/core/embedded/embedded_displays.cpp
    src/core/embedded/embedded_host.cpp
    src/core/embedded/embedded_host_functions.cpp
    src/core/embedded/embedded_outputs.cpp
    src/core/event_list.cpp
    src/core/keys.cpp
    src/core/midi.cpp
    src/core/midi_input.cpp
    src/core/null_audio_backend.cpp
    src/core/plugin_instance.cpp
    src/core/plugin_library.cpp
    src/core/poll_main_loop.cpp
    src/core/presets.cpp
    src/core/session.cpp)
if(APPLE)
    target_sources(deh-core PRIVATE src/core/shared_library_cfbundle.cpp)
    target_link_libraries(deh-core PUBLIC "-framework CoreFoundation")
elseif(WIN32)
    target_sources(deh-core PRIVATE src/core/shared_library_win32.cpp)
else()
    target_sources(deh-core PRIVATE src/core/shared_library_dlopen.cpp)
    target_link_libraries(deh-core PUBLIC ${CMAKE_DL_LIBS})
endif()
target_include_directories(deh-core PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_link_libraries(deh-core PUBLIC deh-clap-headers deh-canvas Threads::Threads
    PRIVATE deh-warnings)

# key tables for both platforms, plain numbers so tests check each anywhere
add_library(deh-keymaps STATIC src/platform/key_maps.cpp)
target_link_libraries(deh-keymaps PUBLIC deh-core PRIVATE deh-warnings)

# the portable app: options, reports, views and the run loop glue
add_library(deh-app STATIC
    src/app/app.cpp
    src/app/canvas_view.cpp
    src/app/clap_gui_view.cpp
    src/app/handheld_layout.cpp
    src/app/handheld_render.cpp
    src/app/handheld_view.cpp
    src/app/options.cpp
    src/app/param_tree.cpp
    src/app/params_view.cpp
    src/app/preset_browser_view.cpp
    src/app/preset_tree.cpp
    src/app/remote_controls_view.cpp
    src/app/report.cpp
    src/app/text.cpp
    src/app/validate.cpp)
target_link_libraries(deh-app PUBLIC deh-core deh-painter PRIVATE deh-warnings)

if(APPLE)
    add_executable(dev_embedded_host
        src/app/main.cpp
        src/platform/mac/coreaudio_backend.cpp
        src/platform/mac/coremidi_input.cpp
        src/platform/mac/mac_platform.mm)
    set_source_files_properties(src/platform/mac/mac_platform.mm
        PROPERTIES COMPILE_OPTIONS "-fobjc-arc")
    target_link_libraries(dev_embedded_host PRIVATE deh-app deh-keymaps deh-warnings
        "-framework Cocoa"
        "-framework AudioToolbox"
        "-framework CoreAudio"
        "-framework CoreMIDI")
elseif(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    find_package(X11 REQUIRED)
    find_package(PkgConfig)
    if(PkgConfig_FOUND)
        pkg_check_modules(JACK IMPORTED_TARGET jack)
    endif()

    # jack port selection, kept free of libjack so tests can use it
    add_library(deh-linux STATIC src/platform/linux/jack_ports.cpp)
    target_link_libraries(deh-linux PUBLIC deh-core PRIVATE deh-warnings)

    add_executable(dev_embedded_host
        src/app/main.cpp
        src/platform/x11/x11_platform.cpp)
    target_link_libraries(dev_embedded_host PRIVATE deh-app deh-keymaps deh-linux deh-warnings
        X11::X11)
    if(X11_Xext_FOUND AND X11_XShm_INCLUDE_PATH)
        target_link_libraries(dev_embedded_host PRIVATE X11::Xext)
        target_compile_definitions(dev_embedded_host PRIVATE DEH_HAVE_XSHM=1)
    endif()
    if(JACK_FOUND)
        target_sources(dev_embedded_host PRIVATE src/platform/linux/jack_backend.cpp)
        target_link_libraries(dev_embedded_host PRIVATE PkgConfig::JACK)
        target_compile_definitions(dev_embedded_host PRIVATE DEH_HAVE_JACK=1)
    else()
        message(WARNING "dev_embedded_host: jack not found (install libjack-jackd2-dev); "
            "the host will only have --audio null")
    endif()
elseif(WIN32)
    add_executable(dev_embedded_host
        src/app/main.cpp
        src/platform/win32/wasapi_backend.cpp
        src/platform/win32/win32_platform.cpp
        src/platform/win32/winmm_midi_input.cpp
        # per monitor dpi, and utf-8 as the narrow codepage so paths and argv are utf-8
        src/platform/win32/dev_embedded_host.manifest)
    target_link_libraries(dev_embedded_host PRIVATE deh-app deh-keymaps deh-warnings
        user32 gdi32 ole32 shcore winmm avrt)
else()
    message(STATUS "dev_embedded_host: no platform layer for ${CMAKE_SYSTEM_NAME}, "
        "building core and tests only")
endif()

if(APPLE OR WIN32 OR CMAKE_SYSTEM_NAME STREQUAL "Linux")
    add_subdirectory(example/saw_filter)
endif()

option(BUILD_TESTING "build the tests" ON)
if(BUILD_TESTING)
    enable_testing()
    add_subdirectory(lib/catch2 EXCLUDE_FROM_ALL)
    add_subdirectory(tests)
endif()
