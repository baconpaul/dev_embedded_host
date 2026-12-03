#ifndef DEH_APP_HANDHELD_VIEW_H
#define DEH_APP_HANDHELD_VIEW_H

#include "canvas/canvas.h"
#include "canvas/painter.h"
#include "core/embedded/device.h"
#include "core/embedded/embedded_host.h"
#include "core/platform.h"
#include "core/plugin_instance.h"

#include <array>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace deh
{

enum class HandheldScreen
{
    // the plugin's presented frame
    Frame,
    // the host draws the plugin's TEXT lines
    Text,
    // nothing claimed it
    Idle,
    NoExtension,
    Suspended
};

const char *handheldScreenName(HandheldScreen s);

constexpr int kHandheldMenuItems = 3;

// everything the handheld view draws, so it renders without a plugin
struct HandheldModel
{
    embedded::Device device{embedded::makeHandheld()};
    std::string pluginName;
    HandheldScreen screen{HandheldScreen::Idle};
    // by element index
    std::vector<uint8_t> pressed;
    std::vector<std::vector<clap_color_t>> pixels;
    // sticks: x right, y up, -1..1
    std::vector<std::array<double, 2>> axes;
    // tight XRGB8888, valid while drawing
    const uint32_t *frame{nullptr};
    uint32_t frameWidth{0}, frameHeight{0};
    std::vector<std::string> textLines;
    bool menuOpen{false};
    int menuSelected{0};
    bool suspended{false};
    // the case's offset while rumbling
    int shakeX{0}, shakeY{0};

    // sized for the device, all released and dark
    void reset();
};

// where everything is drawn, in logical units, from the device's millimetre geometry
struct HandheldLayout
{
    // logical units per millimetre: the screen's pixels per millimetre, so it shows 1:1
    double scale{4.0};
    int width{0}, height{0};
    // the main panel and the top panel's strip above it
    Rect caseRect;
    Rect topStrip;
    // the screen at its native size, one screen pixel per logical unit
    Rect screen;
    Rect footer;
    int screenIndex{-1};
    // by element index; empty when not drawn
    std::vector<Rect> elements;

    // the input or output under the point, or -1; a push switch yields to its parent
    int elementAt(const embedded::Device &d, int x, int y) const;
    Rect menuItem(int index) const;
};

HandheldLayout handheldLayout(const embedded::Device &d);
const char *handheldMenuLabel(int index, bool suspended);

constexpr Color kHandheldBackground = rgb(22, 24, 28);
// what stays put while the device runs: the background, the case and its prints
void renderHandheldCase(Painter &p, const HandheldModel &m, const HandheldLayout &l);
// the controls, lights, screen and footer, over the case
void renderHandheldParts(Painter &p, const HandheldModel &m, const HandheldLayout &l);
// both; the canvas is the layout's size times scale
void renderHandheld(Canvas &c, const HandheldModel &m, const HandheldLayout &l, double scale = 1.0);

// what a key does to the device (D8)
struct HandheldKey
{
    enum Action
    {
        None,
        Button,
        // pushes a stick one way while held: dx right, dy up
        Stick,
        ToggleSuspend
    };
    Action action{None};
    clap_id element{CLAP_INVALID_ID};
    int dx{0}, dy{0};
};
HandheldKey handheldKeyBinding(KeyCode k);
std::string handheldFooter();

// the emulated handheld in a host-drawn window
class HandheldView : public CanvasWindowListener, public embedded::EmbeddedHost::Listener
{
  public:
    HandheldView(Platform &platform, PluginInstance &instance, std::function<void()> onClosed,
                 std::function<void()> onQuit);
    ~HandheldView() override;

    bool open(std::string &err);
    // releases what the view holds, then closes the window; safe to call twice
    void close();
    bool isOpen() const { return window_ != nullptr; }
    void hide();

    HandheldModel model() const;
    const HandheldLayout &layout() const { return layout_; }
    int menuSelected() const { return menuSelected_; }

    void paint(Canvas &canvas, double scale) override;
    void onMouseDown(int x, int y, MouseButton button, uint32_t mods, int clicks) override;
    void onMouseUp(int x, int y, MouseButton button, uint32_t mods) override;
    void onMouseMove(int x, int y, uint32_t mods) override;
    void onKey(KeyCode key, bool down, bool repeat, uint32_t mods) override;
    void onCloseRequested() override;

    void outputsChanged() override;
    void displayPresented(clap_id display) override;
    void focusChanged(clap_id panel, bool focused) override;

  private:
    enum Hold : uint8_t
    {
        kByKey = 1,
        kByMouse = 2
    };

    embedded::EmbeddedHost &host() { return instance_.embedded(); }
    const embedded::EmbeddedHost &host() const { return instance_.embedded(); }
    void invalidate();
    void hold(clap_id element, Hold by, bool down);
    void releaseAll(Hold by);
    void stickKey(const HandheldKey &k, bool down);
    void stickMouse(int index, int x, int y);
    // sends where keys or the mouse put the stick now
    void updateStick(int index);
    // the push switch of a stick, or CLAP_INVALID_ID
    clap_id pushSwitchOf(clap_id parent) const;
    void moveMenu(int steps);
    void toggleSuspend();
    void setMenu(bool open);
    void menuKey(const HandheldKey &k);
    void activateMenu(int index);
    void updateShake();

    Platform &platform_;
    PluginInstance &instance_;
    std::function<void()> onClosed_;
    std::function<void()> onQuit_;
    std::unique_ptr<CanvasWindow> window_;
    bool listening_{false};
    bool visible_{false};
    HandheldLayout layout_;

    std::vector<uint8_t> holds_;
    int menuSelected_{0};

    clap_id mouseButton_{CLAP_INVALID_ID};
    clap_id mousePush_{CLAP_INVALID_ID};

    // by element index: directions held by keys, and the mouse's pull
    struct StickDrive
    {
        uint8_t keys{0};
        bool mouse{false};
        double x{0}, y{0};
    };
    std::vector<StickDrive> sticks_;
    int dragStick_{-1};

    // the case drawn once per scale; the parts go over a copy of it
    Canvas case_;
    double caseScale_{0};

    MainLoop::TimerId shakeTimer_{0};
    int shakeX_{0}, shakeY_{0};
    uint32_t shakePhase_{0};
};

} // namespace deh

#endif // DEH_APP_HANDHELD_VIEW_H
