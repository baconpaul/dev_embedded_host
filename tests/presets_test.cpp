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

#include "app/preset_browser_view.h"
#include "app/preset_tree.h"
#include "core/presets.h"

#include <catch2/catch_test_macros.hpp>

#include <cstring>
#include <filesystem>
#include <fstream>
#include <random>

using namespace deh;
namespace fs = std::filesystem;

namespace
{
// a provider over one folder and some built in presets, as a plugin's would be
struct Fake
{
    std::string dir;
    int created{0};
    int destroyed{0};
};
Fake gFake;

const clap_preset_discovery_provider_descriptor_t kDesc{CLAP_VERSION_INIT, "test.provider",
                                                        "Test Provider", "Tester"};

struct FakeProvider
{
    clap_preset_discovery_provider_t provider;
    const clap_preset_discovery_indexer_t *indexer;
};

std::string slurp(const char *path)
{
    std::ifstream is(path);
    std::string s;
    std::getline(is, s);
    return s;
}

bool providerInit(const clap_preset_discovery_provider_t *p)
{
    auto *self = static_cast<FakeProvider *>(p->provider_data);
    auto *ix = self->indexer;
    clap_preset_discovery_filetype_t tst{"Test", "a test preset", "tst"};
    clap_preset_discovery_filetype_t bank{"Bank", nullptr, ".bank"};
    ix->declare_filetype(ix, &tst);
    ix->declare_filetype(ix, &bank);
    clap_preset_discovery_location_t factory{CLAP_PRESET_DISCOVERY_IS_FACTORY_CONTENT, "Factory",
                                             CLAP_PRESET_DISCOVERY_LOCATION_FILE,
                                             gFake.dir.c_str()};
    clap_preset_discovery_location_t builtIn{CLAP_PRESET_DISCOVERY_IS_FACTORY_CONTENT, "Built in",
                                             CLAP_PRESET_DISCOVERY_LOCATION_PLUGIN, nullptr};
    clap_preset_discovery_location_t missing{CLAP_PRESET_DISCOVERY_IS_USER_CONTENT, "User",
                                             CLAP_PRESET_DISCOVERY_LOCATION_FILE,
                                             "/no/such/dev_embedded_host/folder"};
    clap_preset_discovery_location_t bad{0, "Bad", CLAP_PRESET_DISCOVERY_LOCATION_PLUGIN, "/x"};
    ix->declare_location(ix, &factory);
    ix->declare_location(ix, &builtIn);
    ix->declare_location(ix, &missing);
    ix->declare_location(ix, &bad);
    clap_preset_discovery_soundpack_t pack{0,       "pack1", "Pack One", nullptr,
                                           nullptr, nullptr, nullptr,    CLAP_TIMESTAMP_UNKNOWN};
    ix->declare_soundpack(ix, &pack);
    return true;
}

void providerDestroy(const clap_preset_discovery_provider_t *p)
{
    ++gFake.destroyed;
    delete static_cast<FakeProvider *>(p->provider_data);
}

bool providerMetadata(const clap_preset_discovery_provider_t *, uint32_t kind, const char *location,
                      const clap_preset_discovery_metadata_receiver_t *r)
{
    clap_universal_plugin_id_t mine{"clap", "test.plugin"};
    clap_universal_plugin_id_t other{"clap", "test.other"};
    if (kind == CLAP_PRESET_DISCOVERY_LOCATION_PLUGIN) {
        if (location)
            return false;
        r->begin_preset(r, "Leads/Built Lead", "lead-1");
        r->add_plugin_id(r, &mine);
        r->add_feature(r, "lead");
        r->set_soundpack_id(r, "pack1");
        r->begin_preset(r, "Other Plugin's", "other-1");
        r->add_plugin_id(r, &other);
        return true;
    }
    std::string path = location;
    if (path.size() > 5 && path.substr(path.size() - 5) == ".bank") {
        r->begin_preset(r, "One", "1");
        r->begin_preset(r, "Two", "2");
        r->set_flags(r, CLAP_PRESET_DISCOVERY_IS_USER_CONTENT | CLAP_PRESET_DISCOVERY_IS_FAVORITE);
        return true;
    }
    auto content = slurp(location);
    if (content == "bad") {
        r->on_error(r, 0, "cannot parse");
        return false;
    }
    // an empty key where the header asks for null, as some plugins send
    r->begin_preset(r, nullptr, "");
    r->add_extra_info(r, "category", content.c_str());
    r->add_creator(r, "Me");
    r->set_description(r, "first line\nsecond line");
    r->set_timestamps(r, 100, 200);
    return true;
}

const void *providerExtension(const clap_preset_discovery_provider_t *, const char *)
{
    return nullptr;
}

uint32_t factoryCount(const clap_preset_discovery_factory_t *)
{
    return 1;
}

const clap_preset_discovery_provider_descriptor_t *
factoryDescriptor(const clap_preset_discovery_factory_t *, uint32_t i)
{
    return i == 0 ? &kDesc : nullptr;
}

const clap_preset_discovery_provider_t *factoryCreate(const clap_preset_discovery_factory_t *,
                                                      const clap_preset_discovery_indexer_t *ix,
                                                      const char *id)
{
    if (std::strcmp(id, kDesc.id))
        return nullptr;
    ++gFake.created;
    auto *self = new FakeProvider{};
    self->indexer = ix;
    self->provider = {&kDesc,           self, providerInit, providerDestroy, providerMetadata,
                      providerExtension};
    return &self->provider;
}

const clap_preset_discovery_factory_t kFactory{factoryCount, factoryDescriptor, factoryCreate};

void write(const fs::path &p, const std::string &content)
{
    fs::create_directories(p.parent_path());
    std::ofstream os(p);
    os << content << "\n";
}

struct TempDir
{
    fs::path path;
    TempDir()
    {
        std::random_device rd;
        path = fs::temp_directory_path() / ("deh_presets_" + std::to_string(rd()));
        fs::create_directories(path);
    }
    ~TempDir()
    {
        std::error_code ec;
        fs::remove_all(path, ec);
    }
};

void fillFolder(const fs::path &dir)
{
    write(dir / "Bass" / "Deep.tst", "Bass");
    write(dir / "Bass" / ".hidden.tst", "Bass");
    write(dir / "Pads" / "Soft.TST", "Pad");
    write(dir / "Pads" / "readme.txt", "not a preset");
    write(dir / "Banks" / "Two.bank", "");
    write(dir / "Broken.tst", "bad");
    write(dir / ".git" / "x.tst", "Hidden");
}

const presets::Preset *named(const presets::Index &ix, const std::string &name)
{
    for (auto &p : ix.presets)
        if (presets::displayName(p) == name)
            return &p;
    return nullptr;
}

presets::Index scanned(const TempDir &t)
{
    gFake.dir = t.path.string();
    fillFolder(t.path);
    return presets::scan(&kFactory, "test.plugin", "1.0");
}
} // namespace

