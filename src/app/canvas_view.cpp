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

#include "canvas_view.h"

#include "core/util.h"

namespace deh
{

CanvasView::CanvasView(Platform &platform, PluginInstance &instance, std::function<void()> onClosed,
                       std::string what)
    : platform_(platform), instance_(instance), onClosed_(std::move(onClosed)),
      what_(std::move(what))
{}

void CanvasView::hide()
{
    if (window_)
        window_->hide();
}

void CanvasView::onCloseRequested()
{
    hide();
    if (onClosed_)
        onClosed_();
}

std::string CanvasView::pluginName() const
{
    auto *d = instance_.descriptor();
    return d && d->name ? d->name : "plugin";
}

bool CanvasView::openWindow(uint32_t width, uint32_t height, std::string &err)
{
    WindowSpec spec;
    spec.title = pluginName() + " \xE2\x80\x94 " + what_;
    spec.width = width;
    spec.height = height;
    spec.highResolution = true;
    // a new window has a blank canvas
    paintedScale_ = 0;
    window_ = platform_.createCanvasWindow(spec, this);
    if (!window_) {
        err = "could not create the " + lower(what_) + " window";
        return false;
    }
    return true;
}

void CanvasView::invalidateWindow()
{
    if (window_)
        window_->invalidate();
}

bool CanvasView::canvasChanged(const Canvas &canvas, double scale)
{
    bool changed = scale != paintedScale_ || canvas.width() != paintedWidth_ ||
                   canvas.height() != paintedHeight_;
    paintedScale_ = scale;
    paintedWidth_ = canvas.width();
    paintedHeight_ = canvas.height();
    return changed;
}

} // namespace deh
