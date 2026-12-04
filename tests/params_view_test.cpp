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

#include "app/param_tree.h"
#include "app/params_view.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <string>
#include <vector>

using namespace deh;
using Catch::Approx;

namespace
{
std::vector<std::string> labels(const ParamTree &t)
{
    std::vector<std::string> out;
    for (auto &r : t.rows())
        out.push_back(std::string(r.depth * 2, ' ') + (r.group ? "+" : "") + r.label);
    return out;
}

ParamTree sampleTree()
{
    ParamTree t;
    t.build({"Volume", "Shape", "Pitch", "Cutoff", "Res", "Detune", "Pan"},
            {"", "Osc/1", "Osc/1", "Filter", "Filter", "Osc/2", ""});
    return t;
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

TEST_CASE("param tree folds by module path in the plugin's order")
{
    auto t = sampleTree();
    CHECK(t.groupCount() == 4);
    // groups start closed
    CHECK(labels(t) == std::vector<std::string>{"Volume", "+Osc", "+Filter", "Pan"});
    CHECK_FALSE(t.rows()[1].expanded);

    t.setAllOpen(true);
    CHECK(labels(t) == std::vector<std::string>{"Volume", "+Osc", "  +1", "    Shape", "    Pitch",
                                                "  +2", "    Detune", "+Filter", "  Cutoff",
                                                "  Res", "Pan"});
    CHECK(t.rows()[1].count == 3);
    CHECK(t.rows()[2].count == 2);
    CHECK(t.rows()[3].param == 1);
}

TEST_CASE("param tree ignores empty path parts")
{
    ParamTree t;
    t.build({"A", "B"}, {"/Osc//1/", "Osc/1"});
    CHECK(t.groupCount() == 2);
    t.setAllOpen(true);
    CHECK(labels(t) == std::vector<std::string>{"+Osc", "  +1", "    A", "    B"});
}

TEST_CASE("param tree folds, opens all, closes all and reveals")
{
    auto t = sampleTree();
    t.toggle("/Filter");
    CHECK(labels(t) ==
          std::vector<std::string>{"Volume", "+Osc", "+Filter", "  Cutoff", "  Res", "Pan"});
    CHECK(t.rowOf(1) == -1);

    t.setAllOpen(false);
    CHECK(labels(t) == std::vector<std::string>{"Volume", "+Osc", "+Filter", "Pan"});

    // revealing opens only the groups on its path
    CHECK(t.reveal(5) == 4);
    CHECK(labels(t) == std::vector<std::string>{"Volume", "+Osc", "  +1", "  +2", "    Detune",
                                                "+Filter", "Pan"});

    t.setAllOpen(true);
    CHECK(t.rows().size() == 11);

    // folding survives a rebuild
    t.build({"Cutoff", "Res"}, {"Filter", "Filter"});
    CHECK(labels(t) == std::vector<std::string>{"+Filter", "  Cutoff", "  Res"});
    t.toggle("/Filter");
    t.build({"Cutoff", "Res"}, {"Filter", "Filter"});
    CHECK(labels(t) == std::vector<std::string>{"+Filter"});
}

TEST_CASE("param slider maps position to value, snapping stepped ranges")
{
    ParamRange cont{-60, 6, false};
    CHECK(paramSliderValue(cont, 0) == -60);
    CHECK(paramSliderValue(cont, 1) == 6);
    CHECK(paramSliderValue(cont, 0.5) == Approx(-27));
    CHECK(paramSliderValue(cont, -1) == -60);
    CHECK(paramSliderValue(cont, 2) == 6);

    ParamRange stepped{0, 4, true};
    CHECK(paramSliderValue(stepped, 0.3) == 1);
    CHECK(paramSliderValue(stepped, 0.4) == 2);

    // a whole track width covers the range, a fine one a tenth of it
    CHECK(paramSliderDrag(cont, -60, 300, 300, false) == 6);
    CHECK(paramSliderDrag(cont, -60, 300, 300, true) == Approx(-53.4));
    CHECK(paramSliderDrag(cont, 0, -1000, 300, false) == -60);
    CHECK(paramSliderDrag(stepped, 2, 40, 200, false) == 3);
    CHECK(paramSliderDrag(ParamRange{1, 1, false}, 1, 50, 300, false) == 1);
}

TEST_CASE("key characters follow a us layout")
{
    CHECK(keyChar(KeyCode::A, false) == 'a');
    CHECK(keyChar(KeyCode::Z, true) == 'Z');
    CHECK(keyChar(KeyCode::Digit0, false) == '0');
    CHECK(keyChar(KeyCode::Digit5, true) == '%');
    CHECK(keyChar(KeyCode::Minus, false) == '-');
    CHECK(keyChar(KeyCode::Period, false) == '.');
    CHECK(keyChar(KeyCode::Space, true) == ' ');
    CHECK(keyChar(KeyCode::Return, false) == 0);
    CHECK(keyChar(KeyCode::Left, false) == 0);
}

TEST_CASE("param layout keeps the slider, field and button inside the info panel")
{
    using namespace param_layout;
    auto i = info();
    for (auto r : {slider(), textField(), defaultButton()}) {
        CHECK(r.intersect(i).w == r.w);
        CHECK(r.intersect(i).h == r.h);
    }
    CHECK(textField().intersect(defaultButton()).empty());
    CHECK(slider().intersect(textField()).empty());
    CHECK(sliderTrack().x > slider().x);
    CHECK(sliderTrack().right() < slider().right());
    CHECK(openAllButton().intersect(closeAllButton()).empty());
    CHECK(list().intersect(info()).empty());
}

TEST_CASE("params view renders the list and the selected param")
{
    ParamViewModel m;
    m.pluginName = "Test Synth";
    m.status = "3 params in 1 module";
    ParamListRow g;
    g.row = {0, true, "Osc", "/Osc", 2, true, -1};
    m.rows.push_back(g);
    for (int i = 0; i < 2; ++i) {
        ParamListRow r;
        r.row = {1, false, "Param " + std::to_string(i), "", 0, false, i};
        r.value = "0.50";
        m.rows.push_back(r);
    }

    Canvas empty(param_layout::kWidth, param_layout::kHeight);
    renderParams(empty, m);
    auto bg = empty.pixel(2, 2);
    CHECK(differing(empty, param_layout::list(), bg) > 1000);

    m.selected = 1;
    m.title = "Param 1";
    m.subtitle = "Osc";
    m.fields = {{"Id", "7"}, {"Flags", "auto"}};
    m.value = "0.50";
    m.normalised = 0.5;
    m.editable = true;
    m.canType = true;
    Canvas selected(param_layout::kWidth, param_layout::kHeight);
    renderParams(selected, m);
    CHECK(differing(selected, param_layout::slider(), selected.pixel(param_layout::slider().x, 0)) >
          100);

    // the slider's thumb moves with the value
    m.normalised = 1;
    Canvas moved(param_layout::kWidth, param_layout::kHeight);
    renderParams(moved, m);
    int changed = 0;
    auto s = param_layout::slider();
    for (int y = s.y; y < s.bottom(); ++y)
        for (int x = s.x; x < s.right(); ++x)
            changed += moved.pixel(x, y) != selected.pixel(x, y);
    CHECK(changed > 100);

    // typing draws the field differently from its hint
    m.typing = true;
    m.typed = "-12 dB";
    Canvas typing(param_layout::kWidth, param_layout::kHeight);
    renderParams(typing, m);
    int fieldChanged = 0;
    auto f = param_layout::textField();
    for (int y = f.y; y < f.bottom(); ++y)
        for (int x = f.x; x < f.right(); ++x)
            fieldChanged += typing.pixel(x, y) != moved.pixel(x, y);
    CHECK(fieldChanged > 50);
}
