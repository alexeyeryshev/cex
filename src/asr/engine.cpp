#include "engine.hpp"

#include "../base/paths.hpp"

#include <dlfcn.h>
#include <mutex>

namespace cex {

Result<const EngineLibrary *> EngineLibrary::load() {
    static std::mutex            lock;
    static const EngineLibrary * library = nullptr;
    const std::lock_guard        guard(lock);
    if (library) return library;
    void * handle = ::dlopen((executable_dir() + "/../Frameworks/libcexengine.dylib").c_str(), RTLD_NOW | RTLD_LOCAL);
    if (!handle) return fail("{}", ::dlerror());
    library = static_cast<const EngineLibrary *>(::dlsym(handle, "cex_engine_library"));
    if (!library) return fail("libcexengine.dylib does not match this version of Cex");
    return library;
}

}  // namespace cex
