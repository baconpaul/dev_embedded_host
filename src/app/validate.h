#ifndef DEH_APP_VALIDATE_H
#define DEH_APP_VALIDATE_H

#include "core/embedded/device.h"

#include <clap/clap.h>

#include <cstdio>
#include <string>

namespace deh
{

// D10: loads the plugin headless on the emulated device and checks its use of the
// extension; prints one line per check and returns the exit code, 1 on any FAIL
int runValidation(const std::string &path, const std::string &pluginId,
                  const embedded::Device &device, FILE *out);
// the same for a plugin from a factory already loaded
int runValidation(const clap_plugin_factory_t *factory, const clap_plugin_descriptor_t *desc,
                  const embedded::Device &device, FILE *out);

} // namespace deh

#endif // DEH_APP_VALIDATE_H
