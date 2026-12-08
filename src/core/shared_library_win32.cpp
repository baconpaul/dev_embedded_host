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

#include <windows.h>

#include <filesystem>

namespace deh
{
namespace
{
class Win32Library : public SharedLibrary
{
  public:
    explicit Win32Library(HMODULE h) : handle_(h) {}
    ~Win32Library() override { FreeLibrary(handle_); }

    void *symbol(const char *name) override
    {
        return reinterpret_cast<void *>(GetProcAddress(handle_, name));
    }

  private:
    HMODULE handle_;
};

std::wstring widen(const std::string &s)
{
    if (s.empty())
        return {};
    int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0);
    std::wstring w((size_t)n, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), w.data(), n);
    return w;
}

std::string lastErrorText(DWORD code)
{
    wchar_t *buf = nullptr;
    DWORD n = FormatMessageW(FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM |
                                 FORMAT_MESSAGE_IGNORE_INSERTS,
                             nullptr, code, 0, reinterpret_cast<wchar_t *>(&buf), 0, nullptr);
    std::string r;
    if (n && buf) {
        int len = WideCharToMultiByte(CP_UTF8, 0, buf, (int)n, nullptr, 0, nullptr, nullptr);
        r.resize((size_t)len);
        WideCharToMultiByte(CP_UTF8, 0, buf, (int)n, r.data(), len, nullptr, nullptr);
        while (!r.empty() && (r.back() == '\n' || r.back() == '\r' || r.back() == ' '))
            r.pop_back();
    }
    if (buf)
        LocalFree(buf);
    return r.empty() ? "error " + std::to_string(code) : r;
}
} // namespace

std::unique_ptr<SharedLibrary> SharedLibrary::open(const std::string &path, std::string &err)
{
    // paths are utf-8; absolute so a bare name is not looked up on the dll search path
    std::error_code ec;
    auto abs = std::filesystem::absolute(std::filesystem::path(widen(path)), ec);
    std::wstring wide = ec ? widen(path) : abs.wstring();
    // the plugin's own folder is searched for the dlls it depends on
    HMODULE h = LoadLibraryExW(wide.c_str(), nullptr,
                               LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_DEFAULT_DIRS);
    if (!h) {
        err = "LoadLibrary failed for " + path + ": " + lastErrorText(GetLastError());
        return nullptr;
    }
    return std::make_unique<Win32Library>(h);
}

} // namespace deh
