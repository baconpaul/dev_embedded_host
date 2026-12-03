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

#include "text.h"

namespace deh
{

std::string joined(const std::vector<std::string> &v, const char *sep)
{
    std::string s;
    for (auto &x : v)
        s += (s.empty() ? "" : sep) + x;
    return s;
}

} // namespace deh
