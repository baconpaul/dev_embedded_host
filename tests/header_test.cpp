/*
 * dev_embedded_host
 *
 * A CLAP test host for macOS and Linux, with an emulated handheld for the
 * clap.embedded-hardware extension.
 *
 * Copyright 2026, Paul Walker and Various authors, as described in the github
 * transaction log.
 *
 * This source repo is released under the MIT license.
 *
 * The source code and license are at https://github.com/baconpaul/dev_embedded_host
 */

#include <clap/clap.h>
#include <clap/ext/draft/embedded-hardware.h>

#include <catch2/catch_test_macros.hpp>

#include <cstring>

extern "C" int deh_header_check_c(void);

// the header promises the same event layout on 32 and 64 bit
static_assert(sizeof(clap_embedded_hardware_event_button_t) == 40);
static_assert(sizeof(clap_embedded_hardware_event_switch_t) == 32);
static_assert(sizeof(clap_embedded_hardware_event_value_t) == 40);
static_assert(sizeof(clap_embedded_hardware_event_delta_t) == 32);
static_assert(sizeof(clap_embedded_hardware_event_touch_t) == 32);
static_assert(sizeof(clap_embedded_hardware_event_axis_t) == 56);
static_assert(sizeof(clap_embedded_hardware_event_touch_point_t) == 56);
static_assert(sizeof(clap_embedded_hardware_event_reset_t) == 32);
static_assert(sizeof(clap_embedded_hardware_event_focus_t) == 32);
static_assert(sizeof(clap_embedded_hardware_event_pixels_t) == 32);
static_assert(sizeof(clap_embedded_hardware_event_rumble_t) == 32);
static_assert(sizeof(clap_embedded_hardware_event_text_t) == 152);
static_assert(sizeof(clap_embedded_hardware_element_info_t) % 8 == 0);
static_assert(sizeof(clap_embedded_hardware_detail_light_t) % 8 == 0);

TEST_CASE("draft header matches between C and C++")
{
    REQUIRE(deh_header_check_c() == (int)sizeof(clap_embedded_hardware_element_info_t));
}

TEST_CASE("extension id, display api and pixels size")
{
    REQUIRE(strcmp(CLAP_EXT_EMBEDDED_HARDWARE, "clap.embedded-hardware/2") == 0);
    REQUIRE(strcmp(CLAP_EMBEDDED_HARDWARE_DISPLAY_API_PIXELS, "pixels/2") == 0);
    REQUIRE(CLAP_EMBEDDED_HARDWARE_PIXELS_SIZE(4) ==
            sizeof(clap_embedded_hardware_event_pixels_t) + 4 * sizeof(clap_color_t));
}
