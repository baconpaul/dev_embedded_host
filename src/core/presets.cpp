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

#include "presets.h"
#include "util.h"

#include <algorithm>
#include <cctype>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <sys/stat.h>

namespace deh::presets
{

namespace fs = std::filesystem;

namespace
{
constexpr size_t kMaxErrors = 200;
constexpr const char *kCacheMagic = "deh-presets 2";
// a file cut at a line boundary would otherwise parse
constexpr const char *kCacheEnd = "end";

std::string str(const char *s)
{
    return s ? s : "";
}

void addError(Index &ix, std::string msg)
{
    if (ix.errors.size() < kMaxErrors)
        ix.errors.push_back(std::move(msg));
}

struct IndexerContext
{
    Index *index;
    std::string provider;
};

IndexerContext *indexerContext(const clap_preset_discovery_indexer_t *i)
{
    return static_cast<IndexerContext *>(i->indexer_data);
}

bool declareFiletype(const clap_preset_discovery_indexer_t *i,
                     const clap_preset_discovery_filetype_t *ft)
{
    auto *c = indexerContext(i);
    if (!ft || !ft->name)
        return false;
    Filetype f;
    f.provider = c->provider;
    f.name = ft->name;
    f.description = str(ft->description);
    f.extension = str(ft->file_extension);
    if (!f.extension.empty() && f.extension[0] == '.')
        f.extension.erase(0, 1);
    c->index->filetypes.push_back(std::move(f));
    return true;
}

bool declareLocation(const clap_preset_discovery_indexer_t *i,
                     const clap_preset_discovery_location_t *loc)
{
    auto *c = indexerContext(i);
    if (!loc || !loc->name)
        return false;
    bool file = loc->kind == CLAP_PRESET_DISCOVERY_LOCATION_FILE;
    if (!file && loc->kind != CLAP_PRESET_DISCOVERY_LOCATION_PLUGIN)
        return false;
    if (file != (loc->location != nullptr)) {
        addError(*c->index, c->provider + ": location \"" + loc->name +
                                (file ? "\" is a file location without a path"
                                      : "\" is a plugin location with a path"));
        return false;
    }
    Location l;
    l.provider = c->provider;
    l.name = loc->name;
    l.kind = loc->kind;
    l.flags = loc->flags;
    l.path = str(loc->location);
    c->index->locations.push_back(std::move(l));
    return true;
}

bool declareSoundpack(const clap_preset_discovery_indexer_t *i,
                      const clap_preset_discovery_soundpack_t *sp)
{
    auto *c = indexerContext(i);
    if (!sp || !sp->id)
        return false;
    Soundpack s;
    s.provider = c->provider;
    s.id = sp->id;
    s.name = str(sp->name);
    s.description = str(sp->description);
    s.vendor = str(sp->vendor);
    s.homepage = str(sp->homepage_url);
    s.flags = sp->flags;
    s.released = sp->release_timestamp;
    c->index->soundpacks.push_back(std::move(s));
    return true;
}

const void *indexerExtension(const clap_preset_discovery_indexer_t *, const char *)
{
    return nullptr;
}

struct ReceiverContext
{
    Index *index{nullptr};
    Progress *progress{nullptr};
    const Location *location{nullptr};
    std::string pluginId;
    // the file, empty for plugin presets
    std::string file;
    // the file's path under the location, without its extension
    std::string base;
    uint64_t fileCreated{0};
    uint64_t fileModified{0};
    std::vector<Preset> found;
    bool stopped{false};
};

ReceiverContext *receiverContext(const clap_preset_discovery_metadata_receiver_t *r)
{
    return static_cast<ReceiverContext *>(r->receiver_data);
}

// metadata before any begin_preset has nowhere to go
Preset *current(const clap_preset_discovery_metadata_receiver_t *r)
{
    auto *c = receiverContext(r);
    return c->found.empty() ? nullptr : &c->found.back();
}

void onError(const clap_preset_discovery_metadata_receiver_t *r, int32_t osError,
             const char *message)
{
    auto *c = receiverContext(r);
    std::string where = c->file.empty() ? c->location->name : c->file;
    std::string msg = c->location->provider + ": " + where + ": " + str(message);
    if (osError)
        msg += " (os error " + std::to_string(osError) + ")";
    addError(*c->index, std::move(msg));
}

bool beginPreset(const clap_preset_discovery_metadata_receiver_t *r, const char *name,
                 const char *loadKey)
{
    auto *c = receiverContext(r);
    if (c->stopped || (c->progress && c->progress->cancel.load())) {
        c->stopped = true;
        return false;
    }
    Preset p;
    p.provider = c->location->provider;
    p.kind = c->location->kind;
    p.location = c->file;
    p.hasLoadKey = loadKey != nullptr;
    p.loadKey = str(loadKey);
    p.locationName = c->location->name;
    p.flags = c->location->flags;
    p.created = c->fileCreated;
    p.modified = c->fileModified;
    if (name && *name)
        p.name = name;
    else if (!c->base.empty())
        p.name = fs::path(c->base).filename().string();
    else
        p.name = p.loadKey;
    // some providers send an empty key where the header asks for null
    bool container = p.hasLoadKey && !p.loadKey.empty();
    if (p.kind == CLAP_PRESET_DISCOVERY_LOCATION_PLUGIN)
        p.path = p.name.find('/') != std::string::npos || !container ? p.name : p.loadKey;
    else if (container)
        p.path = c->base + "/" + p.name;
    else
        p.path = c->base;
    c->found.push_back(std::move(p));
    return true;
}

void addPluginId(const clap_preset_discovery_metadata_receiver_t *r,
                 const clap_universal_plugin_id_t *id)
{
    if (auto *p = current(r); p && id && id->abi && id->id)
        p->pluginIds.push_back(std::string(id->abi) + ":" + id->id);
}

void setSoundpack(const clap_preset_discovery_metadata_receiver_t *r, const char *id)
{
    if (auto *p = current(r))
        p->soundpack = str(id);
}

void setFlags(const clap_preset_discovery_metadata_receiver_t *r, uint32_t flags)
{
    if (auto *p = current(r))
        p->flags = flags;
}

void addCreator(const clap_preset_discovery_metadata_receiver_t *r, const char *creator)
{
    if (auto *p = current(r); p && creator && *creator)
        p->creators.push_back(creator);
}

void setDescription(const clap_preset_discovery_metadata_receiver_t *r, const char *d)
{
    if (auto *p = current(r))
        p->description = str(d);
}

void setTimestamps(const clap_preset_discovery_metadata_receiver_t *r, clap_timestamp created,
                   clap_timestamp modified)
{
    if (auto *p = current(r)) {
        if (created != CLAP_TIMESTAMP_UNKNOWN)
            p->created = created;
        if (modified != CLAP_TIMESTAMP_UNKNOWN)
            p->modified = modified;
    }
}

void addFeature(const clap_preset_discovery_metadata_receiver_t *r, const char *feature)
{
    if (auto *p = current(r); p && feature && *feature)
        p->features.push_back(feature);
}

void addExtra(const clap_preset_discovery_metadata_receiver_t *r, const char *key,
              const char *value)
{
    if (auto *p = current(r); p && key)
        p->extra.emplace_back(key, str(value));
}

void fileTimes(const std::string &file, uint64_t &created, uint64_t &modified)
{
    struct stat st{};
    if (::stat(file.c_str(), &st) != 0)
        return;
    modified = (uint64_t)st.st_mtime;
#if defined(__APPLE__)
    created = (uint64_t)st.st_birthtimespec.tv_sec;
#elif defined(_WIN32)
    // the windows crt's ctime is the creation time
    created = (uint64_t)st.st_ctime;
#endif
}

bool matches(const fs::path &file, const std::vector<std::string> &extensions)
{
    if (extensions.empty())
        return true;
    auto ext = file.extension().string();
    if (!ext.empty())
        ext.erase(0, 1);
    ext = lower(ext);
    for (auto &e : extensions)
        if (e.empty() || lower(e) == ext)
            return true;
    return false;
}

std::string withoutExtension(const fs::path &rel)
{
    auto p = rel;
    p.replace_extension();
    return p.generic_string();
}

void readMetadata(const clap_preset_discovery_provider_t *provider, ReceiverContext &ctx)
{
    clap_preset_discovery_metadata_receiver_t receiver{
        &ctx,       onError,        beginPreset,   addPluginId, setSoundpack, setFlags,
        addCreator, setDescription, setTimestamps, addFeature,  addExtra};
    bool plugin = ctx.location->kind == CLAP_PRESET_DISCOVERY_LOCATION_PLUGIN;
    bool ok = provider->get_metadata(provider, ctx.location->kind,
                                     plugin ? nullptr : ctx.file.c_str(), &receiver);
    auto &ix = *ctx.index;
    ++ix.filesRead;
    if (ctx.progress)
        ctx.progress->files.fetch_add(1);
    if (!ok && !ctx.stopped) {
        ++ix.filesFailed;
        addError(ix, ctx.location->provider + ": " + (plugin ? ctx.location->name : ctx.file) +
                         ": get_metadata failed");
    }
    std::string mine = "clap:" + ctx.pluginId;
    for (auto &p : ctx.found) {
        bool forUs = p.pluginIds.empty() ||
                     std::find(p.pluginIds.begin(), p.pluginIds.end(), mine) != p.pluginIds.end();
        if (!forUs) {
            ++ix.otherPlugins;
            continue;
        }
        ix.presets.push_back(std::move(p));
        if (ctx.progress)
            ctx.progress->presets.fetch_add(1);
    }
    ctx.found.clear();
}

void crawl(const clap_preset_discovery_provider_t *provider, const Location &loc,
           const std::vector<std::string> &extensions, const std::string &pluginId, Index &ix,
           Progress *progress)
{
    ReceiverContext ctx;
    ctx.index = &ix;
    ctx.progress = progress;
    ctx.location = &loc;
    ctx.pluginId = pluginId;
    if (loc.kind == CLAP_PRESET_DISCOVERY_LOCATION_PLUGIN) {
        readMetadata(provider, ctx);
        return;
    }
    std::error_code ec;
    fs::path root(loc.path);
    std::vector<fs::path> files;
    if (fs::is_directory(root, ec)) {
        auto opts = fs::directory_options::skip_permission_denied;
        for (fs::recursive_directory_iterator it(root, opts, ec), end; !ec && it != end;
             it.increment(ec)) {
            // a dangling symlink fails only its own entry
            std::error_code entryEc;
            auto name = it->path().filename().string();
            if (!name.empty() && name[0] == '.') {
                if (it->is_directory(entryEc))
                    it.disable_recursion_pending();
                continue;
            }
            if (it->is_regular_file(entryEc) && matches(it->path(), extensions))
                files.push_back(it->path());
        }
        if (ec)
            addError(ix, loc.provider + ": " + loc.path + ": " + ec.message());
    } else if (fs::is_regular_file(root, ec)) {
        files.push_back(root);
    } else {
        // a declared location need not exist yet, as for user presets
        return;
    }
    std::sort(files.begin(), files.end());
    for (auto &f : files) {
        if (progress && progress->cancel.load()) {
            ix.cancelled = true;
            return;
        }
        ctx.file = f.string();
        auto rel = f == root ? f.filename() : f.lexically_relative(root);
        ctx.base = withoutExtension(rel);
        ctx.fileCreated = ctx.fileModified = 0;
        fileTimes(ctx.file, ctx.fileCreated, ctx.fileModified);
        readMetadata(provider, ctx);
        if (ctx.stopped) {
            ix.cancelled = true;
            return;
        }
    }
}

std::string escape(const std::string &s)
{
    std::string out;
    out.reserve(s.size());
    for (char ch : s) {
        switch (ch) {
        case '\\':
            out += "\\\\";
            break;
        case '\t':
            out += "\\t";
            break;
        case '\n':
            out += "\\n";
            break;
        case '\r':
            out += "\\r";
            break;
        default:
            out += ch;
        }
    }
    return out;
}

std::string unescape(const std::string &s)
{
    std::string out;
    out.reserve(s.size());
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] != '\\' || i + 1 == s.size()) {
            out += s[i];
            continue;
        }
        char n = s[++i];
        out += n == 't' ? '\t' : n == 'n' ? '\n' : n == 'r' ? '\r' : n;
    }
    return out;
}

