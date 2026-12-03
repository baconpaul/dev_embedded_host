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
#include "clap/ext/draft/embedded-hardware.h"

// the same layout in C as header_test.cpp checks in C++
_Static_assert(sizeof(clap_embedded_hardware_event_button_t) == 40, "button");
_Static_assert(sizeof(clap_embedded_hardware_event_switch_t) == 32, "switch");
_Static_assert(sizeof(clap_embedded_hardware_event_value_t) == 40, "value");
_Static_assert(sizeof(clap_embedded_hardware_event_delta_t) == 32, "delta");
_Static_assert(sizeof(clap_embedded_hardware_event_touch_t) == 32, "touch");
_Static_assert(sizeof(clap_embedded_hardware_event_axis_t) == 56, "axis");
_Static_assert(sizeof(clap_embedded_hardware_event_touch_point_t) == 56, "touch point");
_Static_assert(sizeof(clap_embedded_hardware_event_reset_t) == 32, "reset");
_Static_assert(sizeof(clap_embedded_hardware_event_focus_t) == 32, "focus");
_Static_assert(sizeof(clap_embedded_hardware_event_pixels_t) == 32, "pixels");
_Static_assert(sizeof(clap_embedded_hardware_event_rumble_t) == 32, "rumble");
_Static_assert(sizeof(clap_embedded_hardware_event_text_t) == 152, "text");
_Static_assert(sizeof(clap_embedded_hardware_element_info_t) % 8 == 0, "element info");
_Static_assert(sizeof(clap_embedded_hardware_detail_light_t) % 8 == 0, "light detail");

int deh_header_check_c(void);

int deh_header_check_c(void)
{
    return (int)sizeof(clap_embedded_hardware_element_info_t);
}
