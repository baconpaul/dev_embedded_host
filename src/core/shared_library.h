#ifndef DEH_CORE_SHARED_LIBRARY_H
#define DEH_CORE_SHARED_LIBRARY_H

#include <memory>
#include <string>

namespace deh
{

// a loaded plugin binary: a CFBundle on macOS, a dlopen'd .so elsewhere
class SharedLibrary
{
  public:
    virtual ~SharedLibrary() = default;
    virtual void *symbol(const char *name) = 0;

    static std::unique_ptr<SharedLibrary> open(const std::string &path, std::string &err);
};

} // namespace deh

#endif // DEH_CORE_SHARED_LIBRARY_H