TEST_CASE("preset scan walks the provider's locations")
{
    TempDir t;
    gFake = {};
    auto ix = scanned(t);
    CHECK(gFake.created == 1);
    CHECK(gFake.destroyed == 1);

    REQUIRE(ix.providers.size() == 1);
    CHECK(ix.providers[0].name == "Test Provider");
    CHECK(ix.providers[0].initialised);
    // a plugin location with a path is refused
    CHECK(ix.locations.size() == 3);
    CHECK(ix.filetypes.size() == 2);
    CHECK(ix.filetypes[1].extension == "bank");
    CHECK(ix.soundpacks.size() == 1);

    // hidden files and folders, other extensions and the missing folder are skipped
    CHECK(ix.presets.size() == 5);
    CHECK(ix.filesRead == 5);
    CHECK(ix.filesFailed == 1);
    CHECK(ix.otherPlugins == 1);
    CHECK(ix.errors.size() == 3);
    CHECK_FALSE(ix.cancelled);

    auto *deep = named(ix, "Deep");
    REQUIRE(deep);
    CHECK(deep->kind == CLAP_PRESET_DISCOVERY_LOCATION_FILE);
    CHECK(deep->location == (t.path / "Bass" / "Deep.tst").string());
    CHECK(deep->hasLoadKey);
    CHECK(deep->loadKey.empty());
    CHECK(deep->path == "Bass/Deep");
    CHECK(deep->locationName == "Factory");
    CHECK(deep->flags == CLAP_PRESET_DISCOVERY_IS_FACTORY_CONTENT);
    CHECK(deep->creators == std::vector<std::string>{"Me"});
    CHECK(deep->created == 100);
    CHECK(deep->modified == 200);
    CHECK(presets::folders(*deep) == std::vector<std::string>{"Bass"});
    CHECK(presets::categories(*deep) == std::vector<std::string>{"Bass"});

    REQUIRE(named(ix, "Soft"));
    CHECK(named(ix, "Soft")->path == "Pads/Soft");

    auto *two = named(ix, "Two");
    REQUIRE(two);
    CHECK(two->path == "Banks/Two/Two");
    CHECK(two->loadKey == "2");
    CHECK(two->flags ==
          (CLAP_PRESET_DISCOVERY_IS_USER_CONTENT | CLAP_PRESET_DISCOVERY_IS_FAVORITE));
    CHECK(presets::folders(*two) == std::vector<std::string>{"Banks", "Two"});
    // no features or category, so the top folder
    CHECK(presets::categories(*two) == std::vector<std::string>{"Banks"});
    CHECK(two->modified > 0);

    auto *lead = named(ix, "Built Lead");
    REQUIRE(lead);
    CHECK(lead->kind == CLAP_PRESET_DISCOVERY_LOCATION_PLUGIN);
    CHECK(lead->location.empty());
    CHECK(lead->path == "Leads/Built Lead");
    CHECK(lead->soundpack == "pack1");
    CHECK(presets::categories(*lead) == std::vector<std::string>{"lead"});
    CHECK(presets::sameLocation(*lead, CLAP_PRESET_DISCOVERY_LOCATION_PLUGIN, "", "lead-1"));
    CHECK_FALSE(presets::sameLocation(*lead, CLAP_PRESET_DISCOVERY_LOCATION_FILE, "", "lead-1"));
}

