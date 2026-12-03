#ifndef DEH_CORE_PLUGIN_LIBRARY_H
#define DEH_CORE_PLUGIN_LIBRARY_H

#include "shared_library.h"

#include <clap/clap.h>

#include <memory>
#include <string>

namespace deh
{

// a .clap whose entry has been initialised; deinit runs on destruction
class PluginLibrary
{
  public:
    static std::unique_ptr<PluginLibrary> open(const std::string &path, std::string &err);
    ~PluginLibrary();

    PluginLibrary(const PluginLibrary &) = delete;
    PluginLibrary &operator=(const PluginLibrary &) = delete;

    const std::string &path() const { return path_; }
    const clap_plugin_entry_t *entry() const { return entry_; }
    const clap_plugin_factory_t *factory() const { return factory_; }

    uint32_t count() const;
    const clap_plugin_descriptor_t *descriptor(uint32_t index) const;
    // the plugin with this id, or the first one when id is empty
    const clap_plugin_descriptor_t *find(const std::string &id) const;

  private:
    PluginLibrary() = default;

    std::string path_;
    std::unique_ptr<SharedLibrary> lib_;
    const clap_plugin_entry_t *entry_{nullptr};
    const clap_plugin_factory_t *factory_{nullptr};
};

} // namespace deh

#endif // DEH_CORE_PLUGIN_LIBRARY_H
