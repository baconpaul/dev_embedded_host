# the draft header must stay clean C as well as C++
add_library(deh-header-c-check OBJECT header_check.c)
set_target_properties(deh-header-c-check PROPERTIES C_STANDARD 11 C_STANDARD_REQUIRED ON)
target_link_libraries(deh-header-c-check PRIVATE deh-clap-headers)
if(CMAKE_C_COMPILER_ID MATCHES "Clang|GNU")
    target_compile_options(deh-header-c-check PRIVATE -Wall -Wextra -pedantic -Werror)
endif()

add_executable(deh_tests
    canvas_test.cpp
    embedded_device_test.cpp
    embedded_host_test.cpp
    header_test.cpp
    event_list_test.cpp
    handheld_view_test.cpp
    key_maps_test.cpp
    midi_test.cpp
    options_test.cpp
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
else()
    target_link_libraries(deh_tests PRIVATE deh-canvas)
endif()

add_test(NAME unit COMMAND deh_tests)

# runs the host on the example plugin from the build tree
if(TARGET dev_embedded_host AND TARGET saw_filter)
    if(APPLE)
        set(saw_filter_path $<TARGET_BUNDLE_DIR:saw_filter>)
        set(saw_filter_gui_api cocoa)
    else()
        set(saw_filter_path $<TARGET_FILE:saw_filter>)
        set(saw_filter_gui_api x11)
    endif()
    # the remote view and the embedded host against the real plugin, loaded the way the host
    # loads it; kept apart from deh_tests, which links the plugin's code and would clash
    add_executable(deh_host_tests remote_controls_host_test.cpp embedded_saw_filter_test.cpp
        handheld_host_test.cpp)
    target_link_libraries(deh_host_tests PRIVATE deh-app deh-warnings Catch2::Catch2WithMain)
    target_compile_definitions(deh_host_tests PRIVATE DEH_SAW_FILTER_PATH="${saw_filter_path}")
    add_dependencies(deh_host_tests saw_filter)
    add_test(NAME host_remote_controls COMMAND deh_host_tests)
    set(expect sh ${CMAKE_CURRENT_SOURCE_DIR}/expect_output.sh)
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
    # opens a real window briefly; needs an X display on linux
    add_test(NAME saw_filter_clapgui
        COMMAND sh -c "[ \"$(uname)\" = Darwin ] || [ -n \"$DISPLAY\" ] || exit 77; exec \"$@\""
            sh ${expect} "gui: ${saw_filter_gui_api} embedded" "closed cleanly"
            -- $<TARGET_FILE:dev_embedded_host> --audio null --midi-in none --run-for 2
            --clapgui ${saw_filter_path})
    # no semicolon in the script, as it would split the list
    set(needs_display sh -c
        "[ \"$(uname)\" = Darwin ] || [ -n \"$DISPLAY\" ] || exit 77 && exec \"$@\"" sh)
    add_test(NAME saw_filter_remotecontrols
        COMMAND ${needs_display} ${expect}
            "remote controls: 1 pages, showing \"Saw Filter / Main (1 of 1)\"" "closed cleanly"
            -- $<TARGET_FILE:dev_embedded_host> --audio null --midi-in none --run-for 2
            --remotecontrols ${saw_filter_path})
    add_test(NAME saw_filter_clapgui_remotecontrols
        COMMAND ${needs_display} ${expect}
            "gui: ${saw_filter_gui_api} embedded" "remote controls: 1 pages" "closed cleanly"
            -- $<TARGET_FILE:dev_embedded_host> --audio null --midi-in none --run-for 2
            --clapgui --remotecontrols ${saw_filter_path})
    add_test(NAME saw_filter_all
        COMMAND ${needs_display} ${expect}
            "gui: ${saw_filter_gui_api} embedded" "remote controls: 1 pages"
            "handheld: " "the plugin draws the screen"
            "presets: the plugin has no preset discovery factory" "closed cleanly"
            -- $<TARGET_FILE:dev_embedded_host> --audio null --midi-in none --run-for 2
            --all ${saw_filter_path})
    add_test(NAME saw_filter_embeddedgui
        COMMAND ${needs_display} ${expect}
            "handheld: " "screen 640x480, the plugin draws the screen" "closed cleanly"
            -- $<TARGET_FILE:dev_embedded_host> --audio null --midi-in none --run-for 2
            --embeddedgui ${saw_filter_path})
    set_tests_properties(saw_filter_clapgui saw_filter_remotecontrols
        saw_filter_clapgui_remotecontrols saw_filter_all saw_filter_embeddedgui
        PROPERTIES SKIP_RETURN_CODE 77)
endif()

# runs the host on an installed plugin; skipped when the plugin is not there
if(TARGET dev_embedded_host)
    if(APPLE)
        set(deh_default_plugin "$ENV{HOME}/Library/Audio/Plug-Ins/CLAP/Six Sines.clap")
    else()
        set(deh_default_plugin "$ENV{HOME}/.clap/Six Sines.clap")
        if(NOT EXISTS "${deh_default_plugin}" AND EXISTS "$ENV{HOME}/.clap/Surge XT.clap")
            set(deh_default_plugin "$ENV{HOME}/.clap/Surge XT.clap")
        endif()
    endif()
    set(DEH_TEST_PLUGIN "${deh_default_plugin}"
        CACHE STRING "an installed plugin for the host smoke tests")
    foreach(mode list print validate)
        add_test(NAME host_${mode}
            COMMAND sh -c "test -e \"$1\" || exit 77; exec \"$0\" --${mode} \"$1\""
                $<TARGET_FILE:dev_embedded_host> "${DEH_TEST_PLUGIN}")
        set_tests_properties(host_${mode} PROPERTIES SKIP_RETURN_CODE 77)
    endforeach()
    set_tests_properties(host_print PROPERTIES PASS_REGULAR_EXPRESSION "extensions:.*params:")
    add_test(NAME host_print_presets
        COMMAND sh -c "test -e \"$1\" || exit 77; exec \"$0\" --print-presets \"$1\""
            $<TARGET_FILE:dev_embedded_host> "${DEH_TEST_PLUGIN}")
    set_tests_properties(host_print_presets PROPERTIES SKIP_RETURN_CODE 77
        PASS_REGULAR_EXPRESSION "presets: [^\n]* presets in|no preset discovery factory")
    # opens the browser from the cache if there is one; never scans, so writes nothing
    add_test(NAME host_presets
        COMMAND sh -c "test -e \"$1\" || exit 77
            [ \"$(uname)\" = Darwin ] || [ -n \"$DISPLAY\" ] || exit 77
            exec \"$0\" --audio null --midi-in none --run-for 2 --presets \"$1\""
            $<TARGET_FILE:dev_embedded_host> "${DEH_TEST_PLUGIN}")
    set_tests_properties(host_presets PROPERTIES SKIP_RETURN_CODE 77
        PASS_REGULAR_EXPRESSION "presets: .*closed cleanly")
    # the handheld on a plugin without the extension still opens, and says so
    add_test(NAME host_embeddedgui
        COMMAND sh -c "test -e \"$1\" || exit 77
            [ \"$(uname)\" = Darwin ] || [ -n \"$DISPLAY\" ] || exit 77
            exec \"$0\" --audio null --midi-in none --run-for 2 --embeddedgui \"$1\""
            $<TARGET_FILE:dev_embedded_host> "${DEH_TEST_PLUGIN}")
    set_tests_properties(host_embeddedgui PROPERTIES SKIP_RETURN_CODE 77
        PASS_REGULAR_EXPRESSION "handheld: .*plugin does not use clap.embedded-hardware.*closed cleanly")
    set_tests_properties(host_validate PROPERTIES PASS_REGULAR_EXPRESSION "validate: .*, 0 fail")
endif()
