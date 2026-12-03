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

#include "gui.h"

#import <Cocoa/Cocoa.h>

// objc classes are global across every bundle in the process, so the name carries a prefix
@interface DevEmbeddedHostSawFilterView : NSView
@property(nonatomic, assign) sawfilter::Gui *gui;
@end

@implementation DevEmbeddedHostSawFilterView

- (BOOL)isFlipped
{
    return YES;
}

- (BOOL)acceptsFirstMouse:(NSEvent *)event
{
    return YES;
}

- (void)drawRect:(NSRect)dirtyRect
{
    if (!_gui)
        return;
    auto &c = _gui->canvas;
    CGContextRef ctx = [[NSGraphicsContext currentContext] CGContext];
    CGColorSpaceRef space = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
    CGDataProviderRef data = CGDataProviderCreateWithData(
        nullptr, c.data(), (size_t)c.strideBytes() * (size_t)c.height(), nullptr);
    // 0x00RRGGBB in native little endian words
    CGImageRef image =
        CGImageCreate((size_t)c.width(), (size_t)c.height(), 8, 32, (size_t)c.strideBytes(), space,
                      kCGBitmapByteOrder32Little | (CGBitmapInfo)kCGImageAlphaNoneSkipFirst, data,
                      nullptr, false, kCGRenderingIntentDefault);
    CGContextSaveGState(ctx);
    CGContextSetInterpolationQuality(ctx, kCGInterpolationNone);
    // the view is flipped and images draw bottom up
    CGContextTranslateCTM(ctx, 0, c.height());
    CGContextScaleCTM(ctx, 1, -1);
    CGContextDrawImage(ctx, CGRectMake(0, 0, c.width(), c.height()), image);
    CGContextRestoreGState(ctx);
    CGImageRelease(image);
    CGDataProviderRelease(data);
    CGColorSpaceRelease(space);
}

- (NSPoint)local:(NSEvent *)event
{
    return [self convertPoint:event.locationInWindow fromView:nil];
}

- (void)mouseDown:(NSEvent *)event
{
    auto p = [self local:event];
    if (_gui)
        _gui->mouseDown((int)p.x, (int)p.y, event.clickCount == 2);
}

- (void)mouseDragged:(NSEvent *)event
{
    auto p = [self local:event];
    if (_gui)
        _gui->mouseDrag((int)p.x, (int)p.y);
}

- (void)mouseUp:(NSEvent *)event
{
    if (_gui)
        _gui->mouseUp();
}

- (void)scrollWheel:(NSEvent *)event
{
    auto p = [self local:event];
    double d =
        event.hasPreciseScrollingDeltas ? event.scrollingDeltaY / 10.0 : event.scrollingDeltaY;
    if (_gui)
        _gui->wheel((int)p.x, (int)p.y, d);
}

@end

namespace sawfilter
{

namespace
{
class MacView : public View
{
  public:
    explicit MacView(Gui &gui) : gui_(gui) {}

    ~MacView() override
    {
        [timer_ invalidate];
        timer_ = nil;
        view_.gui = nullptr;
        [view_ removeFromSuperview];
        view_ = nil;
    }

    bool attach(const clap_window_t *parent) override
    {
        auto *host = (__bridge NSView *)parent->cocoa;
        if (!host)
            return false;
        view_ = [[DevEmbeddedHostSawFilterView alloc]
            initWithFrame:NSMakeRect(0, 0, kGuiWidth, kGuiHeight)];
        view_.gui = &gui_;
        [host addSubview:view_];
        auto *g = &gui_;
        timer_ = [NSTimer timerWithTimeInterval:1.0 / 30.0
                                        repeats:YES
                                          block:^(NSTimer *) {
                                            g->tick();
                                          }];
        [[NSRunLoop currentRunLoop] addTimer:timer_ forMode:NSRunLoopCommonModes];
        return true;
    }

    bool show() override
    {
        view_.hidden = NO;
        return true;
    }

    bool hide() override
    {
        view_.hidden = YES;
        return true;
    }

    void repaint() override { [view_ setNeedsDisplay:YES]; }

  private:
    Gui &gui_;
    DevEmbeddedHostSawFilterView *view_{nil};
    NSTimer *timer_{nil};
};
} // namespace

const char *viewApi()
{
    return CLAP_WINDOW_API_COCOA;
}

std::unique_ptr<View> makeView(Gui &gui)
{
    return std::make_unique<MacView>(gui);
}

} // namespace sawfilter
