#include "midi_input.h"

#include <algorithm>
#include <cctype>

namespace deh
{

namespace
{
std::string lower(std::string s)
{
    std::transform(s.begin(), s.end(), s.begin(),
                   [](unsigned char c) { return (char)std::tolower(c); });
    return s;
}
} // namespace

MidiSelection MidiSelection::parse(const std::string &s)
{
    MidiSelection r;
    if (s.empty() || s == "all")
        return r;
    if (s == "none") {
        r.mode = Mode::None;
        return r;
    }
    if (std::all_of(s.begin(), s.end(), [](unsigned char c) { return std::isdigit(c); })) {
        r.mode = Mode::Index;
        r.index = std::stoul(s);
        return r;
    }
    r.mode = Mode::Name;
    r.name = s;
    return r;
}

bool MidiSelection::matches(size_t sourceIndex, const std::string &sourceName) const
{
    switch (mode) {
    case Mode::All:
        return true;
    case Mode::None:
        return false;
    case Mode::Index:
        return sourceIndex == index;
    case Mode::Name:
        return lower(sourceName).find(lower(name)) != std::string::npos;
    }
    return false;
}

} // namespace deh
