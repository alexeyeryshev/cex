// One config in JavaScriptCore. Only `Scripting` uses this class, and only on its queue.
//
// The two sides exchange texts and numbers; resources/scripting/host.js describes them. A script cannot stop the app: after
// its time limit, JavaScriptCore ends the code, and the engine is `dead`. Then a new engine must replace it.
#pragma once
#include "../base/async.hpp"
#include "config.hpp"
#include "outside.hpp"

#include <map>

using JSContextGroupRef  = const struct OpaqueJSContextGroup *;
using JSGlobalContextRef = struct OpaqueJSContext *;
using JSContextRef       = const struct OpaqueJSContext *;
using JSObjectRef        = struct OpaqueJSValue *;
using JSValueRef         = const struct OpaqueJSValue *;

namespace cex {

class Engine : NoCopy {
  public:
    using Answer = Fn<void(Result<std::string>)>;
    // `permission` gets "exec" or "fetch" before each use.
    Engine(SerialQueue & queue, std::string folder, Fn<Result<>(std::string_view)> permission);
    ~Engine();

    // Runs the config, which is the first file. The result is the list of its transformations and commands, as JSON.
    Result<std::string> load(const std::vector<ScriptFile> & files, std::chrono::milliseconds limit);
    void call(const char * event, const std::vector<std::string> & values, std::chrono::milliseconds limit, Answer answer);
    [[nodiscard]] bool dead() const { return dead_; }

  private:
    struct Call {
        Answer      answer;
        std::string late;  // The error after the time limit.
    };
    int      begin(std::string late, std::chrono::milliseconds limit, Answer answer);
    void     end(int id, Result<std::string> result);
    void     stop();
    void     receive(const char * event, int id, std::initializer_list<JSValueRef> values = {});
    Result<> request(std::string_view kind, int id, std::string text);
    void     reply(int id, const std::string & value);
    static JSValueRef native(JSContextRef, JSObjectRef, JSObjectRef, size_t, const JSValueRef *, JSValueRef *);

    SerialQueue &                      queue_;
    std::string                        folder_;
    Fn<Result<>(std::string_view)>     permission_;
    JSContextGroupRef                  group_;
    JSGlobalContextRef                 context_;
    JSObjectRef                        receive_ = nullptr;
    std::map<int, Call>                calls_;
    std::map<int, Work>                works_;
    int                                last_ = 0;
    bool                               dead_ = false;
    Alive                              alive_;
};

}  // namespace cex
