#include "shared_library.h"

#include <dlfcn.h>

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
    void *h = dlopen(path.c_str(), RTLD_LOCAL | RTLD_NOW);
    if (!h) {
        const char *e = dlerror();
        err = std::string("dlopen failed: ") + (e ? e : path);
        return nullptr;
    }
    return std::make_unique<DlLibrary>(h);
}

} // namespace deh