TEST_CASE("preset scan stops when cancelled and without a factory")
{
    TempDir t;
    gFake = {};
    gFake.dir = t.path.string();
    fillFolder(t.path);
    presets::Progress progress;
    progress.cancel = true;
    auto ix = presets::scan(&kFactory, "test.plugin", "1.0", &progress);
    CHECK(ix.cancelled);
    CHECK(ix.presets.empty());
    CHECK(gFake.destroyed == gFake.created);

    auto none = presets::scan(nullptr, "test.plugin", "1.0");
    CHECK(none.providers.empty());
    CHECK(none.presets.empty());
}

TEST_CASE("preset cache round trips and is keyed by plugin version")
{
    TempDir t;
    gFake = {};
    auto ix = scanned(t);
    ix.presets[0].description = "tab\there, newline\nthere, back\\slash";
    auto text = presets::serialise(ix);
    presets::Index back;
    std::string err;
    REQUIRE(presets::parse(text, back, err));
    CHECK(presets::serialise(back) == text);
    CHECK(back.presets[0].description == ix.presets[0].description);
    CHECK(back.presets.size() == ix.presets.size());

    auto dir = (t.path / "cache").string();
    REQUIRE(presets::saveCache(dir, ix, err));
    presets::Index loaded;
    CHECK(presets::loadCache(dir, "test.plugin", "1.0", loaded));
    CHECK(loaded.presets.size() == ix.presets.size());
    CHECK_FALSE(presets::loadCache(dir, "test.plugin", "2.0", loaded));
    CHECK_FALSE(presets::loadCache(dir, "test.nothing", "1.0", loaded));

    CHECK_FALSE(presets::parse("something else\n", back, err));
    CHECK_FALSE(presets::parse("deh-presets 2\nwhat\tis this\nend\n", back, err));
    CHECK(presets::cacheFile("/c", "org.x/y z") == "/c/org.x_y_z.presets");
}

