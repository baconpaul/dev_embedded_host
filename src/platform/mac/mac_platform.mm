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

#import <Cocoa/Cocoa.h>

#include "mac_platform.h"

#include "platform/key_maps.h"

#include <clap/ext/posix-fd-support.h>

#include <algorithm>
#include <cmath>
#include <map>
#include <poll.h>
#include <pthread.h>
#include <vector>

@interface DEHWindowDelegate : NSObject <NSWindowDelegate> {
  @public
    std::function<void()> closeRequested;
}
// set around a programmatic resize, whose notification is not the user's
@property(nonatomic, assign) BOOL settingSize;
@end

@implementation DEHWindowDelegate

- (BOOL)windowShouldClose:(NSWindow *)sender
{
    // the handler may destroy the window and this delegate, and clear itself
    DEHWindowDelegate *keep = self;
    auto fn = keep->closeRequested;
    if (fn)
        fn();
    return NO;
}

@end

@interface DEHClapWindowDelegate : DEHWindowDelegate
@property(nonatomic, assign) deh::WindowListener *listener;
@end

@implementation DEHClapWindowDelegate

- (NSSize)windowWillResize:(NSWindow *)sender toSize:(NSSize)frameSize
{
    if (!self.listener)
        return frameSize;
    NSRect content =
        [sender contentRectForFrameRect:NSMakeRect(0, 0, frameSize.width, frameSize.height)];
    uint32_t w = (uint32_t)std::max(1L, std::lround(content.size.width));
    uint32_t h = (uint32_t)std::max(1L, std::lround(content.size.height));
    self.listener->adjustSize(w, h);
    return [sender frameRectForContentRect:NSMakeRect(0, 0, w, h)].size;
}

- (void)windowDidResize:(NSNotification *)note
{
    // as on x11, setContentSize does not echo back to the listener
    if (!self.listener || self.settingSize)
        return;
    NSWindow *window = note.object;
    NSSize s = [window contentRectForFrameRect:window.frame].size;
    self.listener->onResized((uint32_t)std::lround(s.width), (uint32_t)std::lround(s.height));
}

@end

// draws the canvas at the view's logical size, or at the backing scale when high resolution
@interface DEHCanvasView : NSView {
  @public
    deh::Canvas canvas;
    deh::KeyTracker keys;
    double canvasScale;
}
@property(nonatomic, assign) deh::CanvasWindowListener *listener;
@property(nonatomic, assign) BOOL dirty;
@property(nonatomic, assign) BOOL highResolution;
- (void)releaseKeys;
@end

@implementation DEHCanvasView

- (BOOL)isFlipped
{
    return YES;
}

- (BOOL)acceptsFirstResponder
{
    return YES;
}

- (BOOL)acceptsFirstMouse:(NSEvent *)event
{
    return YES;
}

- (void)updateTrackingAreas
{
    for (NSTrackingArea *a in self.trackingAreas)
        [self removeTrackingArea:a];
    [self addTrackingArea:[[NSTrackingArea alloc]
                              initWithRect:NSZeroRect
                                   options:NSTrackingMouseMoved | NSTrackingActiveInKeyWindow |
                                           NSTrackingInVisibleRect
                                     owner:self
                                  userInfo:nil]];
    [super updateTrackingAreas];
}

- (void)viewDidChangeBackingProperties
{
    [super viewDidChangeBackingProperties];
    self.dirty = YES;
    [self setNeedsDisplay:YES];
}

