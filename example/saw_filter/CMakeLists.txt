# the plugin's code is a static library so the tests can drive it without loading the bundle
add_library(saw-filter-core STATIC
    dsp.cpp
    embedded.cpp
    gui.cpp
    param_sync.cpp
    params.cpp
    plugin.cpp
    render.cpp)
target_include_directories(saw-filter-core PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_compile_definitions(saw-filter-core PRIVATE SAW_FILTER_VERSION="${PROJECT_VERSION}")
target_link_libraries(saw-filter-core PUBLIC deh-clap-headers deh-canvas PRIVATE deh-warnings)
set_target_properties(saw-filter-core PROPERTIES
    POSITION_INDEPENDENT_CODE ON
    CXX_VISIBILITY_PRESET hidden
    OBJCXX_VISIBILITY_PRESET hidden
    VISIBILITY_INLINES_HIDDEN ON)

if(APPLE)
    target_sources(saw-filter-core PRIVATE gui_mac.mm)
    set_source_files_properties(gui_mac.mm PROPERTIES COMPILE_OPTIONS "-fobjc-arc")
    target_link_libraries(saw-filter-core PUBLIC "-framework Cocoa")
elseif(WIN32)
    target_sources(saw-filter-core PRIVATE gui_win32.cpp)
    target_link_libraries(saw-filter-core PUBLIC user32 gdi32)
else()
    find_package(X11 REQUIRED)
    target_sources(saw-filter-core PRIVATE gui_x11.cpp)
    target_link_libraries(saw-filter-core PUBLIC X11::X11)
endif()

add_library(saw_filter MODULE entry.cpp)
target_link_libraries(saw_filter PRIVATE saw-filter-core deh-warnings)
# built next to the host, never installed into the user's plugin folders
set_target_properties(saw_filter PROPERTIES
    CXX_VISIBILITY_PRESET hidden
    VISIBILITY_INLINES_HIDDEN ON
    LIBRARY_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR})

if(APPLE)
    set_target_properties(saw_filter PROPERTIES
        BUNDLE TRUE
        BUNDLE_EXTENSION clap
        MACOSX_BUNDLE_GUI_IDENTIFIER org.dev-embedded-host.saw-filter
        MACOSX_BUNDLE_BUNDLE_NAME "Saw Filter"
        MACOSX_BUNDLE_BUNDLE_VERSION ${PROJECT_VERSION}
        MACOSX_BUNDLE_SHORT_VERSION_STRING ${PROJECT_VERSION}
        MACOSX_BUNDLE_INFO_PLIST ${CMAKE_CURRENT_SOURCE_DIR}/Info.plist.in)
elseif(WIN32)
    # a dll exports only what is marked, so clap_entry is all there is
    set_target_properties(saw_filter PROPERTIES PREFIX "" SUFFIX ".clap")
else()
    set_target_properties(saw_filter PROPERTIES PREFIX "" SUFFIX ".clap")
    # the static libraries' symbols stay inside, so only clap_entry is exported
    target_link_options(saw_filter PRIVATE -Wl,--exclude-libs,ALL)
    # clang's sanitizer runtimes live in the executable, so a module leaves them undefined
    if(NOT DEH_SANITIZE)
        target_link_options(saw_filter PRIVATE -Wl,--no-undefined)
    endif()
endif()