std::vector<std::string> fields(const std::string &line)
{
    std::vector<std::string> out;
    size_t start = 0;
    while (true) {
        auto tab = line.find('\t', start);
        out.push_back(unescape(line.substr(start, tab - start)));
        if (tab == std::string::npos)
            break;
        start = tab + 1;
    }
    return out;
}

void line(std::ostringstream &os, std::initializer_list<std::string> parts)
{
    bool first = true;
    for (auto &p : parts) {
        if (!first)
            os << '\t';
        os << escape(p);
        first = false;
    }
    os << '\n';
}

bool toU64(const std::string &s, uint64_t &out)
{
    // strtoull takes a sign or leading space and saturates on overflow
    if (s.empty() || !std::isdigit((unsigned char)s[0]))
        return false;
    char *end = nullptr;
    errno = 0;
    out = std::strtoull(s.c_str(), &end, 10);
    return end && !*end && errno != ERANGE;
}

bool toU32(const std::string &s, uint32_t &out)
{
    uint64_t v = 0;
    if (!toU64(s, v) || v > 0xFFFFFFFFull)
        return false;
    out = (uint32_t)v;
    return true;
}
} // namespace

const clap_preset_discovery_factory_t *discoveryFactory(const clap_plugin_entry_t *entry)
{
    if (!entry || !entry->get_factory)
        return nullptr;
    auto *f = static_cast<const clap_preset_discovery_factory_t *>(
        entry->get_factory(CLAP_PRESET_DISCOVERY_FACTORY_ID));
    if (!f)
        f = static_cast<const clap_preset_discovery_factory_t *>(
            entry->get_factory(CLAP_PRESET_DISCOVERY_FACTORY_ID_COMPAT));
    return f;
}

