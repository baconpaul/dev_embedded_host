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

#include "report.h"

#include "text.h"

#include "clap/ext/draft/embedded-hardware.h"

#include <string>
#include <vector>

namespace deh
{

namespace
{
const char *orEmpty(const char *s)
{
    return s ? s : "";
}

std::string features(const clap_plugin_descriptor_t *d)
{
    std::string r;
    for (auto f = d->features; f && *f; ++f) {
        if (!r.empty())
            r += ", ";
        r += *f;
    }
    return r.empty() ? "(none)" : r;
}

std::string dialects(uint32_t d)
{
    std::string r;
    auto add = [&](uint32_t bit, const char *name) {
        if (!(d & bit))
            return;
        if (!r.empty())
            r += ",";
        r += name;
    };
    add(CLAP_NOTE_DIALECT_CLAP, "clap");
    add(CLAP_NOTE_DIALECT_MIDI, "midi");
    add(CLAP_NOTE_DIALECT_MIDI_MPE, "midi-mpe");
    add(CLAP_NOTE_DIALECT_MIDI2, "midi2");
    return r.empty() ? "none" : r;
}

} // namespace

std::string paramFlags(clap_param_info_flags f)
{
    std::string r;
    auto add = [&](uint32_t bit, const char *name) {
        if (!(f & bit))
            return;
        if (!r.empty())
            r += ",";
        r += name;
    };
    add(CLAP_PARAM_IS_STEPPED, "stepped");
    add(CLAP_PARAM_IS_PERIODIC, "periodic");
    add(CLAP_PARAM_IS_HIDDEN, "hidden");
    add(CLAP_PARAM_IS_READONLY, "readonly");
    add(CLAP_PARAM_IS_BYPASS, "bypass");
    add(CLAP_PARAM_IS_AUTOMATABLE, "auto");
    add(CLAP_PARAM_IS_MODULATABLE, "mod");
    add(CLAP_PARAM_IS_ENUM, "enum");
    return r;
}

namespace
{
struct KnownExtension
{
    const char *id;
    const char *compat;
};

const std::vector<KnownExtension> &knownExtensions()
{
    static const std::vector<KnownExtension> list = {
        {CLAP_EXT_AUDIO_PORTS, nullptr},
        {CLAP_EXT_AUDIO_PORTS_CONFIG, nullptr},
        {CLAP_EXT_AUDIO_PORTS_ACTIVATION, CLAP_EXT_AUDIO_PORTS_ACTIVATION_COMPAT},
        {CLAP_EXT_CONFIGURABLE_AUDIO_PORTS, CLAP_EXT_CONFIGURABLE_AUDIO_PORTS_COMPAT},
        {CLAP_EXT_SURROUND, CLAP_EXT_SURROUND_COMPAT},
        {CLAP_EXT_AMBISONIC, CLAP_EXT_AMBISONIC_COMPAT},
        {CLAP_EXT_NOTE_PORTS, nullptr},
        {CLAP_EXT_NOTE_NAME, nullptr},
        {CLAP_EXT_PARAMS, nullptr},
        {CLAP_EXT_PARAM_INDICATION, CLAP_EXT_PARAM_INDICATION_COMPAT},
        {CLAP_EXT_REMOTE_CONTROLS, CLAP_EXT_REMOTE_CONTROLS_COMPAT},
        {CLAP_EXT_PRESET_LOAD, CLAP_EXT_PRESET_LOAD_COMPAT},
        {CLAP_EXT_STATE, nullptr},
        {CLAP_EXT_STATE_CONTEXT, nullptr},
        {CLAP_EXT_LATENCY, nullptr},
        {CLAP_EXT_TAIL, nullptr},
        {CLAP_EXT_RENDER, nullptr},
        {CLAP_EXT_THREAD_POOL, nullptr},
        {CLAP_EXT_VOICE_INFO, nullptr},
        {CLAP_EXT_TRACK_INFO, CLAP_EXT_TRACK_INFO_COMPAT},
        {CLAP_EXT_CONTEXT_MENU, CLAP_EXT_CONTEXT_MENU_COMPAT},
        {CLAP_EXT_GUI, nullptr},
        {CLAP_EXT_TIMER_SUPPORT, nullptr},
        {CLAP_EXT_POSIX_FD_SUPPORT, nullptr},
        {CLAP_EXT_EMBEDDED_HARDWARE, nullptr},
    };
    return list;
}

void printAudioPorts(const PluginInstance &inst, FILE *out)
{
    auto *ap = inst.audioPorts();
    std::fprintf(out, "audio ports:%s\n", ap ? "" : " (extension not offered)");
    if (!ap)
        return;
    for (bool input : {true, false}) {
        uint32_t n = ap->count(inst.plugin(), input);
        std::fprintf(out, "  %s: %u\n", input ? "inputs" : "outputs", n);
        for (uint32_t i = 0; i < n; ++i) {
            clap_audio_port_info_t info{};
            if (!ap->get(inst.plugin(), i, input, &info)) {
                std::fprintf(out, "    %u: get failed\n", i);
                continue;
            }
            std::fprintf(out, "    %u: id %u \"%s\" %u ch%s%s%s\n", i, info.id,
                         fixedString(info.name).c_str(), info.channel_count,
                         info.port_type ? " " : "", orEmpty(info.port_type),
                         (info.flags & CLAP_AUDIO_PORT_IS_MAIN) ? " main" : "");
        }
    }
}

void printNotePorts(const PluginInstance &inst, FILE *out)
{
    auto *np = inst.notePorts();
    std::fprintf(out, "note ports:%s\n", np ? "" : " (extension not offered)");
    if (!np)
        return;
    for (bool input : {true, false}) {
        uint32_t n = np->count(inst.plugin(), input);
        std::fprintf(out, "  %s: %u\n", input ? "inputs" : "outputs", n);
        for (uint32_t i = 0; i < n; ++i) {
            clap_note_port_info_t info{};
            if (!np->get(inst.plugin(), i, input, &info)) {
                std::fprintf(out, "    %u: get failed\n", i);
                continue;
            }
            std::fprintf(out, "    %u: id %u \"%s\" dialects %s, preferred %s\n", i, info.id,
                         fixedString(info.name).c_str(), dialects(info.supported_dialects).c_str(),
                         dialects(info.preferred_dialect).c_str());
        }
    }
    const char *use = "nothing (no note input)";
    switch (inst.noteDialect()) {
    case NoteDialect::Clap:
        use = "clap note events, other midi as CLAP_EVENT_MIDI";
        break;
    case NoteDialect::Midi:
        use = "CLAP_EVENT_MIDI";
        break;
    default:
        break;
    }
    std::fprintf(out, "  midi input is sent as: %s\n", use);
}

std::string paramName(const PluginInstance &inst, clap_id id)
{
    auto *p = inst.params();
    if (!p)
        return "?";
    uint32_t n = p->count(inst.plugin());
    for (uint32_t i = 0; i < n; ++i) {
        clap_param_info_t info{};
        if (p->get_info(inst.plugin(), i, &info) && info.id == id)
            return fixedString(info.name);
    }
    return "?";
}

void printParams(const PluginInstance &inst, FILE *out)
{
    auto *p = inst.params();
    if (!p) {
        std::fprintf(out, "params: (extension not offered)\n");
        return;
    }
    uint32_t n = p->count(inst.plugin());
    std::fprintf(out, "params: %u\n", n);
    for (uint32_t i = 0; i < n; ++i) {
        clap_param_info_t info{};
        if (!p->get_info(inst.plugin(), i, &info)) {
            std::fprintf(out, "  %u: get_info failed\n", i);
            continue;
        }
        double value = 0;
        bool hasValue = p->get_value(inst.plugin(), info.id, &value);
        char text[256] = {0};
        if (!hasValue || !p->value_to_text(inst.plugin(), info.id, value, text, sizeof(text)))
            text[0] = 0;
        std::string module = info.module[0] ? fixedString(info.module) + "/" : "";
        std::fprintf(out, "  %u: %s%s  [%g .. %g] default %g", info.id, module.c_str(),
                     fixedString(info.name).c_str(), info.min_value, info.max_value,
                     info.default_value);
        if (hasValue)
            std::fprintf(out, "  value %g", value);
        if (text[0])
            std::fprintf(out, " \"%s\"", fixedString(text).c_str());
        auto flags = paramFlags(info.flags);
        if (!flags.empty())
            std::fprintf(out, "  (%s)", flags.c_str());
        std::fprintf(out, "\n");
    }
}

void printRemoteControls(const PluginInstance &inst, FILE *out)
{
    auto *rc = inst.remoteControls();
    if (!rc) {
        std::fprintf(out, "remote controls: (extension not offered)\n");
        return;
    }
    uint32_t n = rc->count(inst.plugin());
    std::fprintf(out, "remote controls: %u pages\n", n);
    for (uint32_t i = 0; i < n; ++i) {
        clap_remote_controls_page_t page{};
        if (!rc->get(inst.plugin(), i, &page)) {
            std::fprintf(out, "  page %u: get failed\n", i);
            continue;
        }
        std::fprintf(out, "  page %u: id %u \"%s\"%s%s%s\n", i, page.page_id,
                     fixedString(page.page_name).c_str(), page.section_name[0] ? " in " : "",
                     fixedString(page.section_name).c_str(), page.is_for_preset ? " (preset)" : "");
        for (uint32_t k = 0; k < CLAP_REMOTE_CONTROLS_COUNT; ++k) {
            if (page.param_ids[k] == CLAP_INVALID_ID)
                continue;
            std::fprintf(out, "    %u: %u %s\n", k, page.param_ids[k],
                         paramName(inst, page.param_ids[k]).c_str());
        }
    }
}

void printGui(const PluginInstance &inst, FILE *out)
{
    auto *g = inst.gui();
    if (!g) {
        std::fprintf(out, "gui: (extension not offered)\n");
        return;
    }
    std::fprintf(out, "gui:\n");
    for (auto *api : {CLAP_WINDOW_API_COCOA, CLAP_WINDOW_API_X11, CLAP_WINDOW_API_WIN32,
                      CLAP_WINDOW_API_WAYLAND}) {
        bool embedded = g->is_api_supported(inst.plugin(), api, false);
        bool floating = g->is_api_supported(inst.plugin(), api, true);
        if (!embedded && !floating)
            continue;
        std::fprintf(out, "  %s:%s%s\n", api, embedded ? " embedded" : "",
                     floating ? " floating" : "");
    }
    const char *api = nullptr;
    bool floating = false;
    if (g->get_preferred_api && g->get_preferred_api(inst.plugin(), &api, &floating) && api)
        std::fprintf(out, "  preferred: %s%s\n", api, floating ? " floating" : "");
}

std::string routeText(uint32_t r)
{
    if (r == (CLAP_EMBEDDED_HARDWARE_ROUTE_PROCESS | CLAP_EMBEDDED_HARDWARE_ROUTE_MAIN_THREAD))
        return "process + main";
    if (r == CLAP_EMBEDDED_HARDWARE_ROUTE_PROCESS)
        return "process";
    if (r == CLAP_EMBEDDED_HARDWARE_ROUTE_MAIN_THREAD)
        return "main";
    return "-";
}

std::string elementName(const clap_embedded_hardware_element_info_t &e)
{
    std::string r = std::to_string(e.id) + " " + embedded::kindName(e.kind);
    if (auto *role = embedded::roleName(e.role); role[0])
        r += std::string(" ") + role;
    if (e.label[0])
        r += std::string(" \"") + e.label + "\"";
    return r;
}

void printEmbedded(const PluginInstance &inst, FILE *out)
{
    auto &host = inst.embedded();
    auto &device = host.device();
    std::fprintf(out, "embedded hardware (%s): %s\n", CLAP_EXT_EMBEDDED_HARDWARE,
                 inst.extension(CLAP_EXT_EMBEDDED_HARDWARE) ? "offered" : "not offered");
    bool hostDevice = device.info.flags & CLAP_EMBEDDED_HARDWARE_DEVICE_HOST;
    std::fprintf(out, "  device %u%s: %s %s, %zu panels, %zu elements\n", device.info.id,
                 hostDevice ? " (the host)" : "", device.info.vendor, device.info.product,
                 device.panels.size(), device.elements.size());
    if (!host.optedIn()) {
        std::fprintf(out, "  event space: not asked for, so the plugin gets no events\n");
        return;
    }
    std::fprintf(out, "  event space: %u%s\n", embedded::kSpaceId,
                 host.hasPluginSide() ? "" : " (no plugin side: the header's defaults apply)");
    std::fprintf(out, "  input routing:\n");
    for (auto &e : device.elements)
        for (auto t : embedded::inputEventTypes(e))
            std::fprintf(out, "    %s: %s -> %s\n", elementName(e).c_str(),
                         embedded::eventTypeName(t), routeText(host.inputRouting(e.id, t)).c_str());
    std::fprintf(out, "  output routing:\n");
    for (auto &e : device.elements)
        for (auto t : embedded::outputEventTypes(e))
            std::fprintf(out, "    %s: %s <- %s\n", elementName(e).c_str(),
                         embedded::eventTypeName(t),
                         routeText(host.outputRouting(e.id, t)).c_str());
    for (auto id : host.displayIds()) {
        embedded::EmbeddedHost::DisplayView v;
        if (!host.display(id, v) || !v.offered)
            continue;
        auto *dd = device.display((size_t)device.elementIndex(id));
        std::string api = CLAP_EMBEDDED_HARDWARE_DISPLAY_API_PIXELS;
        std::string result = "declined " + api;
        if (v.claimed)
            result = "opened with " + api;
        std::fprintf(out, "  display %u (%ux%u): preferred api %s; %s\n", id, dd ? dd->width : 0,
                     dd ? dd->height : 0, v.preferredApi.empty() ? "none" : v.preferredApi.c_str(),
                     result.c_str());
    }
}
} // namespace

void printPluginList(const PluginLibrary &library, FILE *out)
{
    uint32_t n = library.count();
    std::fprintf(out, "%s: %u plugin%s\n", library.path().c_str(), n, n == 1 ? "" : "s");
    for (uint32_t i = 0; i < n; ++i) {
        auto *d = library.descriptor(i);
        if (!d)
            continue;
        std::fprintf(out, "  %u: %s  \"%s\" by %s, version %s\n", i, orEmpty(d->id),
                     orEmpty(d->name), orEmpty(d->vendor), orEmpty(d->version));
    }
}

void printPluginReport(const PluginInstance &inst, FILE *out)
{
    auto *d = inst.descriptor();
    if (!d)
        return;
    std::fprintf(out, "plugin: %s\n", orEmpty(d->name));
    std::fprintf(out, "  id: %s\n", orEmpty(d->id));
    std::fprintf(out, "  vendor: %s\n", orEmpty(d->vendor));
    std::fprintf(out, "  version: %s\n", orEmpty(d->version));
    std::fprintf(out, "  clap version: %u.%u.%u\n", d->clap_version.major, d->clap_version.minor,
                 d->clap_version.revision);
    if (d->url && *d->url)
        std::fprintf(out, "  url: %s\n", d->url);
    if (d->manual_url && *d->manual_url)
        std::fprintf(out, "  manual: %s\n", d->manual_url);
    if (d->support_url && *d->support_url)
        std::fprintf(out, "  support: %s\n", d->support_url);
    if (d->description && *d->description)
        std::fprintf(out, "  description: %s\n", d->description);
    std::fprintf(out, "  features: %s\n", features(d).c_str());

    std::fprintf(out, "extensions:\n");
    std::string missing;
    for (auto &e : knownExtensions()) {
        if (inst.extension(e.id))
            std::fprintf(out, "  %s\n", e.id);
        else if (e.compat && inst.extension(e.compat))
            std::fprintf(out, "  %s (as %s)\n", e.id, e.compat);
        else
            missing += std::string(missing.empty() ? "" : ", ") + e.id;
    }
    if (!missing.empty())
        std::fprintf(out, "  not offered: %s\n", missing.c_str());

    printAudioPorts(inst, out);
    printNotePorts(inst, out);
    printGui(inst, out);
    printParams(inst, out);
    printRemoteControls(inst, out);
    printEmbedded(inst, out);
}

void printPresetReport(const presets::Index &ix, double seconds, FILE *out)
{
    std::fprintf(out, "presets: %s %s, %zu providers, %zu presets in %.2f s\n", ix.pluginId.c_str(),
                 ix.pluginVersion.c_str(), ix.providers.size(), ix.presets.size(), seconds);
    std::fprintf(out,
                 "  %u files or plugin locations read, %u failed, %u presets for other plugins%s\n",
                 ix.filesRead, ix.filesFailed, ix.otherPlugins, ix.cancelled ? ", cancelled" : "");
    for (auto &p : ix.providers)
        std::fprintf(out, "provider %s \"%s\"%s%s%s\n", p.id.c_str(), p.name.c_str(),
                     p.vendor.empty() ? "" : " by ", p.vendor.c_str(),
                     p.initialised ? "" : " (init failed)");
    for (auto &l : ix.locations)
        std::fprintf(out, "  location \"%s\": %s%s%s [%s]\n", l.name.c_str(),
                     presets::kindName(l.kind), l.path.empty() ? "" : " ", l.path.c_str(),
                     presets::flagNames(l.flags).c_str());
    for (auto &f : ix.filetypes)
        std::fprintf(out, "  filetype \"%s\": .%s%s%s\n", f.name.c_str(),
                     f.extension.empty() ? "*" : f.extension.c_str(),
                     f.description.empty() ? "" : ", ", f.description.c_str());
    for (auto &s : ix.soundpacks)
        std::fprintf(out, "  soundpack %s \"%s\"%s%s\n", s.id.c_str(), s.name.c_str(),
                     s.vendor.empty() ? "" : " by ", s.vendor.c_str());
    if (!ix.errors.empty()) {
        std::fprintf(out, "errors: %zu\n", ix.errors.size());
        for (auto &e : ix.errors)
            std::fprintf(out, "  %s\n", e.c_str());
    }
    for (auto &p : ix.presets) {
        std::fprintf(out, "  %s / %s  \"%s\"", p.locationName.c_str(), p.path.c_str(),
                     p.name.c_str());
        if (p.hasLoadKey)
            std::fprintf(out, " key \"%s\"", p.loadKey.c_str());
        if (auto f = presets::flagNames(p.flags); !f.empty())
            std::fprintf(out, " [%s]", f.c_str());
        if (!p.features.empty())
            std::fprintf(out, " features: %s", joined(p.features).c_str());
        if (!p.creators.empty())
            std::fprintf(out, " by %s", joined(p.creators).c_str());
        if (!p.soundpack.empty())
            std::fprintf(out, " pack %s", p.soundpack.c_str());
        if (!p.pluginIds.empty())
            std::fprintf(out, " for %s", joined(p.pluginIds).c_str());
        std::fprintf(out, "\n");
        if (!p.description.empty())
            std::fprintf(out, "      %s\n", p.description.c_str());
        for (auto &[k, v] : p.extra)
            std::fprintf(out, "      %s = %s\n", k.c_str(), v.c_str());
    }
}

} // namespace deh
