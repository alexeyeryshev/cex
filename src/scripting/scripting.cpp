#include "scripting.hpp"

#include "../base/cf.hpp"
#include "../base/files.hpp"
#include "../base/log.hpp"
#include "config.hpp"
#include "engine.hpp"

#include <CoreServices/CoreServices.h>
#include <algorithm>
#include <set>

namespace cex {
namespace {

constexpr size_t kMaxSteps = 32, kMaxOutput = 64 << 10;
constexpr auto   kLoadLimit = 2000ms, kTransformLimit = 500ms, kCommandLimit = 1000ms;

std::string spongebob_case(std::string_view text) {
    std::string out(text);
    bool        upper = false;
    for (char & c : out)
        if (is_alpha(c)) c = std::exchange(upper, !upper) ? upper_ascii(c) : lower_ascii(c);
    return out;
}
// Keeps `...`, `?`, `!`, and the white space at the end.
std::string without_final_period(std::string_view text) {
    const auto end = text.find_last_not_of(" \t\r\n") + 1;
    auto       body = text.substr(0, end);
    if (body.ends_with("...")) return std::string(text);
    constexpr std::string_view kMarks[] = { ".", ",", ";", ":", "。", "、", "，", "；", "：" };
    for (auto mark = std::begin(kMarks); mark != std::end(kMarks);) {
        mark = std::ranges::find_if(kMarks, [&](auto m) { return body.ends_with(m); });
        if (mark != std::end(kMarks)) body.remove_suffix(mark->size());
    }
    return std::format("{}{}", body, text.substr(end));
}
constexpr BuiltIn kBuiltIns[] = {
    { "lowercase", "Lowercase", lower },
    { "spongebob-case", "SpongeBob case", spongebob_case },
    { "no-trailing-punctuation", "No final period", without_final_period },
};
const BuiltIn * built_in(std::string_view id) {
    const auto at = std::ranges::find(kBuiltIns, id, &BuiltIn::id);
    return at == std::end(kBuiltIns) ? nullptr : at;
}

std::vector<std::string> steps_of(std::string_view chain) {
    std::vector<std::string> steps;
    if (chain = trim(chain); chain == "none" || chain == "off") return steps;
    for (const auto part : split(chain, ','))
        if (const auto id = trim(part); !id.empty() && steps.size() < kMaxSteps) steps.emplace_back(id);
    return steps;
}

// Calls `changed` on the queue after a change of a file in the folders.
class Watch : NoCopy {
  public:
    Watch(SerialQueue & queue, const std::set<std::string> & folders, FSEventStreamEventId since, Fn<void()> changed) : changed_(std::move(changed)) {
        const Cf<CFMutableArrayRef> paths(CFArrayCreateMutable(nullptr, 0, &kCFTypeArrayCallBacks));
        for (const auto & folder : folders)
            if (const Cf<CFStringRef> path(CFStringCreateWithFileSystemRepresentation(nullptr, folder.c_str())); path) CFArrayAppendValue(paths.get(), path.get());
        FSEventStreamContext context{ .info = this };
        stream_ = FSEventStreamCreate(nullptr, receive, &context, paths.get(), since, 0.35, kFSEventStreamCreateFlagFileEvents | kFSEventStreamCreateFlagWatchRoot);
        FSEventStreamSetDispatchQueue(stream_, queue.handle());
        FSEventStreamStart(stream_);
    }
    ~Watch() {
        FSEventStreamStop(stream_);
        FSEventStreamInvalidate(stream_);
        FSEventStreamRelease(stream_);
    }

  private:
    static void receive(ConstFSEventStreamRef, void * self, size_t count, void *, const FSEventStreamEventFlags * flags, const FSEventStreamEventId *) {
        if (std::ranges::any_of(std::span(flags, count), [](auto f) { return f != kFSEventStreamEventFlagHistoryDone; })) static_cast<Watch *>(self)->changed_();
    }
    Fn<void()>       changed_;
    FSEventStreamRef stream_;
};

}  // namespace

std::span<const BuiltIn> built_in_transformations() { return kBuiltIns; }

std::string script_folder() {
    for (const auto name : { "CEX_CONFIG_DIR", "HEX_CONFIG_DIR" })
        if (auto folder = std::string(trim(environment(name))); !folder.empty()) return folder;
    auto own = home_path(".config/cex"), hex = home_path(".config/hex");
    return !file_exists(own) && file_exists(hex) ? hex : own;
}

// The files, the watch, and JavaScriptCore. All of it lives on the queue.
class Scripting::Worker : NoCopy {
  public:
    Worker(SerialQueue & queue, ScriptOptions options) : queue_(queue), options_(std::move(options)) {}

    // Then the engine has the last good config. There is no engine if there is no config.
    Result<> prepare() {
        if (!fresh_ || (!status_.error.empty() && approved(status_.hash) != status_.approved)) refresh();
        if (!config_.files.empty() && (!engine_ || engine_->dead()))
            if (const auto lists = start(config_); !lists) return std::unexpected(lists.error());
        rest();
        return engine_ || status_.error.empty() ? Result<>() : fail("{}", status_.error);
    }
    void call(const char * event, const std::vector<std::string> & values, Engine::Answer answer) {
        const bool command = event == std::string_view("command");
        if (const auto ok = prepare(); !ok) return answer(std::unexpected(ok.error()));
        if (command && status_.commands.empty()) return answer("{}");
        if (!engine_) return answer(fail("Error: {} has no cex.config.ts", options_.folder));
        const auto own   = std::ranges::find(status_.transformations, values[0], &ScriptTransformation::id);
        const auto limit = command ? kCommandLimit : own != status_.transformations.end() && own->timeout ? std::chrono::milliseconds(own->timeout) : kTransformLimit;
        engine_->call(event, values, limit, [answer = std::move(answer)](Result<std::string> result) {
            if (result && result->size() > kMaxOutput) result = fail("Error: script output ({} bytes) exceeded {}-byte buffer", result->size(), kMaxOutput);
            answer(std::move(result));
        });
    }
    ScriptStatus status() {
        (void)prepare();
        return status_;
    }