Index scan(const clap_preset_discovery_factory_t *factory, const std::string &pluginId,
           const std::string &pluginVersion, Progress *progress)
{
    Index ix;
    ix.pluginId = pluginId;
    ix.pluginVersion = pluginVersion;
    ix.scannedAt = (uint64_t)std::time(nullptr);
    if (!factory || !factory->count || !factory->get_descriptor || !factory->create) {
        if (factory)
            addError(ix, "the preset discovery factory has a null function");
        return ix;
    }
    uint32_t count = factory->count(factory);
    for (uint32_t i = 0; i < count && !ix.cancelled; ++i) {
        auto *desc = factory->get_descriptor(factory, i);
        if (!desc || !desc->id) {
            addError(ix, "provider " + std::to_string(i) + " has no descriptor");
            continue;
        }
        Provider prov{desc->id, str(desc->name), str(desc->vendor)};
        IndexerContext ictx{&ix, prov.id};
        clap_preset_discovery_indexer_t indexer{CLAP_VERSION_INIT,
                                                "dev_embedded_host",
                                                "dev_embedded_host",
                                                "",
                                                "0.1.0",
                                                &ictx,
                                                declareFiletype,
                                                declareLocation,
                                                declareSoundpack,
                                                indexerExtension};
        auto *provider = factory->create(factory, &indexer, desc->id);
        if (!provider) {
            addError(ix, prov.id + ": create failed");
            ix.providers.push_back(std::move(prov));
            continue;
        }
        if (!provider->init || !provider->destroy || !provider->get_metadata) {
            addError(ix, prov.id + ": the provider has a null function");
            if (provider->destroy)
                provider->destroy(provider);
            ix.providers.push_back(std::move(prov));
            continue;
        }
        size_t firstLocation = ix.locations.size(), firstFiletype = ix.filetypes.size();
        prov.initialised = provider->init(provider);
        if (!prov.initialised) {
            addError(ix, prov.id + ": init failed");
        } else {
            std::vector<std::string> extensions;
            for (size_t f = firstFiletype; f < ix.filetypes.size(); ++f)
                extensions.push_back(ix.filetypes[f].extension);
            for (size_t l = firstLocation; l < ix.locations.size() && !ix.cancelled; ++l) {
                // a copy, as a provider may still declare locations while it is crawled
                Location loc = ix.locations[l];
                crawl(provider, loc, extensions, pluginId, ix, progress);
            }
        }
        provider->destroy(provider);
        ix.providers.push_back(std::move(prov));
    }
    if (progress && progress->cancel.load())
        ix.cancelled = true;
    return ix;
}