- (void)drawRect:(NSRect)dirtyRect
{
    int w = (int)std::lround(self.bounds.size.width), h = (int)std::lround(self.bounds.size.height);
    if (w <= 0 || h <= 0)
        return;
    double scale = 1.0;
    if (self.highResolution && self.window)
        scale = std::max(1.0, (double)self.window.backingScaleFactor);
    int pw = (int)std::lround(w * scale), ph = (int)std::lround(h * scale);
    if (canvas.width() != pw || canvas.height() != ph || canvasScale != scale) {
        canvas.resize(pw, ph);
        canvasScale = scale;
        self.dirty = YES;
    }
    if (self.dirty && self.listener) {
        self.dirty = NO;
        canvas.resetClip();
        self.listener->paint(canvas, scale);
    }
    CGContextRef ctx = [[NSGraphicsContext currentContext] CGContext];
    CGColorSpaceRef space = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
    CGDataProviderRef data = CGDataProviderCreateWithData(
        nullptr, canvas.data(), (size_t)canvas.strideBytes() * (size_t)ph, nullptr);
    CGImageRef image =
        CGImageCreate((size_t)pw, (size_t)ph, 8, 32, (size_t)canvas.strideBytes(), space,
                      kCGBitmapByteOrder32Little | (CGBitmapInfo)kCGImageAlphaNoneSkipFirst, data,
                      nullptr, false, kCGRenderingIntentDefault);
    CGContextSaveGState(ctx);
    CGContextSetInterpolationQuality(ctx, kCGInterpolationNone);
    // the view is flipped and images draw bottom up
    CGContextTranslateCTM(ctx, 0, h);
    CGContextScaleCTM(ctx, 1, -1);
    CGContextDrawImage(ctx, CGRectMake(0, 0, w, h), image);
    CGContextRestoreGState(ctx);
    CGImageRelease(image);
    CGDataProviderRelease(data);
    CGColorSpaceRelease(space);
}

static uint32_t modsFrom(NSEventModifierFlags f)
{
    uint32_t m = 0;
    if (f & NSEventModifierFlagShift)
        m |= deh::kModShift;
    if (f & NSEventModifierFlagControl)
        m |= deh::kModControl;
    if (f & NSEventModifierFlagOption)
        m |= deh::kModAlt;
    if (f & NSEventModifierFlagCommand)
        m |= deh::kModCommand;
    return m;
}

- (NSPoint)local:(NSEvent *)event
{
    return [self convertPoint:event.locationInWindow fromView:nil];
}

- (void)down:(NSEvent *)event button:(deh::MouseButton)b
{
    auto p = [self local:event];
    if (self.listener)
        self.listener->onMouseDown((int)std::floor(p.x), (int)std::floor(p.y), b,
                                   modsFrom(event.modifierFlags), (int)event.clickCount);
}

- (void)up:(NSEvent *)event button:(deh::MouseButton)b
{
    auto p = [self local:event];
    if (self.listener)
        self.listener->onMouseUp((int)std::floor(p.x), (int)std::floor(p.y), b,
                                 modsFrom(event.modifierFlags));
}

- (void)moved:(NSEvent *)event
{
    auto p = [self local:event];
    if (self.listener)
        self.listener->onMouseMove((int)std::floor(p.x), (int)std::floor(p.y),
                                   modsFrom(event.modifierFlags));
}

- (void)mouseDown:(NSEvent *)e
{
    [self.window makeFirstResponder:self];
    [self down:e button:deh::MouseButton::Left];
}
- (void)rightMouseDown:(NSEvent *)e
{
    [self down:e button:deh::MouseButton::Right];
}
- (void)otherMouseDown:(NSEvent *)e
{
    [self down:e button:deh::MouseButton::Middle];
}
- (void)mouseUp:(NSEvent *)e
{
    [self up:e button:deh::MouseButton::Left];
}
- (void)rightMouseUp:(NSEvent *)e
{
    [self up:e button:deh::MouseButton::Right];
}
- (void)otherMouseUp:(NSEvent *)e
{
    [self up:e button:deh::MouseButton::Middle];
}
- (void)mouseMoved:(NSEvent *)e
{
    [self moved:e];
}
- (void)mouseDragged:(NSEvent *)e
{
    [self moved:e];
}
- (void)rightMouseDragged:(NSEvent *)e
{
    [self moved:e];
}
- (void)otherMouseDragged:(NSEvent *)e
{
    [self moved:e];
}

