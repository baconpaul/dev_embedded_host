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

#ifndef DEH_APP_TEXT_H
#define DEH_APP_TEXT_H

#include <cstring>
#include <string>
#include <vector>

namespace deh
{

// a char array the plugin filled, which may lack its terminator
template <size_t N> std::string fixedString(const char (&s)[N])
{
    return std::string(s, strnlen(s, N));
}

std::string joined(const std::vector<std::string> &v, const char *sep = ", ");

} // namespace deh

#endif // DEH_APP_TEXT_H
