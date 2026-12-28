#include "engine.hpp"

#include "../base/files.hpp"
#include "../base/paths.hpp"
#include "../base/text.hpp"

#include <JavaScriptCore/JavaScript.h>
#include <algorithm>
#include <print>

// Not in the public headers, but WebKit exports it and its own tests use it. A script such as `while (true) {}` needs it.
extern "C" void JSContextGroupSetExecutionTimeLimit(JSContextGroupRef, double seconds, bool (*ends)(JSContextRef, void *), void *);

namespace cex {
namespace {

struct Text : NoCopy {
    JSStringRef ref;
    explicit Text(const std::string & s) : ref(JSStringCreateWithUTF8CString(s.c_str())) {}
    ~Text() { JSStringRelease(ref); }
};
JSValueRef make_text(JSContextRef context, const std::string & s) { return JSValueMakeString(context, Text(s).ref); }
std::string text_of(JSContextRef context, JSValueRef value) {
    const JSStringRef text = JSValueToStringCopy(context, value, nullptr);
    if (!text) return {};
    std::string out(JSStringGetMaximumUTF8CStringSize(text), '\0');
    out.resize(std::max<size_t>(JSStringGetUTF8CString(text, out.data(), out.size()), 1) - 1);
    JSStringRelease(text);
    return repair_utf8(out);
}

}  // namespace

Engine::Engine(SerialQueue & queue, std::string folder, Fn<Result<>(std::string_view)> permission)
    : queue_(queue), folder_(std::move(folder)), permission_(std::move(permission)), group_(JSContextGroupCreate()), context_(JSGlobalContextCreateInGroup(group_, nullptr)) {
    const JSClassDefinition definition{ .className = "native", .callAsFunction = native };
    const JSClassRef        type     = JSClassCreate(&definition);
    const JSValueRef        self     = JSObjectMake(context_, type, this);
    const auto              script   = read_file(resource_path("scripting/host.js")).value_or("undefined");
    const JSValueRef        host     = JSEvaluateScript(context_, Text(script).ref, nullptr, nullptr, 1, nullptr);
    const JSObjectRef       function = host ? JSValueToObject(context_, host, nullptr) : nullptr;
    receive_ = function ? const_cast<JSObjectRef>(JSObjectCallAsFunction(context_, function, nullptr, 1, &self, nullptr)) : nullptr;
    dead_    = !receive_;
    if (receive_) JSValueProtect(context_, receive_);
    JSClassRelease(type);
}
Engine::~Engine() {
    stop();
    if (receive_) JSValueUnprotect(context_, receive_);
    JSGlobalContextRelease(context_);
    JSContextGroupRelease(group_);
}

int Engine::begin(std::string late, std::chrono::milliseconds limit, Answer answer) {
    const int id = ++last_;
    calls_.emplace(id, Call{ std::move(answer), std::format("Error: {} after {} ms", late, limit.count()) });
    JSContextGroupSetExecutionTimeLimit(group_, std::chrono::duration<double>(limit).count(), [](JSContextRef, void * self) { return static_cast<Engine *>(self)->dead_ = true; }, this);
    queue_.run_after(limit, [this, id, alive = alive_.weak()] {
        if (alive.expired() || !calls_.contains(id)) return;
        dead_ = true;
        stop();
    });
    return id;
}
void Engine::end(int id, Result<std::string> result) {
    if (auto call = calls_.extract(id)) call.mapped().answer(std::move(result));
}
void Engine::stop() {
    works_.clear();
    while (!calls_.empty()) end(calls_.begin()->first, fail("{}", calls_.begin()->second.late));
}

Result<std::string> Engine::load(const std::vector<ScriptFile> & files, std::chrono::milliseconds limit) {
    Result<std::string> result = fail("Error: JavaScriptCore does not start");
    if (dead_) return result;
    const int  id     = begin("config load timed out", limit, [&](Result<std::string> answer) { result = std::move(answer); });
    JSValueRef error  = nullptr;
    for (const auto & file : files) {
        const JSValueRef run = JSEvaluateScript(context_, Text(file.code).ref, nullptr, Text(file.name).ref, 1, &error);
        if (error) break;
        receive("file", 0, { make_text(context_, file.name), make_text(context_, file.imports), run });
    }
    error ? receive("failed", id, { error }) : receive("load", id);
    end(id, fail("Error: the config did not load"));  // The answer is here already, because a config cannot wait.
    return result;
}
void Engine::call(const char * event, const std::vector<std::string> & values, std::chrono::milliseconds limit, Answer answer) {
    const int  id = begin("timed out", limit, std::move(answer));
    const auto text = [&](size_t i) { return i < values.size() ? make_text(context_, values[i]) : JSValueMakeUndefined(context_); };
    receive(event, id, { text(0), text(1), text(2) });
}
void Engine::receive(const char * event, int id, std::initializer_list<JSValueRef> values) {
    // The garbage collector finds values on the stack, but not in a vector.
    JSValueRef arguments[5] = { make_text(context_, event), JSValueMakeNumber(context_, id) };
    std::ranges::copy(values, arguments + 2);
    JSObjectCallAsFunction(context_, receive_, nullptr, 2 + values.size(), arguments, nullptr);
    if (dead_) stop();
}

JSValueRef Engine::native(JSContextRef context, JSObjectRef function, JSObjectRef, size_t count, const JSValueRef * values, JSValueRef * exception) {
    auto &     self   = *static_cast<Engine *>(JSObjectGetPrivate(function));
    const auto result = count == 3 ? self.request(text_of(context, values[0]), static_cast<int>(JSValueToNumber(context, values[1], nullptr)), text_of(context, values[2])) : Result<>();
    if (!result) {
        const JSValueRef message = make_text(context, result.error().message);
        *exception               = JSObjectMakeError(context, 1, &message, nullptr);
    }
    return JSValueMakeUndefined(context);
}
Result<> Engine::request(std::string_view kind, int id, std::string text) {
    const auto alive = alive_.weak();
    const auto later = [this, id, alive](std::string value) {
        queue_.run([this, id, alive, value = std::move(value)] {
            if (!alive.expired()) reply(id, value);
        });
    };
    if (kind == "result") end(id, std::move(text));
    else if (kind == "error") end(id, fail("{}", text));
    else if (kind == "stop") works_.erase(id);
    else if (kind == "print") std::println(stderr, "[cex:script] {}", cut(text, 512));
    else if (kind == "timer")
        queue_.run_after(std::chrono::milliseconds(parse_number<int>(text).value_or(0)), [this, id, alive] {
            if (!alive.expired()) reply(id, "");
        });
    else if (auto allowed = permission_(kind); !allowed) return allowed;
    else works_.emplace(id, kind == "exec" ? run_program(text, folder_, later) : fetch(text, later));
    return {};
}
void Engine::reply(int id, const std::string & value) {
    works_.erase(id);
    if (!dead_) receive("reply", id, { make_text(context_, value) });
}

}  // namespace cex
