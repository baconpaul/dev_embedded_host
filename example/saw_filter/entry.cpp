#include "saw_filter.h"

#include <cstring>

namespace
{
const clap_plugin_factory_t kFactory = {
    [](const clap_plugin_factory_t *) -> uint32_t { return 1; },
    [](const clap_plugin_factory_t *, uint32_t index) -> const clap_plugin_descriptor_t * {
        return index == 0 ? &sawfilter::kDescriptor : nullptr;
    },
    [](const clap_plugin_factory_t *, const clap_host_t *host,
       const char *id) -> const clap_plugin_t * {
        if (!id || std::strcmp(id, sawfilter::kDescriptor.id) != 0)
            return nullptr;
        return sawfilter::createPlugin(host);
    },
};
} // namespace

extern "C" CLAP_EXPORT const clap_plugin_entry_t clap_entry = {
    CLAP_VERSION_INIT,
    [](const char *) { return true; },
    []() {},
    [](const char *id) -> const void * {
        return id && !std::strcmp(id, CLAP_PLUGIN_FACTORY_ID) ? &kFactory : nullptr;
    },
};
