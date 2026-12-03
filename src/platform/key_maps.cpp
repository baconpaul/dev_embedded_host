#include "key_maps.h"

namespace deh
{

KeyCode keyFromMacKeyCode(uint16_t keyCode)
{
    switch (keyCode) {
    case 0x00:
        return KeyCode::A;
    case 0x01:
        return KeyCode::S;
    case 0x02:
        return KeyCode::D;
    case 0x03:
        return KeyCode::F;
    case 0x04:
        return KeyCode::H;
    case 0x05:
        return KeyCode::G;
    case 0x06:
        return KeyCode::Z;
    case 0x07:
        return KeyCode::X;
    case 0x08:
        return KeyCode::C;
    case 0x09:
        return KeyCode::V;
    case 0x0B:
        return KeyCode::B;
    case 0x0C:
        return KeyCode::Q;
    case 0x0D:
        return KeyCode::W;
    case 0x0E:
        return KeyCode::E;
    case 0x0F:
        return KeyCode::R;
    case 0x10:
        return KeyCode::Y;
    case 0x11:
        return KeyCode::T;
    case 0x12:
        return KeyCode::Digit1;
    case 0x13:
        return KeyCode::Digit2;
    case 0x14:
        return KeyCode::Digit3;
    case 0x15:
        return KeyCode::Digit4;
    case 0x16:
        return KeyCode::Digit6;
    case 0x17:
        return KeyCode::Digit5;
    case 0x18:
        return KeyCode::Equal;
    case 0x19:
        return KeyCode::Digit9;
    case 0x1A:
        return KeyCode::Digit7;
    case 0x1B:
        return KeyCode::Minus;
    case 0x1C:
        return KeyCode::Digit8;
    case 0x1D:
        return KeyCode::Digit0;
    case 0x1E:
        return KeyCode::RightBracket;
    case 0x1F:
        return KeyCode::O;
    case 0x20:
        return KeyCode::U;
    case 0x21:
        return KeyCode::LeftBracket;
    case 0x22:
        return KeyCode::I;
    case 0x23:
        return KeyCode::P;
    case 0x24:
    case 0x4C:
        return KeyCode::Return;
    case 0x25:
        return KeyCode::L;
    case 0x26:
        return KeyCode::J;
    case 0x28:
        return KeyCode::K;
    case 0x2A:
        return KeyCode::Backslash;
    case 0x2B:
        return KeyCode::Comma;
    case 0x2C:
        return KeyCode::Slash;
    case 0x2D:
        return KeyCode::N;
    case 0x2E:
        return KeyCode::M;
    case 0x2F:
        return KeyCode::Period;
    case 0x30:
        return KeyCode::Tab;
    case 0x31:
        return KeyCode::Space;
    case 0x33:
        return KeyCode::Backspace;
    case 0x35:
        return KeyCode::Escape;
    case 0x38:
        return KeyCode::LeftShift;
    case 0x3C:
        return KeyCode::RightShift;
    case 0x7A:
        return KeyCode::F1;
    case 0x78:
        return KeyCode::F2;
    case 0x63:
        return KeyCode::F3;
    case 0x76:
        return KeyCode::F4;
    case 0x60:
        return KeyCode::F5;
    case 0x61:
        return KeyCode::F6;
    case 0x62:
        return KeyCode::F7;
    case 0x64:
        return KeyCode::F8;
    case 0x65:
        return KeyCode::F9;
    case 0x6D:
        return KeyCode::F10;
    case 0x67:
        return KeyCode::F11;
    case 0x6F:
        return KeyCode::F12;
    case 0x7B:
        return KeyCode::Left;
    case 0x7C:
        return KeyCode::Right;
    case 0x7D:
        return KeyCode::Down;
    case 0x7E:
        return KeyCode::Up;
    default:
        return KeyCode::Unknown;
    }
}

KeyCode keyFromX11Keysym(uint32_t keysym)
{
    if (keysym >= 'a' && keysym <= 'z')
        return (KeyCode)((uint32_t)KeyCode::A + keysym - 'a');
    if (keysym >= 'A' && keysym <= 'Z')
        return (KeyCode)((uint32_t)KeyCode::A + keysym - 'A');
    if (keysym >= '0' && keysym <= '9')
        return (KeyCode)((uint32_t)KeyCode::Digit0 + keysym - '0');
    // XK_F1 .. XK_F12
    if (keysym >= 0xffbe && keysym <= 0xffc9)
        return (KeyCode)((uint32_t)KeyCode::F1 + keysym - 0xffbe);
    switch (keysym) {
    case 0xff51:
        return KeyCode::Left;
    case 0xff52:
        return KeyCode::Up;
    case 0xff53:
        return KeyCode::Right;
    case 0xff54:
        return KeyCode::Down;
    case 0xff0d: // Return
    case 0xff8d: // KP_Enter
        return KeyCode::Return;
    case 0xff1b:
        return KeyCode::Escape;
    case 0x20:
        return KeyCode::Space;
    case 0xff09: // Tab
    case 0xfe20: // ISO_Left_Tab
        return KeyCode::Tab;
    case 0xff08:
        return KeyCode::Backspace;
    case 0xffe1:
        return KeyCode::LeftShift;
    case 0xffe2:
        return KeyCode::RightShift;
    case 0x5b:
        return KeyCode::LeftBracket;
    case 0x5d:
        return KeyCode::RightBracket;
    case 0x5c:
        return KeyCode::Backslash;
    case 0x2c:
        return KeyCode::Comma;
    case 0x2e:
        return KeyCode::Period;
    case 0x2f:
        return KeyCode::Slash;
    case 0x2d:
        return KeyCode::Minus;
    case 0x3d:
        return KeyCode::Equal;
    default:
        return KeyCode::Unknown;
    }
}

} // namespace deh
