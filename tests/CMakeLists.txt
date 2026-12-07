include(${PROJECT_SOURCE_DIR}/lib/catch2/extras/Catch.cmake)

# the draft header must stay clean C as well as C++
add_library(deh-header-c-check OBJECT header_check.c)
set_target_properties(deh-header-c-check PROPERTIES C_STANDARD 11 C_STANDARD_REQUIRED ON)
target_link_libraries(deh-header-c-check PRIVATE deh-clap-headers)
# not clang-cl, which takes msvc flags
if(NOT MSVC AND CMAKE_C_COMPILER_ID MATCHES "Clang|GNU")
    target_compile_options(deh-header-c-check PRIVATE -Wall -Wextra -pedantic -Werror)
endif()

add_executable(deh_tests
    byte_queue_test.cpp
    canvas_test.cpp
    clap_gui_view_test.cpp
    embedded_device_test.cpp
    embedded_host_test.cpp
    header_test.cpp
    event_list_test.cpp
    handheld_view_test.cpp
    key_maps_test.cpp
    midi_test.cpp
    options_test.cpp
    params_view_test.cpp
    plugin_instance_test.cpp
    presets_test.cpp
    poll_main_loop_test.cpp
    remote_controls_view_test.cpp
    spsc_queue_test.cpp
    validate_test.cpp
    $<TARGET_OBJECTS:deh-header-c-check>)
target_link_libraries(deh_tests PRIVATE deh-app deh-keymaps deh-clap-headers deh-warnings
    Catch2::Catch2WithMain)

if(TARGET deh-linux)
    target_sources(deh_tests PRIVATE jack_ports_test.cpp)
    target_link_libraries(deh_tests PRIVATE deh-linux)
endif()

if(TARGET saw-filter-core)
    target_sources(deh_tests PRIVATE saw_filter_test.cpp saw_filter_embedded_test.cpp)
    target_link_libraries(deh_tests PRIVATE saw-filter-core)
endif()

# listed when ctest runs, so the build never runs a test binary
catch_discover_tests(deh_tests
    TEST_PREFIX "unit: "
    DISCOVERY_MODE PRE_TEST
    PROPERTIES TIMEOUT 120)

# the host exits 77 when it has no display, which skips the window tests
if(WIN32)
    # ctest has no sh here; the cmake script prints a line to skip instead
    set(expect ${CMAKE_COMMAND} -P ${CMAKE_CURRENT_SOURCE_DIR}/expect_output.cmake --)
    set(skip_properties SKIP_REGULAR_EXPRESSION "expect_output: skipped")
else()
    set(expect sh ${CMAKE_CURRENT_SOURCE_DIR}/expect_output.sh)
    set(skip_properties SKIP_RETURN_CODE 77)
endif()
set(views --audio null --midi-in none --run-for 2)

if(TARGET dev_embedded_host AND TARGET saw_filter)
    if(APPLE)
        set(saw_filter_path $<TARGET_BUNDLE_DIR:saw_filter>)
        set(saw_filter_gui_api cocoa)
    elseif(WIN32)
        set(saw_filter_path $<TARGET_FILE:saw_filter>)
        set(saw_filter_gui_api win32)
    else()
        set(saw_filter_path $<TARGET_FILE:saw_filter>)
        set(saw_filter_gui_api x11)
    endif()
    # loads the real bundle, so kept apart from deh_tests, which links the plugin's code
    add_executable(deh_host_tests remote_controls_host_test.cpp embedded_saw_filter_test.cpp
        handheld_host_test.cpp params_host_test.cpp)
    target_link_libraries(deh_host_tests PRIVATE deh-app deh-warnings Catch2::Catch2WithMain)
    target_compile_definitions(deh_host_tests PRIVATE DEH_SAW_FILTER_PATH="${saw_filter_path}")
    add_dependencies(deh_host_tests saw_filter)
    catch_discover_tests(deh_host_tests
        TEST_PREFIX "host: "
        DISCOVERY_MODE PRE_TEST
        PROPERTIES TIMEOUT 120)


    add_test(NAME saw_filter_print
        COMMAND ${expect}
            "id: org.dev-embedded-host.saw-filter"
            "features: instrument, synthesizer, stereo, embedded-hardware"
            "1: Cutoff" "2: Resonance" "3: Release" "4: Volume"
            "remote controls: 1 pages" "id 1 \"Main\""
            "0: 1 Cutoff" "1: 2 Resonance" "2: 3 Release" "3: 4 Volume"
            "embedded hardware (clap.embedded-hardware/2): offered"
            -- $<TARGET_FILE:dev_embedded_host> --print ${saw_filter_path})
    add_test(NAME saw_filter_validate
        COMMAND ${expect}
            "PASS  opt in" "PASS  display render" "PASS  scripted inputs" "PASS  suspend/resume"
            ", 0 fail"
            -- $<TARGET_FILE:dev_embedded_host> --validate ${saw_filter_path})
    add_test(NAME saw_filter_clapgui
        COMMAND ${expect} "gui: ${saw_filter_gui_api} embedded" "closed cleanly"
            -- $<TARGET_FILE:dev_embedded_host> ${views} --clapgui ${saw_filter_path})
    add_test(NAME saw_filter_remotecontrols
        COMMAND ${expect}
            "remote controls: 1 pages, showing \"Saw Filter / Main (1 of 1)\"" "closed cleanly"
            -- $<TARGET_FILE:dev_embedded_host> ${views} --remotecontrols ${saw_filter_path})
    add_test(NAME saw_filter_clapgui_remotecontrols
        COMMAND ${expect}
            "gui: ${saw_filter_gui_api} embedded" "remote controls: 1 pages" "closed cleanly"
            -- $<TARGET_FILE:dev_embedded_host> ${views} --clapgui --remotecontrols
            ${saw_filter_path})
    add_test(NAME saw_filter_all
        COMMAND ${expect}
            "gui: ${saw_filter_gui_api} embedded" "remote controls: 1 pages"
            "handheld: " "the plugin draws the screen"
            "presets: the plugin has no preset discovery factory" "params: 4 in 0 modules"
            "closed cleanly"
            -- $<TARGET_FILE:dev_embedded_host> ${views} --all ${saw_filter_path})
    add_test(NAME saw_filter_embeddedgui
        COMMAND ${expect}
            "handheld: " "screen 640x480, the plugin draws the screen" "closed cleanly"
            -- $<TARGET_FILE:dev_embedded_host> ${views} --embeddedgui ${saw_filter_path})
    # a plugin on the portrait handheld, which has no stick lights, at another resolution
    add_test(NAME saw_filter_embeddedgui_vertical
        COMMAND ${expect}
            "handheld: " "screen 320x240 at " "the plugin draws the screen" "closed cleanly"
            -- $<TARGET_FILE:dev_embedded_host> ${views} --embeddedgui --vertical-handheld
            --resolution 320x240 ${saw_filter_path})
    add_test(NAME saw_filter_validate_vertical
        COMMAND ${expect} "PASS  opt in" "PASS  display render" ", 0 fail"
            -- $<TARGET_FILE:dev_embedded_host> --validate --vertical-handheld
            --resolution 800x480 ${saw_filter_path})
    add_test(NAME saw_filter_params
        COMMAND ${expect} "params: 4 in 0 modules" "closed cleanly"
            -- $<TARGET_FILE:dev_embedded_host> ${views} --params ${saw_filter_path})
    set_tests_properties(saw_filter_print saw_filter_validate saw_filter_clapgui
        saw_filter_remotecontrols saw_filter_clapgui_remotecontrols saw_filter_all
        saw_filter_embeddedgui saw_filter_params saw_filter_embeddedgui_vertical
        saw_filter_validate_vertical
        PROPERTIES ${skip_properties} TIMEOUT 30)
