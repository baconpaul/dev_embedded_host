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

} // namespace deh

#endif // DEH_APP_REPORT_H