  private:
    bool approved(std::string_view hash) const {
        const auto file = json::parse(read_file(options_.trust_file, 4096).value_or(""));
        return file && !hash.empty() && file->str("approved") == hash;
    }
    // Runs a config in a new engine. The result is the JSON of its transformations and commands.
    Result<std::string> start(const ScriptConfig & config) {
        auto engine = std::make_unique<Engine>(queue_, options_.folder, [this, hash = config.hash](std::string_view what) -> Result<> {
            if (approved(hash)) return {};
            return fail("{} needs approval for this config (hash {})", what == "exec" ? "node:child_process" : "fetch", hash);
        });
        auto lists = engine->load(config.files, kLoadLimit);
        if (lists) engine_ = std::move(engine);
        return lists;
    }
    // Reads the files again. The last good config stays if the new one has an error.
    void refresh() {
        const auto since  = options_.watch ? FSEventsGetCurrentEventId() : 0;
        auto       config = read_config(options_.folder);
        status_.error     = config ? "" : config.error().message;
        if (config && config->files.empty()) {
            engine_.reset(), watch_.reset(), folders_.clear();
            config_ = {}, status_ = {}, fresh_ = false;  // The next use looks again.
            return;
        }
        std::set<std::string> folders{ real_path(options_.folder) };
        for (const auto & file : (config ? *config : config_).files) folders.insert(folder_of(real_path(options_.folder + "/" + file.name)));

        if (config) status_.hash = config->hash, status_.fetch = config->fetch, status_.exec = config->exec, status_.approved = approved(config->hash);
        if (config && config->hash != config_.hash) {
            if (const auto lists = start(*config)) {
                from_json(json::parse(*lists).value_or(json::Value{}), status_);
                config_       = std::move(*config);
                status_.entry = config_.files[0].name, ++status_.generation;
            } else {
                status_.error = lists.error().message;
            }
        }
        log("scripts: {}", status_.error.empty() ? std::format("config {}", status_.generation) : status_.error);
        fresh_ = true;
        if (!options_.watch || folders == folders_) return;
        folders_ = std::move(folders);
        watch_   = std::make_unique<Watch>(queue_, folders_, since, [this] {
            queue_.run([this, alive = alive_.weak()] {  // Later, because `refresh` can replace the watch that calls.
                if (!alive.expired()) refresh(), rest();
            });
        });
    }
    void rest() {
        queue_.run_after(options_.idle, [this, use = ++uses_, alive = alive_.weak()] {
            if (!alive.expired() && use == uses_) engine_.reset();
        });
    }

    SerialQueue &           queue_;
    const ScriptOptions     options_;
    bool                    fresh_ = false;  // The state is the state of the files.
    int                     uses_  = 0;
    ScriptConfig            config_;  // The last good config.
    ScriptStatus            status_;
    std::unique_ptr<Engine> engine_;
    std::set<std::string>   folders_;
    std::unique_ptr<Watch>  watch_;
    Alive                   alive_;
};

Scripting::Scripting(ScriptOptions options) : trust_file_(options.trust_file), worker_(std::make_unique<Worker>(queue_, std::move(options))) {}
Scripting::~Scripting() {
    queue_.run_and_wait([this] { worker_.reset(); });  // After all calls. A call that waits gets an error.
}

Later<Result<std::string>> Scripting::call(const char * event, std::vector<std::string> values) {
    const Later<Result<std::string>> answer;
    queue_.run([worker = worker_.get(), event, values = std::move(values), answer] {
        worker->call(event, values, [answer](Result<std::string> result) { answer.send(std::move(result)); });
    });
    return answer;
}
Task<std::string> Scripting::transform(std::string chain, std::string text, ScriptContext context) {
    const auto alive = alive_.weak();
    const auto steps = steps_of(chain);
    if (steps.empty() || text.empty()) co_return text;
    const bool space = text.starts_with(' ');  // The text continues the last one. The script does not see this space.
    text.erase(0, space);
    for (const auto & id : steps) {
        if (const auto * own = built_in(id)) {
            text = own->run(text);
            continue;
        }
        auto result = co_await call("transform", { id, text, to_json(context) });
        if (alive.expired()) break;
        if (result) text = std::move(*result);
        else failed(id, result.error());
    }
    if (space && !text.empty() && text[0] != ' ' && text[0] != '\n') text.insert(0, 1, ' ');
    co_return text;
}
Task<Result<ScriptMatch>> Scripting::match_command(std::string phrase, ScriptContext context) {
    const auto result = co_await call("command", { std::move(phrase), to_json(context) });
    if (!result) co_return std::unexpected(result.error());
    co_return from_json<ScriptMatch>(*result).value_or(ScriptMatch{});
}
void Scripting::prepare(std::string_view chain) {
    if (!std::ranges::all_of(steps_of(chain), built_in)) queue_.run([worker = worker_.get()] { (void)worker->prepare(); });
}
Task<ScriptStatus> Scripting::status() {
    const Later<ScriptStatus> answer;
    queue_.run([worker = worker_.get(), answer] { answer.send(worker->status()); });
    co_return co_await answer;
}
Result<> Scripting::approve(std::string_view hash) { return write_file(trust_file_, std::format("{{\"approved\":\"{}\"}}\n", hash)); }

}  // namespace cex