TEST_CASE("a preset cache cut short anywhere parses or fails cleanly")
{
    TempDir t;
    gFake = {};
    auto ix = scanned(t);
    auto text = presets::serialise(ix);
    REQUIRE(text.size() > 200);
    presets::Index back;
    std::string err;
    CHECK_FALSE(presets::parse("", back, err));
    CHECK_FALSE(presets::parse("deh-presets", back, err));
    CHECK_FALSE(presets::parse("deh-presets 2", back, err));
    REQUIRE(presets::parse("deh-presets 2\nend", back, err));
    CHECK(back.presets.empty());
    // only the whole file, with or without its last newline, parses
    for (size_t cut = 0; cut + 1 < text.size(); ++cut) {
        CAPTURE(cut);
        CHECK_FALSE(presets::parse(text.substr(0, cut), back, err));
        CHECK_FALSE(err.empty());
    }
    CHECK(presets::parse(text.substr(0, text.size() - 1), back, err));
    CHECK(back.presets.size() == ix.presets.size());
    CHECK_FALSE(presets::parse(text + "error\tlate\n", back, err));
}

TEST_CASE("a preset cache with stray tabs or bad numbers is refused")
{
    presets::Index back;
    std::string err;
    std::string head = "deh-presets 2\nplugin\tp\t1.0\t5\n";
    auto parses = [&](const std::string &body) {
        return presets::parse(head + body + "end\n", back, err);
    };
    std::string preset = "preset\tprov\t0\tloc\t1\tkey\tName\tLoc\tpath\tpack\t0\t1\t2\tdesc\n";
    REQUIRE(parses(preset));
    REQUIRE(back.presets.size() == 1);
    CHECK(back.pluginId == "p");
    CHECK(back.scannedAt == 5);
    CHECK(back.presets[0].modified == 2);

    // a tab too many or too few
    CHECK_FALSE(parses("preset\tprov\t0\tloc\t1\tkey\tName\tLoc\tpath\tpack\t0\t1\t2\tdesc\t\n"));
    CHECK_FALSE(parses("preset\tprov\t0\tloc\t1\tkey\tName\tLoc\tpath\tpack\t0\t1\t2\n"));
    CHECK_FALSE(parses("\t\t\n"));
    CHECK_FALSE(parses("\tplugin\tp\t1.0\t5\n"));
    // an escaped tab is part of a field
    REQUIRE(parses("error\ta\\tb\n"));
    CHECK(back.errors == std::vector<std::string>{"a\tb"});
    // per preset lines need a preset before them
    CHECK_FALSE(parses("creator\tme\n"));
    REQUIRE(parses(preset + "creator\tme\n"));
    CHECK(back.presets[0].creators == std::vector<std::string>{"me"});
    // blank lines are skipped
    CHECK(parses("\n\n" + preset + "\n"));

    for (std::string n : {"", "x", "1x", "1.5", "0x10", "-1", "+1", " 1", "18446744073709551616"}) {
        CAPTURE(n);
        CHECK_FALSE(presets::parse("deh-presets 2\nplugin\tp\t1.0\t" + n + "\nend\n", back, err));
        CHECK_FALSE(parses("counts\t" + n + "\t0\t0\t0\n"));
        CHECK_FALSE(parses("location\tprov\tname\t" + n + "\t0\tpath\n"));
        CHECK_FALSE(parses("soundpack\tp\ti\tn\td\tv\th\t0\t" + n + "\n"));
        CHECK_FALSE(
            parses("preset\tprov\t0\tloc\t1\tkey\tName\tLoc\tpath\tpack\t0\t1\t" + n + "\tdesc\n"));
    }
    // a count past 32 bits
    CHECK_FALSE(parses("counts\t4294967296\t0\t0\t0\n"));
    CHECK(err == "line 3: bad counts");
    CHECK(parses("counts\t4294967295\t0\t0\t0\n"));
    CHECK(parses("soundpack\tp\ti\tn\td\tv\th\t0\t18446744073709551615\n"));
}