- (void)scrollWheel:(NSEvent *)event
{
    auto p = [self local:event];
    double d =
        event.hasPreciseScrollingDeltas ? event.scrollingDeltaY / 10.0 : event.scrollingDeltaY;
    if (d != 0 && self.listener)
        self.listener->onWheel((int)std::floor(p.x), (int)std::floor(p.y), d,
                               modsFrom(event.modifierFlags));
}

- (void)keyDown:(NSEvent *)event
{
    // appkit sends no keyUp for a key pressed with command held
    if (event.modifierFlags & NSEventModifierFlagCommand)
        return;
    auto k = deh::keyFromMacKeyCode(event.keyCode);
    if (k == deh::KeyCode::Unknown)
        return;
    bool repeat = keys.press(k) || event.isARepeat;
    if (self.listener)
        self.listener->onKey(k, true, repeat, modsFrom(event.modifierFlags));
}

- (void)keyUp:(NSEvent *)event
{
    auto k = deh::keyFromMacKeyCode(event.keyCode);
    if (k == deh::KeyCode::Unknown || !keys.release(k))
        return;
    if (self.listener)
        self.listener->onKey(k, false, false, modsFrom(event.modifierFlags));
}

- (void)flagsChanged:(NSEvent *)event
{
    // nor for a key released while command is held, so let go of everything now
    if (event.modifierFlags & NSEventModifierFlagCommand)
        [self releaseKeys];
    // shift has no key events; the device dependent bits tell left from right
    auto k = deh::keyFromMacKeyCode(event.keyCode);
    NSEventModifierFlags mask;
    if (k == deh::KeyCode::LeftShift)
        mask = 0x2;
    else if (k == deh::KeyCode::RightShift)
        mask = 0x4;
    else
        return;
    bool down = (event.modifierFlags & mask) != 0;
    if (down == keys.isDown(k))
        return;
    if (down)
        keys.press(k);
    else
        keys.release(k);
    if (self.listener)
        self.listener->onKey(k, down, false, modsFrom(event.modifierFlags));
}

- (void)releaseKeys
{
    auto *l = self.listener;
    keys.releaseAll([l](deh::KeyCode k) {
        if (l)
            l->onKey(k, false, false, 0);
    });
}

@end

@interface DEHCanvasWindowDelegate : DEHWindowDelegate
@property(nonatomic, assign) deh::CanvasWindowListener *listener;
@property(nonatomic, weak) DEHCanvasView *view;
@end

@implementation DEHCanvasWindowDelegate

// unlike a plain window this reports programmatic sizes too, as the x11 canvas does
- (void)windowDidResize:(NSNotification *)note
{
    NSSize s = self.view.bounds.size;
    self.view.dirty = YES;
    [self.view setNeedsDisplay:YES];
    if (self.listener)
        self.listener->onResized((uint32_t)std::lround(s.width), (uint32_t)std::lround(s.height));
}

- (void)windowDidBecomeKey:(NSNotification *)note
{
    if (self.listener)
        self.listener->onFocus(true);
}

- (void)windowDidResignKey:(NSNotification *)note
{
    [self.view releaseKeys];
    if (self.listener)
        self.listener->onFocus(false);
}

@end

@interface DEHAppDelegate : NSObject <NSApplicationDelegate> {
  @public
    std::function<void()> quitHandler;
    // quit events from logout, restart or the dock, answered once shutdown is done
    std::vector<NSAppleEventManagerSuspensionID> pendingQuits;
}
- (void)installQuitHandler;
- (void)replyToQuits;
@end

@implementation DEHAppDelegate

- (void)installQuitHandler
{
    [[NSAppleEventManager sharedAppleEventManager] setEventHandler:self
                                                       andSelector:@selector(handleQuit:
                                                                         withReplyEvent:)
                                                     forEventClass:kCoreEventClass
                                                        andEventID:kAEQuitApplication];
}

- (void)applicationWillFinishLaunching:(NSNotification *)note
{
    // appkit installs its own quit handler as it launches
    [self installQuitHandler];
}

