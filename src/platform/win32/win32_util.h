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

#ifndef DEH_PLATFORM_WIN32_WIN32_UTIL_H
#define DEH_PLATFORM_WIN32_WIN32_UTIL_H

#include <windows.h>

#include <cstdint>
#include <string>

namespace deh::win32
{

inline std::wstring widen(const std::string &s)
{
    if (s.empty())
        return {};
    int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0);
    std::wstring w((size_t)n, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), w.data(), n);
    return w;
}

inline std::string narrow(const wchar_t *s, int len = -1)
{
    if (!s)
        return {};
    if (len < 0)
        len = (int)wcslen(s);
    if (len == 0)
        return {};
    int n = WideCharToMultiByte(CP_UTF8, 0, s, len, nullptr, 0, nullptr, nullptr);
    std::string r((size_t)n, '\0');
    WideCharToMultiByte(CP_UTF8, 0, s, len, r.data(), n, nullptr, nullptr);
    return r;
}

// the performance counter, the host clock midi and audio share
inline uint64_t qpcNow()
{
    LARGE_INTEGER c{};
    QueryPerformanceCounter(&c);
    return (uint64_t)c.QuadPart;
}

inline double qpcFrequency()
{
    LARGE_INTEGER f{};
    QueryPerformanceFrequency(&f);
    return (double)f.QuadPart;
}

} // namespace deh::win32

#endif // DEH_PLATFORM_WIN32_WIN32_UTIL_H
