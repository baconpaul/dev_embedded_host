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

#include "clap_gui_view.h"

#include <cstdio>

namespace deh
{

ClapGuiView::ClapGuiView(Platform &platform, PluginInstance &instance,
                         std::function<void()> onClosed)
    : platform_(platform), instance_(instance), onClosed_(std::move(onClosed))
{}

ClapGuiView::~ClapGuiView()
{
    *alive_ = false;
    close();
}

bool ClapGuiView::open(std::string &err)
{
    if (created_)
        return true;
    if (!gui()) {
        err = "the plugin has no clap.gui";
        return false;
    }
    const char *api = platform_.clapWindowApi();
    if (gui()->is_api_supported(plugin(), api, false))
        floating_ = false;
    else if (gui()->is_api_supported(plugin(), api, true))
        floating_ = true;
    else {
        err = std::string("the plugin's gui does not support ") + api;
        return false;
    }
    if (!gui()->create(plugin(), api, floating_)) {
        err = std::string("gui.create failed for ") + api;
        return false;
    }
    created_ = true;
    instance_.setGuiHandler(this);
    if (platform_.usesPhysicalPixels())
        gui()->set_scale(plugin(), platform_.displayScale());

    std::string name = instance_.descriptor() ? instance_.descriptor()->name : "plugin";
    auto fail = [&](const char *why) {
        err = why;
        close();
        return false;
    };
    WindowSpec spec;
    if (floating_) {
        spec.title = name + " (floating gui)";
        spec.width = 360;
        spec.height = 80;
        window_ = platform_.createWindow(spec, this);
        if (!window_)
            return fail("could not create a window");
        auto parent = window_->clapWindow();
        if (!gui()->set_transient(plugin(), &parent))
            std::fprintf(stderr, "[host] gui.set_transient failed; continuing\n");
        gui()->suggest_title(plugin(), name.c_str());
    } else {
        uint32_t w = 0, h = 0;
        if (!gui()->get_size(plugin(), &w, &h) || w == 0 || h == 0) {
            std::fprintf(stderr, "[host] gui.get_size failed; using 400x300\n");
            w = 400;
            h = 300;
        }
        width_ = w;
        height_ = h;
        spec.title = name;
        spec.width = w;
        spec.height = h;
        spec.resizable = gui()->can_resize(plugin());
        window_ = platform_.createWindow(spec, this);
        if (!window_)
            return fail("could not create a window");
        auto parent = window_->clapWindow();
        if (!gui()->set_parent(plugin(), &parent))
            return fail("gui.set_parent failed");
    }
    window_->show();
    if (!gui()->show(plugin()))
        std::fprintf(stderr, "[host] gui.show returned false\n");
    return true;
}

void ClapGuiView::close()
{
    if (created_) {
        instance_.setGuiHandler(nullptr);
        if (gui() && plugin())
            gui()->destroy(plugin());
        created_ = false;
    }
    window_.reset();
}

void ClapGuiView::onCloseRequested()
{
    close();
    if (onClosed_)
        onClosed_();
}

void ClapGuiView::adjustSize(uint32_t &width, uint32_t &height)
{
    if (!created_ || floating_)
        return;
    if (!gui()->can_resize(plugin())) {
        width = width_;
        height = height_;
        return;
    }
    uint32_t w = width, h = height;
    if (gui()->adjust_size(plugin(), &w, &h)) {
        width = w;
        height = h;
    }
}

void ClapGuiView::onResized(uint32_t width, uint32_t height)
{
    if (!created_ || floating_ || (width == width_ && height == height_))
        return;
    if (gui()->set_size(plugin(), width, height)) {
        width_ = width;
        height_ = height;
        return;
    }
    // the plugin refused; snap the window back to whatever it has
    uint32_t w = width_, h = height_;
    gui()->get_size(plugin(), &w, &h);
    width_ = w;
    height_ = h;
    if (window_)
        window_->setContentSize(w, h);
}

bool ClapGuiView::requestResize(uint32_t width, uint32_t height)
{
    if (!created_ || floating_ || !window_ || width == 0 || height == 0)
        return false;
    width_ = width;
    height_ = height;
    window_->setContentSize(width, height);
    return true;
}

bool ClapGuiView::requestShow()
{
    if (!created_)
        return false;
    if (window_)
        window_->show();
    return gui()->show(plugin());
}

bool ClapGuiView::requestHide()
{
    if (!created_)
        return false;
    if (window_)
        window_->hide();
    return gui()->hide(plugin());
}

void ClapGuiView::resizeHintsChanged()
{
    if (created_ && !floating_ && window_)
        window_->setResizable(gui()->can_resize(plugin()));
}

void ClapGuiView::closed(bool wasDestroyed)
{
    // the plugin is still inside this callback, so its gui is destroyed on a later turn
    auto alive = alive_;
    platform_.loop().post([this, alive] {
        if (*alive && created_)
            onCloseRequested();
    });
}

} // namespace deh
