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

#include <CoreFoundation/CoreFoundation.h>

#include <sys/stat.h>

namespace deh
{
namespace
{
class BundleLibrary : public SharedLibrary
{
  public:
    explicit BundleLibrary(CFBundleRef b) : bundle_(b) {}
    ~BundleLibrary() override { CFRelease(bundle_); }

    void *symbol(const char *name) override
    {
        auto s = CFStringCreateWithCString(nullptr, name, kCFStringEncodingUTF8);
        void *p = CFBundleGetDataPointerForName(bundle_, s);
        CFRelease(s);
        return p;
    }

  private:
    CFBundleRef bundle_;
};
} // namespace

std::unique_ptr<SharedLibrary> SharedLibrary::open(const std::string &path, std::string &err)
{
    struct stat st{};
    if (stat(path.c_str(), &st) != 0) {
        err = "no such file: " + path;
        return nullptr;
    }
    if (!S_ISDIR(st.st_mode)) {
        err = "not a bundle directory: " + path;
        return nullptr;
    }
    auto url = CFURLCreateFromFileSystemRepresentation(
        nullptr, reinterpret_cast<const UInt8 *>(path.c_str()), (CFIndex)path.size(), true);
    if (!url) {
        err = "bad path: " + path;
        return nullptr;
    }
    auto bundle = CFBundleCreate(nullptr, url);
    CFRelease(url);
    if (!bundle) {
        err = "could not open bundle: " + path;
        return nullptr;
    }
    CFErrorRef cfErr = nullptr;
    if (!CFBundleLoadExecutableAndReturnError(bundle, &cfErr)) {
        err = "could not load bundle executable: " + path;
        if (cfErr) {
            auto desc = CFErrorCopyDescription(cfErr);
            char buf[512];
            if (desc && CFStringGetCString(desc, buf, sizeof(buf), kCFStringEncodingUTF8))
                err += std::string(" (") + buf + ")";
            if (desc)
                CFRelease(desc);
            CFRelease(cfErr);
        }
        CFRelease(bundle);
        return nullptr;
    }
    return std::make_unique<BundleLibrary>(bundle);
}

} // namespace deh
