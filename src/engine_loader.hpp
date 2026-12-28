// Loads libcexengine.dylib from the app bundle on first use.
#pragma once
#include "engine_api.h"
#include "paths.hpp"

#include <dlfcn.h>

#include <string>

namespace cex {

struct EngineApi {
    decltype(&cex_engine_open)            open            = nullptr;
    decltype(&cex_engine_close)           close           = nullptr;
    decltype(&cex_engine_run)             run             = nullptr;
    decltype(&cex_engine_transcribe_file) transcribe_file = nullptr;

    // Returns null and fills `error` if the dylib is missing or damaged.
    static const EngineApi * load(std::string & error) {
        static EngineApi api;
        if (api.open) return &api;
        void * lib = ::dlopen((executable_dir() + "/../Frameworks/libcexengine.dylib").c_str(), RTLD_NOW | RTLD_LOCAL);
        if (!lib) return error = ::dlerror(), nullptr;
        EngineApi  a;
        const auto bind = [&]<class F>(F & f, const char * name) { return (f = reinterpret_cast<F>(::dlsym(lib, name))) != nullptr; };
        if (!bind(a.open, "cex_engine_open") || !bind(a.close, "cex_engine_close") || !bind(a.run, "cex_engine_run") ||
            !bind(a.transcribe_file, "cex_engine_transcribe_file"))
            return error = "libcexengine.dylib does not match this version of Cex", nullptr;
        api = a;
        return &api;
    }
};

}  // namespace cex
