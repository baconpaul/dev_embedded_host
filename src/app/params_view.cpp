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

#include "params_view.h"

#include "palette.h"
#include "report.h"
#include "text.h"

#include "canvas/painter.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace deh
{

namespace
{
using namespace palette;

constexpr Color kRowSelected = rgb(46, 54, 74);
constexpr Color kTrack = rgb(36, 39, 48);
constexpr Color kThumb = rgb(78, 84, 100);
constexpr Color kFaint = rgb(74, 78, 90);
constexpr Color kAccent = rgb(72, 126, 236);
constexpr Color kGood = rgb(112, 208, 104);
constexpr Color kError = rgb(244, 110, 102);
constexpr Color kField = rgb(18, 20, 25);
constexpr Color kFieldEdge = rgb(56, 61, 74);
constexpr Color kKnobLight = rgb(74, 79, 94);
constexpr Color kKnobDark = rgb(40, 43, 52);
constexpr Color kKnobEdge = rgb(86, 92, 108);

constexpr double kTitleSize = 15;
constexpr double kRowSize = 12.5;
constexpr double kTextSize = 12;
constexpr double kSmallSize = 11;
constexpr double kInfoTitleSize = 16;
constexpr double kValueSize = 15;
constexpr double kLineHeight = 17;
constexpr double kLabelWidth = 70;
constexpr double kThumbRadius = 9;

constexpr double kFineFactor = 10;
// past this the ticks run together
constexpr int kMaxDetents = 25;

void drawButton(Painter &p, const Rect &r, const std::string &label, bool enabled)
{
    RectF b = r;
    p.fillRoundRect(b, 7, kButton);
    p.text(b, label, enabled ? kText : kFaint, kTextSize);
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

void drawHeader(Painter &p, const ParamViewModel &m)
{
    using namespace param_layout;
    RectF area{0, 0, kWidth, (double)list().y};
    PainterClip clip(p, area);
    p.fillRect(area, kBackground);
    p.text(RectF{16, 10, 120, 24}, "Params", kText, kTitleSize, Align::Start);
    double nameX = 16 + p.textWidth("Params", kTitleSize) + 12;
    double nameW = openAllButton().x - 16 - nameX;
    p.text(RectF{nameX, 10, nameW, 24}, p.fitted(m.pluginName, nameW, kTextSize), kDim, kTextSize,
           Align::Start);
    bool any = !m.rows.empty();
    drawButton(p, openAllButton(), "Open all", any);
    drawButton(p, closeAllButton(), "Close all", any);
    RectF st = status();
    p.text(st, p.fitted(m.status, st.w, kSmallSize), kDim, kSmallSize, Align::Start);
}

void drawList(Painter &p, const ParamViewModel &m)
{
    using namespace param_layout;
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
            auto &lr = m.rows[(size_t)i];
            auto &r = lr.row;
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
            bool selected = r.param == m.selected;
            if (selected)
                p.fillRoundRect(RectF{row.x + 2, row.y + 1, row.w - 4, row.h - 2}, 5, kRowSelected);
            double right = row.right() - 12;
            double vw = std::min(p.textWidth(lr.value, kTextSize), (right - x) * 0.4);
            p.text(RectF{right - vw, y, vw, (double)kRowHeight}, p.fitted(lr.value, vw, kTextSize),
                   selected ? kText : kDim, kTextSize, Align::End);
            double lw = right - vw - 12 - (x + 16);
            p.text(RectF{x + 16, y, lw, (double)kRowHeight}, p.fitted(r.label, lw, kRowSize),
                   lr.hidden ? kFaint : kText, kRowSize, Align::Start);
        }
    }
    auto thumb = scrollThumb((int)m.rows.size(), m.scroll);
    if (!thumb.empty()) {
        p.fillRoundRect(scrollTrack(), 3, kTrack);
        p.fillRoundRect(thumb, 3, kThumb);
    }
}

void drawSlider(Painter &p, const ParamViewModel &m)
{
    using namespace param_layout;
    RectF t = sliderTrack();
    double cy = t.cy();
    double n = std::clamp(m.normalised, 0.0, 1.0);
    auto lit = m.editable ? kAccent : mix(kAccent, kTrack, 160);
    p.fillRoundRect(RectF{t.x, cy - 3, t.w, 6}, 3, kTrack);
    if (n > 0)
        p.fillRoundRect(RectF{t.x, cy - 3, t.w * n, 6}, 3, lit);
    if (m.detents > 1) {
        int at = (int)std::lround(n * (m.detents - 1));
        for (int i = 0; i < m.detents; ++i) {
            double dx = t.x + t.w * i / (m.detents - 1);
            p.line(dx, cy + kThumbRadius + 2, dx, cy + kThumbRadius + 5, i == at ? lit : kKnobEdge,
                   1.5);
        }
    }
    double tx = t.x + t.w * n;
    if (m.editable)
        p.fillCircleShaded(tx, cy, kThumbRadius, kKnobLight, kKnobDark);
    else
        p.fillCircle(tx, cy, kThumbRadius, kKnobDark);
    p.strokeCircle(tx, cy, kThumbRadius, m.dragging ? kAccent : kKnobEdge, m.dragging ? 1.5 : 1);
}

void drawTextField(Painter &p, const ParamViewModel &m)
{
    RectF f = param_layout::textField();
    p.fillRoundRect(f, 6, kField);
    p.strokeRoundRect(f, 6, m.typing ? kAccent : kFieldEdge, m.typing ? 1.5 : 1);
    RectF in{f.x + 10, f.y, f.w - 20, f.h};
    if (!m.typing) {
        const char *hint = !m.editable  ? "read only"
                           : !m.canType ? "the plugin does not convert text"
                                        : "click or return to type a value";
        p.text(in, p.fitted(hint, in.w, kSmallSize), kFaint, kSmallSize, Align::Start);
        return;
    }
    // keep the end, where typing happens, in view
    std::string shown = m.typed;
    while (!shown.empty() && p.textWidth(shown, kTextSize) > in.w - 4) {
        size_t cut = 1;
        while (cut < shown.size() && ((unsigned char)shown[cut] & 0xC0) == 0x80)
            ++cut;
        shown.erase(0, cut);
    }
    double w = p.textWidth(shown, kTextSize);
    if (m.typedSelected && !shown.empty())
        p.fillRoundRect(RectF{in.x - 2, f.cy() - 10, w + 4, 20}, 3, kRowSelected);
    p.text(in, shown, kText, kTextSize, Align::Start);
    if (!m.typedSelected)
        p.line(in.x + w + 1, f.cy() - 8, in.x + w + 1, f.cy() + 8, kText, 1.2);
}

void drawInfo(Painter &p, const ParamViewModel &m)
{
    using namespace param_layout;
    RectF r = info();
    PainterClip clip(p, r);
    p.fillRect(r, kBackground);
    p.fillRoundRectGradient(r, 8, kPanelTop, kPanel);

    RectF s = slider();
    RectF valueBox{s.x, s.y - 28, s.w, 22};
    RectF messageBox{s.x, valueBox.y - 22, s.w, 16};
    double x = r.x + 16, w = r.w - 32;
    double limit = messageBox.y - 6;
    if (m.title.empty()) {
        p.text(RectF{r.x, r.y, r.w, limit - r.y}, "select a param", kFaint, 13);
        return;
    }
    double y = r.y + 14;
    for (auto &line : p.wrap(m.title, w, kInfoTitleSize, 2)) {
        p.text(RectF{x, y, w, 22}, line, kText, kInfoTitleSize, Align::Start);
        y += 22;
    }
    for (auto &line : p.wrap(m.subtitle, w, kSmallSize, 2)) {
        p.text(RectF{x, y, w, 16}, line, kDim, kSmallSize, Align::Start);
        y += 16;
    }
    y += 10;
    for (auto &f : m.fields) {
        if (y + kLineHeight > limit)
            break;
        p.text(RectF{x, y, kLabelWidth - 6, kLineHeight}, f.label, kDim, kSmallSize, Align::Start);
        for (auto &line : p.wrap(f.value, w - kLabelWidth, kTextSize, 3)) {
            if (y + kLineHeight > limit)
                break;
            p.text(RectF{x + kLabelWidth, y, w - kLabelWidth, kLineHeight}, line, kText, kTextSize,
                   Align::Start);
            y += kLineHeight;
        }
        y += 5;
    }
    if (!m.message.empty())
        p.text(messageBox, p.fitted(m.message, messageBox.w, kSmallSize),
               m.messageIsError ? kError : kGood, kSmallSize, Align::Start);
    p.text(valueBox, p.fitted(m.value, valueBox.w, kValueSize), m.dragging ? kAccent : kText,
           kValueSize, Align::Start);
    drawSlider(p, m);
    drawTextField(p, m);
    drawButton(p, defaultButton(), "Default", m.editable);
}

std::string number(double v)
{
    char buf[32];
    std::snprintf(buf, sizeof(buf), "%g", v);
    return buf;
}
} // namespace

