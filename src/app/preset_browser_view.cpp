#include "preset_browser_view.h"

#include "canvas/painter.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <ctime>
#include <sstream>

namespace deh
{

namespace
{
constexpr Color kBackground = rgb(14, 16, 20);
constexpr Color kPanel = rgb(26, 29, 36);
constexpr Color kPanelTop = rgb(31, 34, 42);
constexpr Color kRowSelected = rgb(46, 54, 74);
constexpr Color kTrack = rgb(36, 39, 48);
constexpr Color kThumb = rgb(78, 84, 100);
constexpr Color kButton = rgb(34, 38, 48);
constexpr Color kButtonOn = rgb(56, 63, 82);
constexpr Color kText = rgb(226, 228, 236);
constexpr Color kDim = rgb(130, 136, 150);
constexpr Color kFaint = rgb(74, 78, 90);
constexpr Color kAccent = rgb(72, 126, 236);
constexpr Color kGood = rgb(112, 208, 104);
constexpr Color kError = rgb(244, 110, 102);

constexpr double kTitleSize = 15;
constexpr double kRowSize = 12.5;
constexpr double kTextSize = 12;
constexpr double kSmallSize = 11;
constexpr double kInfoTitleSize = 16;
constexpr double kLineHeight = 17;
constexpr double kLabelWidth = 86;

// breaks after spaces and slashes, and inside a word too long for a line
std::vector<std::string> wrap(const Painter &p, const std::string &text, double width, double size,
                              size_t maxLines)
{
    std::vector<std::string> lines;
    auto push = [&](std::string l) {
        while (!l.empty() && l.back() == ' ')
            l.pop_back();
        lines.push_back(std::move(l));
    };
    std::istringstream paragraphs(text);
    std::string para;
    while (std::getline(paragraphs, para)) {
        std::vector<std::string> pieces;
        std::string cur;
        for (char ch : para) {
            cur += ch;
            if (ch == ' ' || ch == '/') {
                pieces.push_back(cur);
                cur.clear();
            }
        }
        if (!cur.empty())
            pieces.push_back(cur);
        std::string line;
        for (auto &piece : pieces) {
            if (p.textWidth(line + piece, size) <= width) {
                line += piece;
                continue;
            }
            if (!line.empty())
                push(line);
            std::string w = piece;
            while (p.textWidth(w, size) > width && w.size() > 1) {
                size_t cut = w.size();
                while (cut > 1 && p.textWidth(std::string_view(w).substr(0, cut), size) > width) {
                    --cut;
                    while (cut > 1 && ((unsigned char)w[cut] & 0xC0) == 0x80)
                        --cut;
                }
                push(w.substr(0, cut));
                w = w.substr(cut);
            }
            line = w;
        }
        push(line);
    }
    if (lines.size() > maxLines) {
        lines.resize(maxLines);
        lines.back() = p.fitted(lines.back() + "\xE2\x80\xA6", width, size);
    }
    return lines;
}

std::string dateText(uint64_t t)
{
    if (!t)
        return {};
    std::time_t tt = (std::time_t)t;
    std::tm tm{};
    localtime_r(&tt, &tm);
    char buf[32];
    std::strftime(buf, sizeof(buf), "%Y-%m-%d %H:%M", &tm);
    return buf;
}

std::string joined(const std::vector<std::string> &v, const char *sep = ", ")
{
    std::string s;
    for (auto &x : v)
        s += (s.empty() ? "" : sep) + x;
    return s;
}

void drawButton(Painter &p, const Rect &r, const std::string &label, bool enabled, bool primary)
{
    RectF b = r;
    p.fillRoundRect(b, 7, primary && enabled ? kAccent : kButton);
    p.text(b, label, enabled ? kText : kFaint, kTextSize);
}

void drawHeader(Painter &p, const PresetBrowserModel &m)
{
    using namespace preset_layout;
    RectF area{0, 0, kWidth, (double)list().y};
    PainterClip clip(p, area);
    p.fillRect(area, kBackground);
    p.text(RectF{16, 10, 120, 24}, "Presets", kText, kTitleSize, Align::Start);
    double nameX = 16 + p.textWidth("Presets", kTitleSize) + 12;
    double nameW = pathButton().x - 80 - nameX;
    p.text(RectF{nameX, 10, nameW, 24}, p.fitted(m.pluginName, nameW, kTextSize), kDim, kTextSize,
           Align::Start);

    p.text(RectF{(double)pathButton().x - 72, 12, 64, 28}, "group by", kDim, kSmallSize,
           Align::End);
    auto pr = pathButton(), cr = categoryButton();
    p.fillRoundRect(RectF{(double)pr.x, (double)pr.y, (double)(cr.right() - pr.x), (double)pr.h}, 7,
                    kButton);
    bool byPath = m.grouping == PresetGrouping::Path;
    p.fillRoundRect(RectF(byPath ? pr : cr).inset(2), 5, kButtonOn);
    p.text(RectF(pr), "Path", byPath ? kText : kDim, kTextSize);
    p.text(RectF(cr), "Category", byPath ? kDim : kText, kTextSize);

    drawButton(p, scanButton(), m.scanLabel, m.scanEnabled, false);
    RectF st = status();
    p.text(st, p.fitted(m.status, st.w, kSmallSize), kDim, kSmallSize, Align::Start);
}

void drawChevron(Painter &p, double x, double cy, bool open)
{
    if (open) {
        p.line(x, cy - 2, x + 4, cy + 2, kDim, 1.6);
        p.line(x + 4, cy + 2, x + 8, cy - 2, kDim, 1.6);
    } else {
        p.line(x + 2, cy - 4, x + 6, cy, kDim, 1.6);
        p.line(x + 6, cy, x + 2, cy + 4, kDim, 1.6);
    }
}

void drawList(Painter &p, const PresetBrowserModel &m)
{
    using namespace preset_layout;
    RectF l = list();
    PainterClip clip(p, l);
    p.fillRect(l, kBackground);
    p.fillRoundRect(l, 8, kPanel);

    RectF body = listBody();
    if (m.rows.empty()) {
        p.text(body, p.fitted(m.emptyText, body.w - 24, 13), kDim, 13);
        return;
    }
    {
        PainterClip rowsClip(p, body);
        int first = std::max(0, (int)std::floor(m.scroll / kRowHeight));
        for (int i = first; i < (int)m.rows.size(); ++i) {
            double y = body.y + i * kRowHeight - m.scroll;
            if (y >= body.bottom())
                break;
            auto &r = m.rows[(size_t)i];
            RectF row{body.x, y, body.w, (double)kRowHeight};
            double cy = row.cy();
            double x = body.x + 8 + r.depth * kIndent;
            if (r.group) {
                drawChevron(p, x, cy, r.expanded);
                auto count = std::to_string(r.count);
                double cw = p.textWidth(count, kSmallSize);
                double lw = row.right() - 12 - cw - (x + 16) - 8;
                p.text(RectF{x + 16, y, lw, (double)kRowHeight}, p.fitted(r.label, lw, kRowSize),
                       kText, kRowSize, Align::Start);
                p.text(RectF{row.right() - 12 - cw, y, cw, (double)kRowHeight}, count, kFaint,
                       kSmallSize, Align::End);
                continue;
            }
            bool selected = r.preset == m.selected;
            bool loaded = r.preset == m.loaded;
            if (selected)
                p.fillRoundRect(RectF{row.x + 2, row.y + 1, row.w - 4, row.h - 2}, 5, kRowSelected);
            if (loaded)
                p.fillCircle(x + 5, cy, 3, kGood);
            double lw = row.right() - 12 - (x + 16);
            p.text(RectF{x + 16, y, lw, (double)kRowHeight}, p.fitted(r.label, lw, kRowSize),
                   loaded && !selected ? kGood : kText, kRowSize, Align::Start);
        }
    }
    auto thumb = scrollThumb((int)m.rows.size(), m.scroll);
    if (!thumb.empty()) {
        p.fillRoundRect(scrollTrack(), 3, kTrack);
        p.fillRoundRect(thumb, 3, kThumb);
    }
}

void drawInfo(Painter &p, const PresetBrowserModel &m)
{
    using namespace preset_layout;
    RectF r = info();
    PainterClip clip(p, r);
    p.fillRect(r, kBackground);
    p.fillRoundRectGradient(r, 8, kPanelTop, kPanel);

    auto lb = loadButton();
    double x = r.x + 16, w = r.w - 32;
    double limit = lb.y - 30;
    if (m.title.empty()) {
        p.text(RectF{r.x, r.y, r.w, limit - r.y}, "select a preset", kFaint, 13);
    } else {
        double y = r.y + 14;
        for (auto &line : wrap(p, m.title, w, kInfoTitleSize, 2)) {
            p.text(RectF{x, y, w, 22}, line, kText, kInfoTitleSize, Align::Start);
            y += 22;
        }
        for (auto &line : wrap(p, m.subtitle, w, kSmallSize, 2)) {
            p.text(RectF{x, y, w, 16}, line, kDim, kSmallSize, Align::Start);
            y += 16;
        }
        y += 10;
        for (auto &f : m.fields) {
            if (y + kLineHeight > limit)
                break;
            p.text(RectF{x, y, kLabelWidth - 6, kLineHeight}, f.label, kDim, kSmallSize,
                   Align::Start);
            auto lines = wrap(p, f.value, w - kLabelWidth, kTextSize, 4);
            for (auto &line : lines) {
                if (y + kLineHeight > limit)
                    break;
                p.text(RectF{x + kLabelWidth, y, w - kLabelWidth, kLineHeight}, line, kText,
                       kTextSize, Align::Start);
                y += kLineHeight;
            }
            y += 5;
        }
        if (!m.description.empty() && y + 2 * kLineHeight <= limit) {
            y += 4;
            p.text(RectF{x, y, w, kLineHeight}, "Description", kDim, kSmallSize, Align::Start);
            y += kLineHeight + 2;
            size_t room = (size_t)std::max(1.0, std::floor((limit - y) / kLineHeight));
            for (auto &line : wrap(p, m.description, w, kTextSize, room)) {
                p.text(RectF{x, y, w, kLineHeight}, line, kText, kTextSize, Align::Start);
                y += kLineHeight;
            }
        }
    }
    if (!m.message.empty()) {
        RectF mr{x, (double)lb.y - 26, w, 16};
        p.text(mr, p.fitted(m.message, mr.w, kSmallSize), m.messageIsError ? kError : kGood,
               kSmallSize, Align::Start);
    }
    drawButton(p, lb, "Load", m.loadEnabled, true);
}
} // namespace

namespace preset_layout
{
Rect scanButton()
{
    return {kWidth - 16 - 96, 12, 96, 28};
}

Rect categoryButton()
{
    return {scanButton().x - 20 - 88, 12, 88, 28};
}

Rect pathButton()
{
    return {categoryButton().x - 64, 12, 64, 28};
}

Rect status()
{
    return {16, 46, kWidth - 32, 16};
}

Rect list()
{
    return {16, 70, 576, kHeight - 86};
}

Rect listBody()
{
    auto l = list();
    return {l.x + 4, l.y + 6, l.w - 20, l.h - 12};
}

Rect scrollTrack()
{
    auto l = list();
    return {l.right() - 13, l.y + 8, 6, l.h - 16};
}

double maxScroll(int rows)
{
    return std::max(0.0, (double)rows * kRowHeight - listBody().h);
}

Rect scrollThumb(int rows, double scroll)
{
    double content = (double)rows * kRowHeight;
    auto body = listBody();
    if (content <= body.h)
        return {};
    auto t = scrollTrack();
    int th = std::max(24, (int)(t.h * body.h / content));
    double max = maxScroll(rows);
    int ty = t.y + (int)std::lround((t.h - th) * std::clamp(scroll / max, 0.0, 1.0));
    return {t.x, ty, t.w, th};
}

Rect info()
{
    auto l = list();
    return {l.right() + 16, l.y, kWidth - 16 - (l.right() + 16), l.h};
}

Rect loadButton()
{
    auto i = info();
    return {i.right() - 16 - 112, i.bottom() - 16 - 32, 112, 32};
}

int rowAt(int y, double scroll, int rows)
{
    auto body = listBody();
    if (y < body.y || y >= body.bottom())
        return -1;
    int r = (int)std::floor((y - body.y + scroll) / kRowHeight);
    return r >= 0 && r < rows ? r : -1;
}
} // namespace preset_layout

void renderPresetBrowser(Canvas &c, const PresetBrowserModel &m, double scale, uint32_t regions)
{
    c.resetClip();
    Painter p(c, scale);
    if ((regions & kPresetAll) == kPresetAll)
        p.fill(kBackground);
    if (regions & kPresetHeader)
        drawHeader(p, m);
    if (regions & kPresetList)
        drawList(p, m);
    if (regions & kPresetInfo)
        drawInfo(p, m);
}

std::string presetAge(uint64_t then, uint64_t now)
{
    if (!then || now < then)
        return "at an unknown time";
    auto d = now - then;
    if (d < 60)
        return "just now";
    if (d < 3600)
        return std::to_string(d / 60) + " min ago";
    if (d < 86400)
        return std::to_string(d / 3600) + " h ago";
    auto days = d / 86400;
    return std::to_string(days) + (days == 1 ? " day ago" : " days ago");
}

PresetBrowserView::PresetBrowserView(Platform &platform, PluginInstance &instance,
                                     const clap_preset_discovery_factory_t *factory,
                                     std::string cacheDir, std::function<void()> onClosed)
    : platform_(platform), instance_(instance), factory_(factory), cacheDir_(std::move(cacheDir)),
      onClosed_(std::move(onClosed))
{}

PresetBrowserView::~PresetBrowserView()
{
    *alive_ = false;
    close();
}

bool PresetBrowserView::open(std::string &err)
{
    if (window_)
        return true;
    auto *desc = instance_.descriptor();
    if (!desc) {
        err = "no plugin";
        return false;
    }
    if (factory_ && !hasIndex_ &&
        presets::loadCache(cacheDir_, desc->id, desc->version ? desc->version : "", index_)) {
        hasIndex_ = true;
        fromCache_ = true;
    }
    rebuild();
    WindowSpec spec;
    spec.title = std::string(desc->name) + " \xE2\x80\x94 Presets";
    spec.width = preset_layout::kWidth;
    spec.height = preset_layout::kHeight;
    spec.highResolution = true;
    // a new window has a blank canvas
    paintedScale_ = 0;
    window_ = platform_.createCanvasWindow(spec, this);
    if (!window_) {
        err = "could not create the presets window";
        return false;
    }
    instance_.addObserver(this);
    observing_ = true;
    window_->show();
    invalidate(kPresetAll);
    return true;
}

void PresetBrowserView::close()
{
    stopScan();
    if (observing_) {
        instance_.removeObserver(this);
        observing_ = false;
    }
    window_.reset();
}

void PresetBrowserView::hide()
{
    draggingThumb_ = false;
    if (window_)
        window_->hide();
}

void PresetBrowserView::startScan()
{
    auto *desc = instance_.descriptor();
    if (!factory_ || !desc)
        return;
    if (scanning()) {
        progress_->cancel = true;
        return;
    }
    progress_ = std::make_unique<presets::Progress>();
    auto *progress = progress_.get();
    auto *factory = factory_;
    std::string id = desc->id, version = desc->version ? desc->version : "";
    auto alive = alive_;
    auto &loop = platform_.loop();
    scanThread_ = std::thread([this, alive, &loop, factory, id, version, progress] {
        auto result =
            std::make_shared<presets::Index>(presets::scan(factory, id, version, progress));
        loop.post([this, alive, result] {
            if (*alive)
                scanFinished(std::move(*result));
        });
    });
    progressTimer_ = loop.addTimer(100, [this] { invalidate(kPresetHeader | kPresetList); });
    message_.clear();
    invalidate(kPresetAll);
}

void PresetBrowserView::stopScan()
{
    if (progressTimer_) {
        platform_.loop().removeTimer(progressTimer_);
        progressTimer_ = 0;
    }
    if (scanThread_.joinable()) {
        progress_->cancel = true;
        scanThread_.join();
    }
}

void PresetBrowserView::scanFinished(presets::Index index)
{
    if (scanThread_.joinable())
        scanThread_.join();
    if (progressTimer_) {
        platform_.loop().removeTimer(progressTimer_);
        progressTimer_ = 0;
    }
    if (index.cancelled) {
        message_ = "scan cancelled";
        messageIsError_ = true;
        invalidate(kPresetAll);
        return;
    }
    // indices change, so find the selection again by where it loads from
    const presets::Preset *sel = selected_ >= 0 ? &index_.presets[(size_t)selected_] : nullptr;
    const presets::Preset *ld = loaded_ >= 0 ? &index_.presets[(size_t)loaded_] : nullptr;
    auto find = [&](const presets::Preset *p) {
        if (!p)
            return -1;
        for (size_t i = 0; i < index.presets.size(); ++i)
            if (presets::sameLocation(index.presets[i], p->kind, p->location, p->loadKey))
                return (int)i;
        return -1;
    };
    selected_ = find(sel);
    loaded_ = find(ld);
    index_ = std::move(index);
    hasIndex_ = true;
    fromCache_ = false;
    std::string err;
    if (!presets::saveCache(cacheDir_, index_, err)) {
        message_ = "could not save the cache: " + err;
        messageIsError_ = true;
    }
    std::printf("presets: scanned %zu presets, %zu errors\n", index_.presets.size(),
                index_.errors.size());
    std::fflush(stdout);
    rebuild();
}

void PresetBrowserView::rebuild()
{
    tree_.build(index_, tree_.grouping());
    setScroll(scroll_);
    invalidate(kPresetAll);
}

void PresetBrowserView::setGrouping(PresetGrouping g)
{
    if (g == tree_.grouping())
        return;
    tree_.build(index_, g);
    scroll_ = 0;
    if (selected_ >= 0)
        scrollTo(tree_.reveal(selected_));
    invalidate(kPresetAll);
}

void PresetBrowserView::setScroll(double s)
{
    s = std::clamp(s, 0.0, preset_layout::maxScroll((int)tree_.rows().size()));
    if (s == scroll_)
        return;
    scroll_ = s;
    invalidate(kPresetList);
}

void PresetBrowserView::scrollTo(int row)
{
    if (row < 0)
        return;
    double top = (double)row * preset_layout::kRowHeight;
    double h = preset_layout::listBody().h;
    if (top < scroll_)
        setScroll(top);
    else if (top + preset_layout::kRowHeight > scroll_ + h)
        setScroll(top + preset_layout::kRowHeight - h);
    invalidate(kPresetList);
}

void PresetBrowserView::select(int preset)
{
    if (preset == selected_)
        return;
    selected_ = preset;
    message_.clear();
    invalidate(kPresetList | kPresetInfo);
}

bool PresetBrowserView::loadSelected()
{
    if (selected_ < 0 || selected_ >= (int)index_.presets.size())
        return false;
    if (!instance_.presetLoad()) {
        message_ = "the plugin has no preset-load extension";
        messageIsError_ = true;
        invalidate(kPresetInfo);
        return false;
    }
    auto &p = index_.presets[(size_t)selected_];
    loading_ = true;
    loadAnswered_ = false;
    bool plugin = p.kind == CLAP_PRESET_DISCOVERY_LOCATION_PLUGIN;
    bool ok = instance_.loadPreset(p.kind, plugin ? nullptr : p.location.c_str(),
                                   p.hasLoadKey ? p.loadKey.c_str() : nullptr);
    loading_ = false;
    if (!loadAnswered_) {
        if (ok) {
            loaded_ = selected_;
            message_ = "loaded";
            messageIsError_ = false;
        } else {
            message_ = "the plugin could not load it";
            messageIsError_ = true;
        }
    }
    std::printf("preset: %s \"%s\"\n", ok ? "loaded" : "failed to load", p.name.c_str());
    std::fflush(stdout);
    invalidate(kPresetList | kPresetInfo);
    return ok;
}

int PresetBrowserView::findPreset(uint32_t kind, const std::string &location,
                                  const std::string &loadKey) const
{
    for (size_t i = 0; i < index_.presets.size(); ++i)
        if (presets::sameLocation(index_.presets[i], kind, location, loadKey))
            return (int)i;
    return -1;
}

void PresetBrowserView::presetLoaded(uint32_t kind, const std::string &location,
                                     const std::string &loadKey)
{
    bool ours = loading_;
    if (ours)
        loadAnswered_ = true;
    int i = findPreset(kind, location, loadKey);
    if (i >= 0) {
        loaded_ = i;
        if (!ours) {
            // the plugin's own browser loaded it, so follow along
            selected_ = i;
            scrollTo(tree_.reveal(i));
        }
        message_ = "loaded";
        messageIsError_ = false;
    } else {
        loaded_ = -1;
        message_ = "the plugin loaded a preset this list does not have";
        messageIsError_ = false;
    }
    invalidate(kPresetList | kPresetInfo);
}

void PresetBrowserView::presetLoadFailed(uint32_t kind, const std::string &location,
                                         const std::string &loadKey, int32_t osError,
                                         const std::string &message)
{
    if (loading_)
        loadAnswered_ = true;
    message_ = "load failed: " + (message.empty() ? std::string("no reason given") : message);
    if (osError)
        message_ += " (os error " + std::to_string(osError) + ")";
    messageIsError_ = true;
    invalidate(kPresetInfo);
}

PresetBrowserModel PresetBrowserView::model() const
{
    PresetBrowserModel m;
    auto *desc = instance_.descriptor();
    m.pluginName = desc ? desc->name : "";
    m.grouping = tree_.grouping();
    m.rows = tree_.rows();
    m.scroll = scroll_;
    m.selected = selected_;
    m.loaded = loaded_;
    m.scanEnabled = factory_ != nullptr;
    m.scanLabel = scanning() ? "Cancel" : hasIndex_ ? "Rescan" : "Scan";

    if (!factory_) {
        m.status = "this plugin has no preset discovery factory";
        m.emptyText = "No presets to browse: the plugin has no preset discovery factory.";
    } else if (scanning()) {
        m.status = "scanning\xE2\x80\xA6 " + std::to_string(progress_->files.load()) +
                   " files read, " + std::to_string(progress_->presets.load()) + " presets found";
        m.emptyText = "Scanning\xE2\x80\xA6";
    } else if (!hasIndex_) {
        m.status = "not scanned yet";
        m.emptyText = "Not scanned yet. Press Scan to find this plugin's presets.";
    } else {
        auto now = (uint64_t)std::time(nullptr);
        m.status = std::to_string(index_.presets.size()) + " presets from " +
                   std::to_string(index_.providers.size()) +
                   (index_.providers.size() == 1 ? " provider" : " providers") + ", scanned " +
                   presetAge(index_.scannedAt, now) + (fromCache_ ? " (cached)" : "");
        if (!index_.errors.empty())
            m.status += ", " + std::to_string(index_.errors.size()) + " errors";
        m.emptyText = "The scan found no presets for this plugin.";
    }

    if (selected_ >= 0 && selected_ < (int)index_.presets.size()) {
        auto &p = index_.presets[(size_t)selected_];
        m.title = presets::displayName(p);
        auto dirs = presets::folders(p);
        dirs.insert(dirs.begin(), p.locationName);
        m.subtitle = joined(dirs, " / ");
        auto add = [&](const char *label, const std::string &value) {
            if (!value.empty())
                m.fields.push_back({label, value});
        };
        if (p.kind == CLAP_PRESET_DISCOVERY_LOCATION_FILE)
            add("File", p.location);
        else
            add("Location", "inside the plugin");
        if (p.hasLoadKey)
            add("Load key", p.loadKey);
        add("Flags", presets::flagNames(p.flags));
        add("Creators", joined(p.creators));
        add("Features", joined(p.features));
        for (auto &[k, v] : p.extra)
            if (!v.empty())
                m.fields.push_back({k, v});
        if (!p.soundpack.empty()) {
            std::string pack = p.soundpack;
            for (auto &s : index_.soundpacks)
                if (s.id == p.soundpack && !s.name.empty())
                    pack = s.name;
            add("Soundpack", pack);
        }
        add("Created", dateText(p.created));
        add("Modified", dateText(p.modified));
        std::string provider = p.provider;
        for (auto &pr : index_.providers)
            if (pr.id == p.provider && !pr.name.empty())
                provider = pr.name;
        add("Provider", provider);
        m.description = p.description;
        m.loadEnabled = instance_.presetLoad() != nullptr;
    }
    m.message = message_;
    m.messageIsError = messageIsError_;
    return m;
}

void PresetBrowserView::invalidate(uint32_t regions)
{
    dirty_ |= regions;
    if (window_)
        window_->invalidate();
}

void PresetBrowserView::paint(Canvas &canvas, double scale)
{
    bool whole = scale != paintedScale_ || canvas.width() != paintedWidth_ ||
                 canvas.height() != paintedHeight_;
    uint32_t regions = whole ? (uint32_t)kPresetAll : dirty_;
    dirty_ = 0;
    if (regions)
        renderPresetBrowser(canvas, model(), scale, regions);
    paintedScale_ = scale;
    paintedWidth_ = canvas.width();
    paintedHeight_ = canvas.height();
}

void PresetBrowserView::onMouseDown(int x, int y, MouseButton button, uint32_t, int clicks)
{
    using namespace preset_layout;
    if (button != MouseButton::Left)
        return;
    if (scanButton().contains(x, y)) {
        startScan();
        return;
    }
    if (pathButton().contains(x, y)) {
        setGrouping(PresetGrouping::Path);
        return;
    }
    if (categoryButton().contains(x, y)) {
        setGrouping(PresetGrouping::Category);
        return;
    }
    if (loadButton().contains(x, y)) {
        loadSelected();
        return;
    }
    int rows = (int)tree_.rows().size();
    auto thumb = scrollThumb(rows, scroll_);
    if (!thumb.empty() && thumb.contains(x, y)) {
        draggingThumb_ = true;
        dragStartY_ = y;
        dragStartScroll_ = scroll_;
        return;
    }
    if (!thumb.empty() && scrollTrack().contains(x, y)) {
        double page = listBody().h - kRowHeight;
        setScroll(scroll_ + (y < thumb.y ? -page : page));
        return;
    }
    int r = rowAt(y, scroll_, rows);
    if (r < 0)
        return;
    auto row = tree_.rows()[(size_t)r];
    if (row.group) {
        // the first click of a double click already toggled it
        if (clicks < 2) {
            tree_.toggle(row.key);
            setScroll(scroll_);
            invalidate(kPresetList);
        }
        return;
    }
    select(row.preset);
    if (clicks >= 2)
        loadSelected();
}

void PresetBrowserView::onMouseUp(int, int, MouseButton button, uint32_t)
{
    if (button == MouseButton::Left)
        draggingThumb_ = false;
}

void PresetBrowserView::onMouseMove(int, int y, uint32_t)
{
    using namespace preset_layout;
    if (!draggingThumb_)
        return;
    int rows = (int)tree_.rows().size();
    auto thumb = scrollThumb(rows, scroll_);
    double travel = scrollTrack().h - thumb.h;
    if (travel <= 0)
        return;
    setScroll(dragStartScroll_ + (y - dragStartY_) * maxScroll(rows) / travel);
}

void PresetBrowserView::onWheel(int x, int y, double dy, uint32_t)
{
    if (!preset_layout::list().contains(x, y))
        return;
    setScroll(scroll_ - dy * preset_layout::kRowHeight * 2);
}

void PresetBrowserView::onCloseRequested()
{
    hide();
    if (onClosed_)
        onClosed_();
}

} // namespace deh