std::string flagNames(uint32_t flags)
{
    std::string s;
    auto add = [&](uint32_t bit, const char *name) {
        if (!(flags & bit))
            return;
        if (!s.empty())
            s += ", ";
        s += name;
    };
    add(CLAP_PRESET_DISCOVERY_IS_FACTORY_CONTENT, "factory");
    add(CLAP_PRESET_DISCOVERY_IS_USER_CONTENT, "user");
    add(CLAP_PRESET_DISCOVERY_IS_DEMO_CONTENT, "demo");
    add(CLAP_PRESET_DISCOVERY_IS_FAVORITE, "favourite");
    return s;
}

const char *kindName(uint32_t kind)
{
    return kind == CLAP_PRESET_DISCOVERY_LOCATION_PLUGIN ? "plugin" : "file";
}

std::string displayName(const Preset &p)
{
    auto slash = p.name.find_last_of('/');
    auto leaf = slash == std::string::npos ? p.name : p.name.substr(slash + 1);
    return leaf.empty() ? p.name : leaf;
}

std::vector<std::string> folders(const Preset &p)
{
    std::vector<std::string> out;
    size_t start = 0;
    while (true) {
        auto slash = p.path.find('/', start);
        if (slash == std::string::npos)
            break;
        if (slash > start)
            out.push_back(p.path.substr(start, slash - start));
        start = slash + 1;
    }
    return out;
}

