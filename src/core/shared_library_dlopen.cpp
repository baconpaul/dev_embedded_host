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

#include "shared_library.h"

#include <dlfcn.h>

#include <filesystem>

namespace deh
{
namespace
{
class DlLibrary : public SharedLibrary
{
  public:
    explicit DlLibrary(void *h) : handle_(h) {}
    ~DlLibrary() override { dlclose(handle_); }

    void *symbol(const char *name) override { return dlsym(handle_, name); }

  private:
    void *handle_;
};
} // namespace

std::unique_ptr<SharedLibrary> SharedLibrary::open(const std::string &path, std::string &err)
{
    // a bare name would go through the library search path instead of the current directory
    std::error_code ec;
    auto abs = std::filesystem::absolute(path, ec);
    void *h = dlopen(ec ? path.c_str() : abs.c_str(), RTLD_LOCAL | RTLD_NOW);
    if (!h) {
        const char *e = dlerror();
        err = std::string("dlopen failed: ") + (e ? e : path);
        return nullptr;
    }
    return std::make_unique<DlLibrary>(h);
}

} // namespace deh