TEST_CASE("a dangling symlink in a preset folder skips only itself")
{
    TempDir t;
    gFake = {};
    gFake.dir = t.path.string();
    std::error_code ec;
    fs::create_symlink(t.path / "nowhere.tst", t.path / "a_dangling.tst", ec);
    // windows makes symlinks only with developer mode or an elevated process
    if (ec)
        SKIP("cannot make a symlink here: " << ec.message());
    write(t.path / "b.tst", "Bass");
    write(t.path / "c.tst", "Pad");
    write(t.path / "Sub" / "d.tst", "Lead");
    fs::create_symlink(t.path / "nowhere", t.path / "Sub" / "c_dangling");
    auto ix = presets::scan(&kFactory, "test.plugin", "1.0");
    CHECK(named(ix, "b"));
    CHECK(named(ix, "c"));
    CHECK(named(ix, "d"));
    // the built in preset, and only the bad location as an error
    CHECK(ix.presets.size() == 4);
    CHECK(ix.errors.size() == 1);
}

TEST_CASE("a failed cache save leaves no temporary file")
{
    TempDir t;
    presets::Index ix;
    ix.pluginId = "test.plugin";
    auto dir = (t.path / "cache").string();
    auto file = presets::cacheFile(dir, ix.pluginId);
    // a non-empty folder where the cache goes, so the rename fails
    write(fs::path(file) / "x", "");
    std::string err;
    CHECK_FALSE(presets::saveCache(dir, ix, err));
    CHECK_FALSE(err.empty());
    CHECK_FALSE(fs::exists(file + ".tmp"));
}

TEST_CASE("preset tree groups by path and by category")
{
    TempDir t;
    gFake = {};
    auto ix = scanned(t);
    PresetTree tree;
    tree.build(ix, PresetGrouping::Path);
    auto labels = [&] {
        std::vector<std::string> v;
        for (auto &r : tree.rows())
            v.push_back(std::string(r.group ? "+" : "") + std::to_string(r.depth) + r.label);
        return v;
    };
    // locations open, folders closed, sorted ignoring case
    CHECK(labels() == std::vector<std::string>{"+0Built in", "+1Leads", "+0Factory", "+1Banks",
                                               "+1Bass", "+1Pads"});
    CHECK(tree.rows()[2].count == 4);

    tree.toggle("path:/Factory/Bass");
    CHECK(labels() == std::vector<std::string>{"+0Built in", "+1Leads", "+0Factory", "+1Banks",
                                               "+1Bass", "2Deep", "+1Pads"});
    tree.toggle("path:/Factory");
    CHECK(labels() == std::vector<std::string>{"+0Built in", "+1Leads", "+0Factory"});

    int two = (int)(named(ix, "Two") - ix.presets.data());
    CHECK(tree.rowOf(two) == -1);
    int row = tree.reveal(two);
    REQUIRE(row >= 0);
    CHECK(tree.rows()[(size_t)row].label == "Two");
    // the toggled state survives a rebuild
    tree.build(ix, PresetGrouping::Path);
    CHECK(tree.rowOf(two) == row);

    tree.build(ix, PresetGrouping::Category);
    CHECK(tree.placed() == 5);
    CHECK(labels() == std::vector<std::string>{"+0Banks", "1One", "1Two", "+0Bass", "1Deep",
                                               "+0lead", "1Built Lead", "+0Pad", "1Soft"});
}

TEST_CASE("preset age reads naturally")
{
    CHECK(presetAge(1000, 1030) == "just now");
    CHECK(presetAge(1000, 1000 + 180) == "3 min ago");
    CHECK(presetAge(1000, 1000 + 7200) == "2 h ago");
    CHECK(presetAge(1000, 1000 + 86400) == "1 day ago");
    CHECK(presetAge(1000, 1000 + 3 * 86400) == "3 days ago");
    CHECK(presetAge(0, 1000) == "at an unknown time");
}