// terminate: would block in a nested run loop; hold the event and reply after the shutdown
- (void)handleQuit:(NSAppleEventDescriptor *)event withReplyEvent:(NSAppleEventDescriptor *)reply
{
    if (!quitHandler) {
        [NSApp terminate:nil];
        return;
    }
    pendingQuits.push_back(
        [[NSAppleEventManager sharedAppleEventManager] suspendCurrentAppleEvent]);
    quitHandler();
}

- (void)replyToQuits
{
    for (auto id : pendingQuits)
        [[NSAppleEventManager sharedAppleEventManager] resumeWithSuspensionID:id];
    pendingQuits.clear();
}

// the quit menu item; nothing outside waits on the answer
- (NSApplicationTerminateReply)applicationShouldTerminate:(NSApplication *)sender
{
    if (!quitHandler)
        return NSTerminateNow;
    // quit through the app so the plugin is shut down in order
    quitHandler();
    return NSTerminateCancel;
}

- (BOOL)applicationShouldTerminateAfterLastWindowClosed:(NSApplication *)sender
{
    return NO;
}

@end

namespace deh
{
namespace
{

class MacMainLoop : public MainLoop
{
  public:
    ~MacMainLoop() override
    {
        for (auto &[id, t] : timers_) {
            CFRunLoopTimerInvalidate(t);
            CFRelease(t);
        }
        for (auto &[fd, f] : fds_)
            release(f);
    }

    TimerId addTimer(uint32_t periodMs, std::function<void()> fn) override
    {
        auto id = nextTimer_++;
        double period = std::max(periodMs, 1u) / 1000.0;
        auto t = CFRunLoopTimerCreateWithHandler(kCFAllocatorDefault,
                                                 CFAbsoluteTimeGetCurrent() + period, period, 0, 0,
                                                 ^(CFRunLoopTimerRef) {
                                                   fn();
                                                 });
        CFRunLoopAddTimer(CFRunLoopGetMain(), t, kCFRunLoopCommonModes);
        timers_[id] = t;
        return id;
    }

    void removeTimer(TimerId id) override
    {
        auto it = timers_.find(id);
        if (it == timers_.end())
            return;
        CFRunLoopTimerInvalidate(it->second);
        CFRelease(it->second);
        timers_.erase(it);
    }

    bool addFd(int fd, uint32_t flags, FdCallback fn) override
    {
        if (fd < 0 || fds_.count(fd))
            return false;
        auto *info = new FdInfo{this, fd};
        CFFileDescriptorContext ctx{0, info, nullptr, nullptr, nullptr};
        auto ref = CFFileDescriptorCreate(kCFAllocatorDefault, fd, false, &MacMainLoop::onFd, &ctx);
        if (!ref) {
            delete info;
            return false;
        }
        auto src = CFFileDescriptorCreateRunLoopSource(kCFAllocatorDefault, ref, 0);
        CFRunLoopAddSource(CFRunLoopGetMain(), src, kCFRunLoopCommonModes);
        fds_[fd] = {ref, src, info, flags, std::move(fn)};
        enable(fds_[fd]);
        return true;
    }

    bool modifyFd(int fd, uint32_t flags) override
    {
        auto it = fds_.find(fd);
        if (it == fds_.end())
            return false;
        CFFileDescriptorDisableCallBacks(it->second.ref, kCFFileDescriptorReadCallBack |
                                                             kCFFileDescriptorWriteCallBack);
        it->second.flags = flags;
        enable(it->second);
        return true;
    }

    bool removeFd(int fd) override
    {
        auto it = fds_.find(fd);
        if (it == fds_.end())
            return false;
        release(it->second);
        fds_.erase(it);
        return true;
    }

    void post(std::function<void()> fn) override
    {
        auto f = std::move(fn);
        dispatch_async(dispatch_get_main_queue(), ^{
          f();
        });
    }

    void run() override
    {
        dispatch_async(dispatch_get_main_queue(), ^{
          if (@available(macOS 14.0, *))
              [NSApp activate];
          else
              [NSApp activateIgnoringOtherApps:YES];
        });
        [NSApp run];
    }

