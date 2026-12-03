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

#include "plugin_library.h"

#include <cstring>
#include <filesystem>

namespace deh
{

std::unique_ptr<PluginLibrary> PluginLibrary::open(const std::string &givenPath, std::string &err)
{
    // entry->init wants the absolute path
    std::error_code ec;
    auto abs = std::filesystem::absolute(givenPath, ec);
    std::string path = ec ? givenPath : abs.string();

    std::unique_ptr<PluginLibrary> r(new PluginLibrary());
    r->path_ = path;
    r->lib_ = SharedLibrary::open(path, err);
    if (!r->lib_)
        return nullptr;

    auto *entry = static_cast<const clap_plugin_entry_t *>(r->lib_->symbol("clap_entry"));
    if (!entry) {
        err = "no clap_entry symbol in " + path;
        return nullptr;
    }
    if (!clap_version_is_compatible(entry->clap_version)) {
        err = "incompatible clap version " + std::to_string(entry->clap_version.major) + "." +
              std::to_string(entry->clap_version.minor) + "." +
              std::to_string(entry->clap_version.revision);
        return nullptr;
    }
    if (!entry->init || !entry->deinit || !entry->get_factory) {
        err = "clap_entry has a null init, deinit or get_factory";
        return nullptr;
    }
    if (!entry->init(path.c_str())) {
        err = "clap_entry.init failed";
        return nullptr;
    }
    r->entry_ = entry;
    auto *factory =
        static_cast<const clap_plugin_factory_t *>(entry->get_factory(CLAP_PLUGIN_FACTORY_ID));
    if (!factory) {
        err = "no plugin factory in " + path;
        return nullptr;
    }
    if (!factory->get_plugin_count || !factory->get_plugin_descriptor || !factory->create_plugin) {
        err = "the plugin factory has a null function";
        return nullptr;
    }
    r->factory_ = factory;
    return r;
}

PluginLibrary::~PluginLibrary()
{
    if (entry_)
        entry_->deinit();
}

uint32_t PluginLibrary::count() const
{
    return factory_ ? factory_->get_plugin_count(factory_) : 0;
}

const clap_plugin_descriptor_t *PluginLibrary::descriptor(uint32_t index) const
{
    if (!factory_ || index >= count())
        return nullptr;
    return factory_->get_plugin_descriptor(factory_, index);
}

const clap_plugin_descriptor_t *PluginLibrary::find(const std::string &id) const
{
    for (uint32_t i = 0; i < count(); ++i) {
        auto *d = descriptor(i);
        if (d && (id.empty() || (d->id && id == d->id)))
            return d;
    }
    return nullptr;
}

} // namespace deh
