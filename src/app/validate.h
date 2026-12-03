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

#ifndef DEH_APP_VALIDATE_H
#define DEH_APP_VALIDATE_H

#include "core/embedded/device.h"

#include <clap/clap.h>

#include <cstdio>
#include <string>

namespace deh
{

// D10: checks the plugin's use of the extension headless, one line per check; 1 on any FAIL
int runValidation(const std::string &path, const std::string &pluginId,
                  const embedded::Device &device, FILE *out);
// the same for a plugin from a factory already loaded
int runValidation(const clap_plugin_factory_t *factory, const clap_plugin_descriptor_t *desc,
                  const embedded::Device &device, FILE *out);

} // namespace deh

#endif // DEH_APP_VALIDATE_H