namespace param_layout
{
Rect closeAllButton()
{
    return {kWidth - 16 - 88, 12, 88, 28};
}

Rect openAllButton()
{
    return {closeAllButton().x - 8 - 88, 12, 88, 28};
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

Rect defaultButton()
{
    auto i = info();
    return {i.right() - 16 - 96, i.bottom() - 16 - 32, 96, 32};
}

Rect textField()
{
    auto i = info();
    auto d = defaultButton();
    return {i.x + 16, d.y, d.x - 12 - (i.x + 16), d.h};
}

Rect slider()
{
    auto i = info();
    return {i.x + 16, defaultButton().y - 14 - 28, i.w - 32, 28};
}

Rect sliderTrack()
{
    auto s = slider();
    int pad = (int)kThumbRadius + 1;
    return {s.x + pad, s.y, s.w - 2 * pad, s.h};
}

int rowAt(int x, int y, double scroll, int rows)
{
    auto body = listBody();
    if (!body.contains(x, y))
        return -1;
    int r = (int)std::floor((y - body.y + scroll) / kRowHeight);
    return r >= 0 && r < rows ? r : -1;
}
} // namespace param_layout

void renderParams(Canvas &c, const ParamViewModel &m, double scale, uint32_t regions)
{
    c.resetClip();
    Painter p(c, scale);
    if ((regions & kParamAll) == kParamAll)
        p.fill(kBackground);
    if (regions & kParamHeader)
        drawHeader(p, m);
    if (regions & kParamList)
        drawList(p, m);
    if (regions & kParamInfo)
        drawInfo(p, m);
}

double paramSliderValue(const ParamRange &r, double t)
{
    if (r.max <= r.min)
        return r.min;
    double v = r.min + std::clamp(t, 0.0, 1.0) * (r.max - r.min);
    if (r.stepped)
        v = std::clamp(std::round(v), std::ceil(r.min), std::floor(r.max));
    return v;
}

double paramSliderDrag(const ParamRange &r, double start, double dxPixels, double width, bool fine)
{
    if (r.max <= r.min || width <= 0)
        return r.min;
    double t = (start - r.min) / (r.max - r.min) + dxPixels / width / (fine ? kFineFactor : 1);
    return paramSliderValue(r, t);
}

ParamsView::ParamsView(Platform &platform, PluginInstance &instance, std::function<void()> onClosed)
    : CanvasView(platform, instance, std::move(onClosed), "Params")
{}

ParamsView::~ParamsView()
{
    close();
}

bool ParamsView::open(std::string &err)
{
    if (window_)
        return true;
    if (!plugin()) {
        err = "no plugin";
        return false;
    }
    readParams();
    if (!openWindow(param_layout::kWidth, param_layout::kHeight, err))
        return false;
    instance_.addObserver(this);
    observing_ = true;
    window_->show();
    invalidate(kParamAll);
    return true;
}

void ParamsView::close()
{
    endDrag();
    stopTyping();
    if (observing_) {
        instance_.removeObserver(this);
        observing_ = false;
    }
    closeWindow();
}

void ParamsView::hide()
{
    endDrag();
    stopTyping();
    draggingThumb_ = false;
    CanvasView::hide();
}

void ParamsView::readParams()
{
    clap_id keep = selected_ >= 0 ? params_[(size_t)selected_].info.id : CLAP_INVALID_ID;
    endDrag();
    stopTyping();
    params_.clear();
    indexOf_.clear();
    selected_ = -1;
    std::vector<std::string> names, modules;
    if (auto *ext = instance_.params()) {
        uint32_t n = ext->count(plugin());
        for (uint32_t i = 0; i < n; ++i) {
            Param p;
            if (!ext->get_info(plugin(), i, &p.info))
                continue;
            p.value = p.info.default_value;
            indexOf_[p.info.id] = (int)params_.size();
            names.push_back(fixedString(p.info.name));
            modules.push_back(fixedString(p.info.module));
            params_.push_back(p);
        }
    }
    tree_.build(names, modules);
    if (auto it = indexOf_.find(keep); keep != CLAP_INVALID_ID && it != indexOf_.end())
        selected_ = it->second;
    readValues();
    setScroll(scroll_);
    invalidate(kParamAll);
}

void ParamsView::readValues()
{
    auto *ext = instance_.params();
    for (auto &p : params_) {
        double v = 0;
        if (ext && ext->get_value(plugin(), p.info.id, &v))
            p.value = v;
    }
    invalidate(kParamList | kParamInfo);
}

ParamRange ParamsView::range(const Param &p) const
{
    return {p.info.min_value, p.info.max_value, (p.info.flags & CLAP_PARAM_IS_STEPPED) != 0};
}

bool ParamsView::editable(int param) const
{
    return param >= 0 && param < (int)params_.size() &&
           !(params_[(size_t)param].info.flags & CLAP_PARAM_IS_READONLY);
}

std::string ParamsView::valueText(const Param &p, double value) const
{
    auto *ext = instance_.params();
    char text[256] = {};
    if (!ext || !ext->value_to_text(plugin(), p.info.id, value, text, sizeof(text)) || !text[0])
        std::snprintf(text, sizeof(text), "%.3f", value);
    return fixedString(text);
}

bool ParamsView::canType(const Param &p) const
{
    auto *ext = instance_.params();
    if (!ext || !ext->text_to_value)
        return false;
    char text[256] = {};
    if (!ext->value_to_text ||
        !ext->value_to_text(plugin(), p.info.id, p.value, text, sizeof(text)))
        return false;
    // a plugin which reads back its own text supports typing
    double v = 0;
    return ext->text_to_value(plugin(), p.info.id, fixedString(text).c_str(), &v);
}

ParamViewModel ParamsView::model() const
{
    ParamViewModel m;
    auto *desc = instance_.descriptor();
    m.pluginName = desc ? desc->name : "";
    m.scroll = scroll_;
    m.selected = selected_;

    int hidden = 0;
    for (auto &p : params_)
        hidden += (p.info.flags & CLAP_PARAM_IS_HIDDEN) != 0;
    if (!instance_.params()) {
        m.status = "this plugin has no params extension";
        m.emptyText = "No params: the plugin does not offer clap.params.";
    } else {
        int mods = tree_.groupCount();
        m.status = std::to_string(params_.size()) + (params_.size() == 1 ? " param" : " params") +
                   " in " + std::to_string(mods) + (mods == 1 ? " module" : " modules");
        if (hidden)
            m.status += ", " + std::to_string(hidden) + " hidden";
        m.emptyText = "The plugin reports no params.";
    }

    auto &rows = tree_.rows();
    int first = (int)std::floor(scroll_ / param_layout::kRowHeight);
    int last = first + param_layout::listBody().h / param_layout::kRowHeight + 1;
    m.rows.reserve(rows.size());
    for (int i = 0; i < (int)rows.size(); ++i) {
        ParamListRow lr;
        lr.row = rows[(size_t)i];
        if (lr.row.param >= 0) {
            auto &p = params_[(size_t)lr.row.param];
            lr.hidden = (p.info.flags & CLAP_PARAM_IS_HIDDEN) != 0;
            if (i >= first && i <= last)
                lr.value = valueText(p, p.value);
        }
        m.rows.push_back(std::move(lr));
    }

    if (selected_ >= 0 && selected_ < (int)params_.size()) {
        auto &p = params_[(size_t)selected_];
        auto r = range(p);
        m.title = fixedString(p.info.name);
        auto module = fixedString(p.info.module);
        m.subtitle = module.empty() ? "no module" : module;
        auto withText = [&](double v) {
            auto t = valueText(p, v), n = number(v);
            return t == n ? n : t + "  (" + n + ")";
        };
        m.fields.push_back({"Id", std::to_string(p.info.id)});
        m.fields.push_back({"Min", withText(r.min)});
        m.fields.push_back({"Max", withText(r.max)});
        m.fields.push_back({"Default", withText(p.info.default_value)});
        m.fields.push_back({"Value", number(p.value)});
        auto flags = paramFlags(p.info.flags);
        m.fields.push_back({"Flags", flags.empty() ? "none" : flags});
        m.value = valueText(p, p.value);
        m.normalised = remoteNormalised(r, p.value);
        if (r.stepped && r.max > r.min) {
            int n = (int)std::round(r.max - r.min) + 1;
            m.detents = n <= kMaxDetents ? n : 0;
        }
        m.editable = editable(selected_);
        m.canType = canType(p);
    }
    m.typing = typing_;
    m.typed = typed_;
    m.typedSelected = typedSelected_;
    m.dragging = dragging_;
    m.message = message_;
    m.messageIsError = messageIsError_;
    return m;
}

void ParamsView::invalidate(uint32_t regions)
{
    dirty_ |= regions;
    invalidateWindow();
}

void ParamsView::paint(Canvas &canvas, double scale)
{
    uint32_t regions = canvasChanged(canvas, scale) ? (uint32_t)kParamAll : dirty_;
    dirty_ = 0;
    if (regions)
        renderParams(canvas, model(), scale, regions);
}

void ParamsView::setScroll(double s)
{
    s = std::clamp(s, 0.0, param_layout::maxScroll((int)tree_.rows().size()));
    if (s == scroll_)
        return;
    scroll_ = s;
    invalidate(kParamList);
}

void ParamsView::scrollTo(int row)
{
    if (row < 0)
        return;
    double top = (double)row * param_layout::kRowHeight;
    double h = param_layout::listBody().h;
    if (top < scroll_)
        setScroll(top);
    else if (top + param_layout::kRowHeight > scroll_ + h)
        setScroll(top + param_layout::kRowHeight - h);
    invalidate(kParamList);
}

void ParamsView::select(int param)
{
    if (param < 0 || param >= (int)params_.size() || param == selected_)
        return;
    endDrag();
    stopTyping();
    selected_ = param;
    message_.clear();
    scrollTo(tree_.reveal(param));
    invalidate(kParamList | kParamInfo);
}

void ParamsView::setAllOpen(bool open)
{
    tree_.setAllOpen(open);
    setScroll(scroll_);
    invalidate(kParamList);
}

void ParamsView::moveSelection(int delta)
{
    auto &rows = tree_.rows();
    int at = selected_ >= 0 ? tree_.rowOf(selected_) : -1;
    if (at < 0)
        at = delta > 0 ? -1 : (int)rows.size();
    for (int i = at + delta; i >= 0 && i < (int)rows.size(); i += delta)
        if (rows[(size_t)i].param >= 0) {
            select(rows[(size_t)i].param);
            return;
        }
}

bool ParamsView::setValue(double value)
{
    if (!editable(selected_))
        return false;
    auto &p = params_[(size_t)selected_];
    auto r = range(p);
    value = std::clamp(value, r.min, r.max);
    if (r.stepped)
        value = paramSliderValue(r, r.max > r.min ? (value - r.min) / (r.max - r.min) : 0);
    if (value == p.value)
        return true;
    // a full queue drops the edit, so the view keeps what the plugin has
    if (!instance_.setParamValue(p.info.id, value))
        return false;
    p.value = value;
    invalidate(kParamList | kParamInfo);
    return true;
}

bool ParamsView::setValueFromText(const std::string &text)
{
    auto *ext = instance_.params();
    if (!editable(selected_) || !ext || !ext->text_to_value)
        return false;
    auto &p = params_[(size_t)selected_];
    double v = 0;
    if (!ext->text_to_value(plugin(), p.info.id, text.c_str(), &v) || !std::isfinite(v)) {
        message_ = "the plugin could not read \"" + text + "\"";
        messageIsError_ = true;
        invalidate(kParamInfo);
        return false;
    }
    message_.clear();
    invalidate(kParamInfo);
    return setValue(v);
}

void ParamsView::startTyping()
{
    if (typing_ || !editable(selected_) || !canType(params_[(size_t)selected_]))
        return;
    auto &p = params_[(size_t)selected_];
    typing_ = true;
    typed_ = valueText(p, p.value);
    typedSelected_ = true;
    message_.clear();
    invalidate(kParamInfo);
}

void ParamsView::stopTyping()
{
    if (!typing_)
        return;
    typing_ = false;
    typed_.clear();
    typedSelected_ = false;
    invalidate(kParamInfo);
}

void ParamsView::typeKey(KeyCode key, uint32_t mods)
{
    switch (key) {
    case KeyCode::Return:
        if (setValueFromText(typed_))
            stopTyping();
        return;
    case KeyCode::Escape:
        stopTyping();
        return;
    case KeyCode::Backspace:
        if (typedSelected_)
            typed_.clear();
        else if (!typed_.empty()) {
            // a whole utf-8 character
            size_t cut = typed_.size() - 1;
            while (cut > 0 && ((unsigned char)typed_[cut] & 0xC0) == 0x80)
                --cut;
            typed_.erase(cut);
        }
        typedSelected_ = false;
        invalidate(kParamInfo);
        return;
    default:
        break;
    }
    if (mods & (kModControl | kModCommand))
        return;
    char c = keyChar(key, (mods & kModShift) != 0);
    if (!c)
        return;
    if (typedSelected_)
        typed_.clear();
    typed_ += c;
    typedSelected_ = false;
    invalidate(kParamInfo);
}

void ParamsView::endDrag()
{
    if (dragging_)
        invalidate(kParamInfo);
    dragging_ = false;
}

void ParamsView::onMouseDown(int x, int y, MouseButton button, uint32_t mods, int clicks)
{
    using namespace param_layout;
    if (button != MouseButton::Left)
        return;
    bool inField = textField().contains(x, y);
    if (typing_ && !inField)
        stopTyping();
    if (openAllButton().contains(x, y)) {
        setAllOpen(true);
        return;
    }
    if (closeAllButton().contains(x, y)) {
        setAllOpen(false);
        return;
    }
    if (selected_ >= 0) {
        auto &p = params_[(size_t)selected_];
        if (defaultButton().contains(x, y)) {
            setValue(p.info.default_value);
            return;
        }
        if (inField) {
            startTyping();
            return;
        }
        if (slider().contains(x, y)) {
            if (!editable(selected_))
                return;
            if (clicks >= 2) {
                setValue(p.info.default_value);
                return;
            }
            auto t = sliderTrack();
            dragging_ = true;
            dragFine_ = (mods & kModShift) != 0;
            // a plain click jumps there; a fine one only nudges from where it is
            if (!dragFine_)
                setValue(paramSliderValue(range(p), (double)(x - t.x) / t.w));
            dragStart_ = p.value;
            dragStartX_ = x;
            invalidate(kParamInfo);
            return;
        }
    }
    int rows = (int)tree_.rows().size();
    auto thumb = scrollThumb(rows, scroll_);
    if (!thumb.empty() && thumb.contains(x, y)) {
        draggingThumb_ = true;
        thumbStartY_ = y;
        thumbStartScroll_ = scroll_;
        return;
    }
    if (!thumb.empty() && scrollTrack().contains(x, y)) {
        double page = listBody().h - kRowHeight;
        setScroll(scroll_ + (y < thumb.y ? -page : page));
        return;
    }
    int r = rowAt(x, y, scroll_, rows);
    if (r < 0)
        return;
    auto row = tree_.rows()[(size_t)r];
    if (row.group) {
        // the first click of a double click already toggled it
        if (clicks < 2) {
            tree_.toggle(row.key);
            setScroll(scroll_);
            invalidate(kParamList);
        }
        return;
    }
    select(row.param);
}

void ParamsView::onMouseUp(int, int, MouseButton button, uint32_t)
{
    if (button != MouseButton::Left)
        return;
    draggingThumb_ = false;
    endDrag();
}

void ParamsView::onMouseMove(int x, int y, uint32_t mods)
{
    using namespace param_layout;
    if (draggingThumb_) {
        int rows = (int)tree_.rows().size();
        auto thumb = scrollThumb(rows, scroll_);
        double travel = scrollTrack().h - thumb.h;
        if (travel > 0)
            setScroll(thumbStartScroll_ + (y - thumbStartY_) * maxScroll(rows) / travel);
        return;
    }
    if (!dragging_ || !editable(selected_))
        return;
    auto &p = params_[(size_t)selected_];
    bool fine = (mods & kModShift) != 0;
    if (fine != dragFine_) {
        // re-anchor so switching precision does not jump
        dragFine_ = fine;
        dragStart_ = p.value;
        dragStartX_ = x;
    }
    setValue(paramSliderDrag(range(p), dragStart_, x - dragStartX_, sliderTrack().w, fine));
}

void ParamsView::onWheel(int x, int y, double dy, uint32_t mods)
{
    using namespace param_layout;
    if (list().contains(x, y)) {
        setScroll(scroll_ - dy * kRowHeight * 2);
        return;
    }
    if (!slider().contains(x, y) || dragging_ || !editable(selected_))
        return;
    auto &p = params_[(size_t)selected_];
    auto r = range(p);
    if (r.stepped) {
        // trackpads send fractions; a stepped param moves once a whole notch builds up
        wheelCarry_ += dy;
        dy = std::trunc(wheelCarry_);
        wheelCarry_ -= dy;
        if (dy == 0)
            return;
    }
    setValue(remoteStepValue(r, p.value, dy, (mods & kModShift) != 0));
}

void ParamsView::onKey(KeyCode key, bool down, bool repeat, uint32_t mods)
{
    if (!down)
        return;
    if (typing_) {
        typeKey(key, mods);
        return;
    }
    switch (key) {
    case KeyCode::Up:
        moveSelection(-1);
        break;
    case KeyCode::Down:
        moveSelection(1);
        break;
    case KeyCode::Left:
    case KeyCode::Right: {
        if (dragging_ || !editable(selected_))
            break;
        auto &p = params_[(size_t)selected_];
        setValue(remoteStepValue(range(p), p.value, key == KeyCode::Right ? 1 : -1,
                                 (mods & kModShift) != 0));
        break;
    }
    case KeyCode::Return:
        startTyping();
        break;
    default:
        break;
    }
}

void ParamsView::paramValueChanged(clap_id id, double value)
{
    auto it = indexOf_.find(id);
    if (it == indexOf_.end())
        return;
    int i = it->second;
    auto &p = params_[(size_t)i];
    // while dragging the drag owns the value, so a late echo cannot pull it back
    if (p.value == value || (dragging_ && i == selected_))
        return;
    p.value = value;
    invalidate(i == selected_ ? kParamList | kParamInfo : kParamList);
}

void ParamsView::paramGestureBegan(clap_id id)
{
    auto it = indexOf_.find(id);
    // an edit under way here wins over the plugin's
    if (it == indexOf_.end() || typing_ || dragging_)
        return;
    int row = tree_.reveal(it->second);
    double top = (double)row * param_layout::kRowHeight;
    double h = param_layout::listBody().h;
    if (row >= 0 && (top < scroll_ || top + param_layout::kRowHeight > scroll_ + h))
        setScroll(top - (h - param_layout::kRowHeight) / 2);
    select(it->second);
    invalidate(kParamList);
}

void ParamsView::paramsRescanned(clap_param_rescan_flags flags)
{
    if (flags & (CLAP_PARAM_RESCAN_ALL | CLAP_PARAM_RESCAN_INFO))
        readParams();
    else if (flags & CLAP_PARAM_RESCAN_VALUES)
        readValues();
    else
        invalidate(kParamList | kParamInfo);
}

} // namespace deh