std::vector<std::string> categories(const Preset &p)
{
    std::vector<std::string> out;
    auto add = [&](const std::string &c) {
        if (!c.empty() && std::find(out.begin(), out.end(), c) == out.end())
            out.push_back(c);
    };
    for (auto &f : p.features)
        add(f);
    for (auto &[k, v] : p.extra)
        if (lower(k) == "category")
            add(v);
    if (out.empty()) {
        auto dirs = folders(p);
        if (!dirs.empty())
            add(dirs.front());
    }
    return out;
}

bool sameLocation(const Preset &p, uint32_t kind, const std::string &location,
                  const std::string &loadKey)
{
    return p.kind == kind && p.location == location && p.loadKey == loadKey;
}

std::string serialise(const Index &ix)
{
    std::ostringstream os;
    os << kCacheMagic << '\n';
    line(os, {"plugin", ix.pluginId, ix.pluginVersion, std::to_string(ix.scannedAt)});
    line(os, {"counts", std::to_string(ix.filesRead), std::to_string(ix.filesFailed),
              std::to_string(ix.otherPlugins), ix.cancelled ? "1" : "0"});
    for (auto &p : ix.providers)
        line(os, {"provider", p.id, p.name, p.vendor, p.initialised ? "1" : "0"});
    for (auto &l : ix.locations)
        line(os, {"location", l.provider, l.name, std::to_string(l.kind), std::to_string(l.flags),
                  l.path});
    for (auto &f : ix.filetypes)
        line(os, {"filetype", f.provider, f.name, f.description, f.extension});
    for (auto &s : ix.soundpacks)
        line(os, {"soundpack", s.provider, s.id, s.name, s.description, s.vendor, s.homepage,
                  std::to_string(s.flags), std::to_string(s.released)});
    for (auto &e : ix.errors)
        line(os, {"error", e});
    for (auto &p : ix.presets) {
        line(os,
             {"preset", p.provider, std::to_string(p.kind), p.location, p.hasLoadKey ? "1" : "0",
              p.loadKey, p.name, p.locationName, p.path, p.soundpack, std::to_string(p.flags),
              std::to_string(p.created), std::to_string(p.modified), p.description});
        for (auto &c : p.creators)
            line(os, {"creator", c});
        for (auto &f : p.features)
            line(os, {"feature", f});
        for (auto &[k, v] : p.extra)
            line(os, {"extra", k, v});
        for (auto &id : p.pluginIds)
            line(os, {"pluginid", id});
    }
    os << kCacheEnd << '\n';
    return os.str();
}

