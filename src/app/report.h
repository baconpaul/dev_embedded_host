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

#ifndef DEH_APP_REPORT_H
#define DEH_APP_REPORT_H

#include "core/plugin_instance.h"
#include "core/plugin_library.h"
#include "core/presets.h"

#include <cstdio>

namespace deh
{

void printPluginList(const PluginLibrary &library, FILE *out);
void printPluginReport(const PluginInstance &instance, FILE *out);
void printPresetReport(const presets::Index &index, double seconds, FILE *out);
// "stepped,auto" and the like, empty for none
std::string paramFlags(clap_param_info_flags f);

} // namespace deh

#endif // DEH_APP_REPORT_H