namespace
{
PresetBrowserModel sampleModel(const presets::Index &ix, PresetTree &tree)
{
    tree.build(ix, PresetGrouping::Category);
    PresetBrowserModel m;
    m.pluginName = "Test Plugin";
    m.status = "5 presets";
    m.scanLabel = "Rescan";
    m.grouping = PresetGrouping::Category;
    m.rows = tree.rows();
    m.selected = m.rows[1].preset;
    m.loaded = m.rows[2].preset;
    m.title = "One";
    m.subtitle = "Factory / Banks / Two";
    m.fields = {{"File", "/a/very/long/path/that/has/to/wrap/somewhere/inside/the/info/panel.bank"},
                {"Flags", "user, favourite"}};
    m.description = "first line\nsecond line";
    m.loadEnabled = true;
    m.message = "loaded";
    return m;
}

int differing(const Canvas &c, const Rect &r, Color from)
{
    int n = 0;
    for (int y = r.y; y < r.bottom(); ++y)
        for (int x = r.x; x < r.right(); ++x)
            n += c.pixel(x, y) != from;
    return n;
}
} // namespace

TEST_CASE("preset browser renders its regions, and one region repaints to the same pixels")
{
    TempDir t;
    gFake = {};
    auto ix = scanned(t);
    PresetTree tree;
    auto m = sampleModel(ix, tree);
    using namespace preset_layout;

    for (double scale : {1.0, 2.0}) {
        INFO("scale " << scale);
        int w = (int)(kWidth * scale), h = (int)(kHeight * scale);
        Canvas full(w, h);
        renderPresetBrowser(full, m, scale);
        auto bg = full.pixel(1, 1);
        auto scaled = [&](const Rect &r) {
            return Rect{(int)(r.x * scale), (int)(r.y * scale), (int)(r.w * scale),
                        (int)(r.h * scale)};
        };
        CHECK(differing(full, scaled(list()), bg) > 1000);
        CHECK(differing(full, scaled(info()), bg) > 1000);
        CHECK(differing(full, scaled(scanButton()), bg) > 100);
        CHECK(differing(full, scaled(status()), bg) > 20);

        // a new selection, then only the list and info repainted over the old frame
        auto m2 = m;
        m2.selected = m.rows[4].preset;
        m2.title = "Deep";
        m2.fields.pop_back();
        m2.message.clear();
        Canvas partial = full;
        renderPresetBrowser(partial, m2, scale, kPresetList | kPresetInfo);
        Canvas fresh(w, h);
        renderPresetBrowser(fresh, m2, scale);
        int mismatched = 0;
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x)
                mismatched += partial.pixel(x, y) != fresh.pixel(x, y);
        CHECK(mismatched == 0);
    }
}

TEST_CASE("preset browser layout scrolls a long list")
{
    using namespace preset_layout;
    auto body = listBody();
    int fit = body.h / kRowHeight;
    CHECK(scrollThumb(fit, 0).empty());
    CHECK(maxScroll(fit) == 0);
    int many = 1000;
    auto top = scrollThumb(many, 0);
    auto bottom = scrollThumb(many, maxScroll(many));
    REQUIRE_FALSE(top.empty());
    CHECK(top.y == scrollTrack().y);
    CHECK(bottom.bottom() == scrollTrack().bottom());
    int x = body.x + 4;
    CHECK(rowAt(x, body.y, 0, many) == 0);
    CHECK(rowAt(x, body.y + kRowHeight * 3 + 1, 0, many) == 3);
    CHECK(rowAt(x, body.y, kRowHeight * 10, many) == 10);
    CHECK(rowAt(x, body.y - 1, 0, many) == -1);
    CHECK(rowAt(x, body.y + 5 * kRowHeight, 0, 2) == -1);
    // the panels sit side by side inside the window
    CHECK(list().right() < info().x);
    CHECK(info().right() <= kWidth);
    CHECK(loadButton().bottom() < info().bottom());
}

TEST_CASE("preset list hit testing ignores the info panel beside it")
{
    using namespace preset_layout;
    auto body = listBody();
    CHECK(rowAt(body.x + 4, body.y + 1, 0, 50) == 0);
    CHECK(rowAt(info().x + 4, body.y + 1, 0, 50) == -1);
    CHECK(rowAt(body.right() + 1, body.y + kRowHeight + 1, 0, 50) == -1);
}