bool parse(const std::string &text, Index &out, std::string &err)
{
    out = Index{};
    std::istringstream is(text);
    std::string l;
    if (!std::getline(is, l) || l != kCacheMagic) {
        err = "not a preset cache";
        return false;
    }
    size_t lineNo = 1;
    auto bad = [&](const std::string &why) {
        err = "line " + std::to_string(lineNo) + ": " + why;
        return false;
    };
    bool ended = false;
    while (std::getline(is, l)) {
        ++lineNo;
        if (l.empty())
            continue;
        if (ended)
            return bad("after the end");
        if (l == kCacheEnd) {
            ended = true;
            continue;
        }
        auto f = fields(l);
        auto &k = f[0];
        auto need = [&](size_t n) { return f.size() == n; };
        Preset *last = out.presets.empty() ? nullptr : &out.presets.back();
        if (k == "plugin" && need(4)) {
            out.pluginId = f[1];
            out.pluginVersion = f[2];
            if (!toU64(f[3], out.scannedAt))
                return bad("bad time");
        } else if (k == "counts" && need(5)) {
            if (!toU32(f[1], out.filesRead) || !toU32(f[2], out.filesFailed) ||
                !toU32(f[3], out.otherPlugins))
                return bad("bad counts");
            out.cancelled = f[4] == "1";
        } else if (k == "provider" && need(5)) {
            out.providers.push_back({f[1], f[2], f[3], f[4] == "1"});
        } else if (k == "location" && need(6)) {
            Location loc{f[1], f[2], 0, 0, f[5]};
            if (!toU32(f[3], loc.kind) || !toU32(f[4], loc.flags))
                return bad("bad location");
            out.locations.push_back(std::move(loc));
        } else if (k == "filetype" && need(5)) {
            out.filetypes.push_back({f[1], f[2], f[3], f[4]});
        } else if (k == "soundpack" && need(9)) {
            Soundpack s{f[1], f[2], f[3], f[4], f[5], f[6]};
            if (!toU32(f[7], s.flags) || !toU64(f[8], s.released))
                return bad("bad soundpack");
            out.soundpacks.push_back(std::move(s));
        } else if (k == "error" && need(2)) {
            out.errors.push_back(f[1]);
        } else if (k == "preset" && need(14)) {
            Preset p;
            p.provider = f[1];
            p.location = f[3];
            p.hasLoadKey = f[4] == "1";
            p.loadKey = f[5];
            p.name = f[6];
            p.locationName = f[7];
            p.path = f[8];
            p.soundpack = f[9];
            p.description = f[13];
            if (!toU32(f[2], p.kind) || !toU32(f[10], p.flags) || !toU64(f[11], p.created) ||
                !toU64(f[12], p.modified))
                return bad("bad preset");
            out.presets.push_back(std::move(p));
        } else if (k == "creator" && need(2) && last) {
            last->creators.push_back(f[1]);
        } else if (k == "feature" && need(2) && last) {
            last->features.push_back(f[1]);
        } else if (k == "extra" && need(3) && last) {
            last->extra.emplace_back(f[1], f[2]);
        } else if (k == "pluginid" && need(2) && last) {
            last->pluginIds.push_back(f[1]);
        } else {
            return bad("unexpected '" + k + "'");
        }
    }
    if (!ended) {
        err = "truncated";
        return false;
    }
    return true;
}

std::string defaultCacheDir()
{
#if defined(_WIN32)
    const char *local = std::getenv("LOCALAPPDATA");
    std::string base = local && *local ? local : ".";
#elif defined(__APPLE__)
    const char *home = std::getenv("HOME");
    std::string base = home ? std::string(home) + "/Library/Caches" : "/tmp";
#else
    const char *home = std::getenv("HOME");
    const char *xdg = std::getenv("XDG_CACHE_HOME");
    std::string base = xdg && *xdg ? xdg : home ? std::string(home) + "/.cache" : "/tmp";
#endif
    return base + "/dev_embedded_host/presets";
}

std::string cacheFile(const std::string &dir, const std::string &pluginId)
{
    std::string name;
    for (char ch : pluginId)
        name += std::isalnum((unsigned char)ch) || ch == '.' || ch == '-' ? ch : '_';
    if (name.empty())
        name = "_";
    return dir + "/" + name + ".presets";
}

bool saveCache(const std::string &dir, const Index &index, std::string &err)
{
    std::error_code ec;
    fs::create_directories(dir, ec);
    if (ec) {
        err = dir + ": " + ec.message();
        return false;
    }
    auto file = cacheFile(dir, index.pluginId);
    auto tmp = file + ".tmp";
    {
        std::ofstream os(tmp, std::ios::binary | std::ios::trunc);
        os << serialise(index);
        if (!os) {
            err = tmp + ": could not write";
            os.close();
            fs::remove(tmp, ec);
            return false;
        }
    }
    fs::rename(tmp, file, ec);
    if (ec) {
        err = file + ": " + ec.message();
        fs::remove(tmp, ec);
        return false;
    }
    return true;
}

bool loadCache(const std::string &dir, const std::string &pluginId,
               const std::string &pluginVersion, Index &out)
{
    std::ifstream is(cacheFile(dir, pluginId), std::ios::binary);
    if (!is)
        return false;
    std::stringstream ss;
    ss << is.rdbuf();
    std::string err;
    Index ix;
    if (!parse(ss.str(), ix, err) || ix.pluginId != pluginId || ix.pluginVersion != pluginVersion)
        return false;
    out = std::move(ix);
    return true;
}

} // namespace deh::presets