    void quit() override
    {
        [NSApp stop:nil];
        // stop only takes effect once an event arrives
        NSEvent *wake = [NSEvent otherEventWithType:NSEventTypeApplicationDefined
                                           location:NSZeroPoint
                                      modifierFlags:0
                                          timestamp:0
                                       windowNumber:0
                                            context:nil
                                            subtype:0
                                              data1:0
                                              data2:0];
        [NSApp postEvent:wake atStart:YES];
    }

    bool isMainThread() const override { return pthread_main_np() != 0; }

  private:
    struct FdInfo
    {
        MacMainLoop *loop;
        int fd;
    };
    struct Fd
    {
        CFFileDescriptorRef ref;
        CFRunLoopSourceRef source;
        FdInfo *info;
        uint32_t flags;
        FdCallback fn;
    };

    static void enable(const Fd &f)
    {
        CFOptionFlags cb = 0;
        if (f.flags & CLAP_POSIX_FD_READ)
            cb |= kCFFileDescriptorReadCallBack;
        if (f.flags & CLAP_POSIX_FD_WRITE)
            cb |= kCFFileDescriptorWriteCallBack;
        if (cb)
            CFFileDescriptorEnableCallBacks(f.ref, cb);
    }

    static void release(Fd &f)
    {
        CFRunLoopSourceInvalidate(f.source);
        CFRelease(f.source);
        CFFileDescriptorInvalidate(f.ref);
        CFRelease(f.ref);
        delete f.info;
    }

    static void onFd(CFFileDescriptorRef, CFOptionFlags types, void *ctx)
    {
        auto *info = static_cast<FdInfo *>(ctx);
        auto *self = info->loop;
        int fd = info->fd;
        auto it = self->fds_.find(fd);
        if (it == self->fds_.end())
            return;
        uint32_t flags = 0;
        if (types & kCFFileDescriptorReadCallBack)
            flags |= CLAP_POSIX_FD_READ;
        if (types & kCFFileDescriptorWriteCallBack)
            flags |= CLAP_POSIX_FD_WRITE;
        // CFFileDescriptor has no error callback; ask, as the poll loop would have been told
        pollfd p{fd, 0, 0};
        if (::poll(&p, 1, 0) > 0 && (p.revents & (POLLERR | POLLHUP | POLLNVAL)))
            flags |= CLAP_POSIX_FD_ERROR;
        auto fn = it->second.fn;
        fn(flags);
        // callbacks are one shot; re-arm unless the fd went away meanwhile
        it = self->fds_.find(fd);
        if (it != self->fds_.end())
            enable(it->second);
    }

    std::map<TimerId, CFRunLoopTimerRef> timers_;
    std::map<int, Fd> fds_;
    TimerId nextTimer_{1};
};

// the NSWindow both window kinds share, with its delegate
class NativeWindow
{
  public:
    NativeWindow(const WindowSpec &spec, NSView *content, DEHWindowDelegate *delegate,
                 std::function<void()> closeRequested)
        : delegate_(delegate)
    {
        NSWindowStyleMask style =
            NSWindowStyleMaskTitled | NSWindowStyleMaskClosable | NSWindowStyleMaskMiniaturizable;
        if (spec.resizable)
            style |= NSWindowStyleMaskResizable;
        NSRect rect = NSMakeRect(0, 0, spec.width, spec.height);
        window_ = [[NSWindow alloc] initWithContentRect:rect
                                              styleMask:style
                                                backing:NSBackingStoreBuffered
                                                  defer:NO];
        window_.releasedWhenClosed = NO;
        content.frame = rect;
        window_.contentView = content;
        delegate_->closeRequested = std::move(closeRequested);
        window_.delegate = delegate_;
        setTitle(spec.title);
        [window_ center];
    }

    ~NativeWindow()
    {
        delegate_->closeRequested = nullptr;
        window_.delegate = nil;
        [window_ orderOut:nil];
        [window_ close];
    }