endif()

# smoke tests on an installed plugin, skipped when there is none
if(TARGET dev_embedded_host)
    set(DEH_TEST_PLUGIN "" CACHE STRING
        "an installed plugin for the host smoke tests; empty looks for one at each configure")
    if(DEH_TEST_PLUGIN)
        set(test_plugin "${DEH_TEST_PLUGIN}")
    elseif(APPLE)
        set(test_plugin "$ENV{HOME}/Library/Audio/Plug-Ins/CLAP/Six Sines.clap")
    elseif(WIN32)
        set(clap_dir "$ENV{CommonProgramFiles}/CLAP")
        file(TO_CMAKE_PATH "${clap_dir}" clap_dir)
        set(test_plugin "${clap_dir}/Six Sines.clap")
        if(NOT EXISTS "${test_plugin}" AND EXISTS "${clap_dir}/Surge Synth Team/Surge XT.clap")
            set(test_plugin "${clap_dir}/Surge Synth Team/Surge XT.clap")
        endif()
    else()
        set(test_plugin "$ENV{HOME}/.clap/Six Sines.clap")
        if(NOT EXISTS "${test_plugin}" AND EXISTS "$ENV{HOME}/.clap/Surge XT.clap")
            set(test_plugin "$ENV{HOME}/.clap/Surge XT.clap")
        endif()
    endif()
    if(WIN32)
        set(needs_plugin ${CMAKE_COMMAND} "-DNEEDS=${test_plugin}"
            -P ${CMAKE_CURRENT_SOURCE_DIR}/expect_output.cmake --)
    else()
        # no semicolon in the script, as it would split the list
        set(needs_plugin sh -c "test -e \"$1\" || exit 77 && shift && exec \"$@\"" sh
            "${test_plugin}" ${expect})
    endif()
    set(host $<TARGET_FILE:dev_embedded_host>)
    add_test(NAME host_list
        COMMAND ${needs_plugin} " plugin" -- ${host} --list "${test_plugin}")
    add_test(NAME host_print
        COMMAND ${needs_plugin} "extensions:" "params:" -- ${host} --print "${test_plugin}")
    add_test(NAME host_validate
        COMMAND ${needs_plugin} "validate: " ", 0 fail" -- ${host} --validate "${test_plugin}")
    add_test(NAME host_print_presets
        COMMAND ${needs_plugin} "presets: " -- ${host} --print-presets "${test_plugin}")
    # opens the browser from the cache if there is one; never scans, so writes nothing
    add_test(NAME host_presets
        COMMAND ${needs_plugin} "presets: " "closed cleanly"
            -- ${host} ${views} --presets "${test_plugin}")
    # the handheld on a plugin without the extension still opens, and says so
    add_test(NAME host_embeddedgui
        COMMAND ${needs_plugin}
            "handheld: " "plugin does not use clap.embedded-hardware" "closed cleanly"
            -- ${host} ${views} --embeddedgui "${test_plugin}")
    set_tests_properties(host_list host_print host_validate host_print_presets host_presets
        host_embeddedgui
        PROPERTIES ${skip_properties} TIMEOUT 30)
endif()
