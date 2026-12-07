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

#ifndef DEH_CORE_SHARED_LIBRARY_H
#define DEH_CORE_SHARED_LIBRARY_H

#include <memory>
#include <string>

namespace deh
{

// a loaded plugin binary: a CFBundle on macOS, a dll on windows, a dlopen'd .so elsewhere
class SharedLibrary
{
  public:
    virtual ~SharedLibrary() = default;
    virtual void *symbol(const char *name) = 0;

    static std::unique_ptr<SharedLibrary> open(const std::string &path, std::string &err);
};

} // namespace deh

#endif // DEH_CORE_SHARED_LIBRARY_H