    NSWindow *window() const { return window_; }

    void setTitle(const std::string &title)
    {
        window_.title = [NSString stringWithUTF8String:title.c_str()] ?: @"";
    }

    void setContentSize(uint32_t width, uint32_t height)
    {
        delegate_.settingSize = YES;
        [window_ setContentSize:NSMakeSize(width, height)];
        delegate_.settingSize = NO;
    }

    static void sizeOf(NSView *view, uint32_t &width, uint32_t &height)
    {
        NSSize s = view.bounds.size;
        width = (uint32_t)std::lround(s.width);
        height = (uint32_t)std::lround(s.height);
    }

  private:
    NSWindow *window_;
    DEHWindowDelegate *delegate_;
};

class MacWindow : public Window
{
  public:
    MacWindow(const WindowSpec &spec, WindowListener *listener)
        : content_([NSView new]), delegate_(makeDelegate(listener)),
          native_(spec, content_, delegate_, [listener] {
              if (listener)
                  listener->onCloseRequested();
          })
    {}

    ~MacWindow() override { delegate_.listener = nullptr; }

    void setTitle(const std::string &title) override { native_.setTitle(title); }
    void setContentSize(uint32_t width, uint32_t height) override
    {
        native_.setContentSize(width, height);
    }
    void contentSize(uint32_t &width, uint32_t &height) const override
    {
        NativeWindow::sizeOf(content_, width, height);
    }

    void setResizable(bool resizable) override
    {
        if (resizable)
            native_.window().styleMask |= NSWindowStyleMaskResizable;
        else
            native_.window().styleMask &= ~NSWindowStyleMaskResizable;
    }

    void show() override { [native_.window() makeKeyAndOrderFront:nil]; }
    void hide() override { [native_.window() orderOut:nil]; }

    clap_window_t clapWindow() const override
    {
        clap_window_t w{};
        w.api = CLAP_WINDOW_API_COCOA;
        w.cocoa = (__bridge clap_nsview)content_;
        return w;
    }

  private:
    static DEHClapWindowDelegate *makeDelegate(WindowListener *listener)
    {
        DEHClapWindowDelegate *d = [DEHClapWindowDelegate new];
        d.listener = listener;
        return d;
    }

    NSView *content_;
    DEHClapWindowDelegate *delegate_;
    NativeWindow native_;
};

class MacCanvasWindow : public CanvasWindow
{
  public:
    MacCanvasWindow(const WindowSpec &spec, CanvasWindowListener *listener)
        : view_(makeView(spec, listener)), delegate_(makeDelegate(listener, view_)),
          native_(spec, view_, delegate_, [listener] {
              if (listener)
                  listener->onCloseRequested();
          })
    {
        [native_.window() makeFirstResponder:view_];
    }

    ~MacCanvasWindow() override
    {
        view_.listener = nullptr;
        delegate_.listener = nullptr;
    }

    void setTitle(const std::string &title) override { native_.setTitle(title); }
    void setContentSize(uint32_t width, uint32_t height) override
    {
        native_.setContentSize(width, height);
    }
    void contentSize(uint32_t &width, uint32_t &height) const override
    {
        NativeWindow::sizeOf(view_, width, height);
    }

    void show() override
    {
        [native_.window() makeKeyAndOrderFront:nil];
        [native_.window() makeFirstResponder:view_];
    }

    void hide() override
    {
        [view_ releaseKeys];
        [native_.window() orderOut:nil];
    }

    void invalidate() override
    {
        view_.dirty = YES;
        [view_ setNeedsDisplay:YES];
    }

  private:
    static DEHCanvasView *makeView(const WindowSpec &spec, CanvasWindowListener *listener)
    {
        DEHCanvasView *v = [DEHCanvasView new];
        v.listener = listener;
        v.dirty = YES;
        v.highResolution = spec.highResolution;
        return v;
    }

