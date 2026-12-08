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

#ifndef DEH_CORE_PRESETS_H
#define DEH_CORE_PRESETS_H

#include <clap/clap.h>

#include <atomic>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace deh::presets
{

struct Provider
{
    std::string id;
    std::string name;
    std::string vendor;
    bool initialised{false};
};

struct Location
{
    std::string provider;
    std::string name;
    uint32_t kind{CLAP_PRESET_DISCOVERY_LOCATION_FILE};
    uint32_t flags{0};
    // a file or directory for FILE, empty for PLUGIN
    std::string path;
};

struct Filetype
{
    std::string provider;
    std::string name;
    std::string description;
    // no dot; empty matches every file
    std::string extension;
};

struct Soundpack
{
    std::string provider;
    std::string id;
    std::string name;
    std::string description;
    std::string vendor;
    std::string homepage;
    uint32_t flags{0};
    uint64_t released{0};
};

struct Preset
{
    std::string provider;
    uint32_t kind{CLAP_PRESET_DISCOVERY_LOCATION_FILE};
    // the file for FILE, empty for PLUGIN
    std::string location;
    // null and empty differ to preset-load
    bool hasLoadKey{false};
    std::string loadKey;
    std::string name;
    std::string locationName;
    // slash separated, under the declared location, without the file's extension
    std::string path;
    std::string soundpack;
    uint32_t flags{0};
    std::vector<std::string> creators;
    std::string description;
    uint64_t created{0};
    uint64_t modified{0};
    std::vector<std::string> features;
    std::vector<std::pair<std::string, std::string>> extra;
    // "abi:id"
    std::vector<std::string> pluginIds;
};

struct Index
{
    std::string pluginId;
    std::string pluginVersion;
    uint64_t scannedAt{0};
    std::vector<Provider> providers;
    std::vector<Location> locations;
    std::vector<Filetype> filetypes;
    std::vector<Soundpack> soundpacks;
    std::vector<Preset> presets;
    std::vector<std::string> errors;
    uint32_t filesRead{0};
    uint32_t filesFailed{0};
    // presets the bundle offers other plugins
    uint32_t otherPlugins{0};
    bool cancelled{false};
};

// written by the scan, read by anyone
struct Progress
{
    std::atomic<uint32_t> files{0};
    std::atomic<uint32_t> presets{0};
    std::atomic<bool> cancel{false};
};

// the bundle's factory, or null without one
const clap_preset_discovery_factory_t *discoveryFactory(const clap_plugin_entry_t *entry);

// every provider on the calling thread; keeps presets for pluginId or for no named plugin
Index scan(const clap_preset_discovery_factory_t *factory, const std::string &pluginId,
           const std::string &pluginVersion, Progress *progress = nullptr);

std::string flagNames(uint32_t flags);
const char *kindName(uint32_t kind);

// the name after its last slash, as some providers put folders in the name
std::string displayName(const Preset &p);
// the folders of its path, without the leaf
std::vector<std::string> folders(const Preset &p);
// features and "category" extra info; else its top folder; else none
std::vector<std::string> categories(const Preset &p);
// what preset-load names; an empty load key matches a missing one
bool sameLocation(const Preset &p, uint32_t kind, const std::string &location,
                  const std::string &loadKey);

std::string serialise(const Index &index);
bool parse(const std::string &text, Index &out, std::string &err);

// $HOME/Library/Caches, $XDG_CACHE_HOME or $HOME/.cache, or %LOCALAPPDATA% on windows,
// then dev_embedded_host/presets
std::string defaultCacheDir();
std::string cacheFile(const std::string &dir, const std::string &pluginId);
bool saveCache(const std::string &dir, const Index &index, std::string &err);
// false when there is none, it does not parse, or it is for another plugin version
bool loadCache(const std::string &dir, const std::string &pluginId,
               const std::string &pluginVersion, Index &out);

} // namespace deh::presets

#endif // DEH_CORE_PRESETS_H