    static DEHCanvasWindowDelegate *makeDelegate(CanvasWindowListener *listener,
                                                 DEHCanvasView *view)
    {
        DEHCanvasWindowDelegate *d = [DEHCanvasWindowDelegate new];
        d.listener = listener;
        d.view = view;
        return d;
    }

    DEHCanvasView *view_;
    DEHCanvasWindowDelegate *delegate_;
    NativeWindow native_;
};

class MacPlatform : public Platform
{
  public:
    MacPlatform()
    {
        [NSApplication sharedApplication];
        [NSApp setActivationPolicy:NSApplicationActivationPolicyRegular];
        delegate_ = [DEHAppDelegate new];
        NSApp.delegate = delegate_;
        // when the app has already launched, applicationWillFinishLaunching will not come
        [delegate_ installQuitHandler];
        buildMenu();
    }

    ~MacPlatform() override
    {
        [delegate_ replyToQuits];
        [[NSAppleEventManager sharedAppleEventManager]
            removeEventHandlerForEventClass:kCoreEventClass
                                 andEventID:kAEQuitApplication];
        NSApp.delegate = nil;
    }

    MainLoop &loop() override { return loop_; }
    const char *clapWindowApi() const override { return CLAP_WINDOW_API_COCOA; }
    bool usesPhysicalPixels() const override { return false; }
    // the screen new windows open on: the key window's, else the main one
    double displayScale() const override
    {
        NSWindow *w = NSApp.keyWindow ?: NSApp.mainWindow;
        NSScreen *screen = w.screen ?: NSScreen.mainScreen;
        return screen ? screen.backingScaleFactor : 1.0;
    }

    std::unique_ptr<Window> createWindow(const WindowSpec &spec, WindowListener *listener) override
    {
        return std::make_unique<MacWindow>(spec, listener);
    }

    std::unique_ptr<CanvasWindow> createCanvasWindow(const WindowSpec &spec,
                                                     CanvasWindowListener *listener) override
    {
        return std::make_unique<MacCanvasWindow>(spec, listener);
    }

    void setQuitHandler(std::function<void()> fn) override
    {
        delegate_->quitHandler = std::move(fn);
    }

  private:
    void buildMenu()
    {
        NSMenu *bar = [NSMenu new];
        NSMenuItem *appItem = [NSMenuItem new];
        [bar addItem:appItem];
        NSMenu *appMenu = [NSMenu new];
        [appMenu addItemWithTitle:@"Quit dev_embedded_host"
                           action:@selector(terminate:)
                    keyEquivalent:@"q"];
        appItem.submenu = appMenu;

        // plugin text fields expect the standard edit shortcuts to reach them
        NSMenuItem *editItem = [NSMenuItem new];
        [bar addItem:editItem];
        NSMenu *edit = [[NSMenu alloc] initWithTitle:@"Edit"];
        [edit addItemWithTitle:@"Undo" action:@selector(undo:) keyEquivalent:@"z"];
        [edit addItemWithTitle:@"Redo" action:@selector(redo:) keyEquivalent:@"Z"];
        [edit addItem:[NSMenuItem separatorItem]];
        [edit addItemWithTitle:@"Cut" action:@selector(cut:) keyEquivalent:@"x"];
        [edit addItemWithTitle:@"Copy" action:@selector(copy:) keyEquivalent:@"c"];
        [edit addItemWithTitle:@"Paste" action:@selector(paste:) keyEquivalent:@"v"];
        [edit addItemWithTitle:@"Select All" action:@selector(selectAll:) keyEquivalent:@"a"];
        editItem.submenu = edit;

        NSApp.mainMenu = bar;
    }

    MacMainLoop loop_;
    DEHAppDelegate *delegate_;
};

} // namespace

bool macWindowServerAvailable()
{
    CFDictionaryRef session = CGSessionCopyCurrentDictionary();
    if (!session)
        return false;
    CFRelease(session);
    return true;
}

std::unique_ptr<Platform> makeMacPlatform()
{
    return std::make_unique<MacPlatform>();
}

} // namespace deh
