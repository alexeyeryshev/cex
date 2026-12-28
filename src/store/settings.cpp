#include "settings.hpp"

#include "../base/files.hpp"
#include "../base/log.hpp"

#include <fcntl.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>

namespace cex {
namespace {

template <class T> std::string to_text(const T & v) {
    if constexpr (std::same_as<T, bool>) return v ? "1" : "0";
    else if constexpr (std::is_arithmetic_v<T>) return std::format("{}", v);
    else if constexpr (std::same_as<T, std::string>) return v;
    else if constexpr (Named<T>) return std::string(name_of(v));
    else if constexpr (Textual<T>) return v.text();
    else if constexpr (std::same_as<T, std::optional<Binding>>) return v ? v->text() : "none";
    else if constexpr (std::same_as<T, std::optional<bool>>) return v ? to_text(*v) : "auto";
    else if constexpr (std::same_as<T, std::vector<std::string>>) return join(v, ",");
    else if constexpr (requires { print_rules(v); }) return print_rules(v);
    else return to_json(v);
}

template <class T> std::optional<T> from_text(std::string_view raw) {
    const std::string s = lower_ascii(trim(raw));
    if constexpr (std::same_as<T, bool>) {
        if (s == "1" || s == "true" || s == "yes" || s == "on") return true;
        if (s == "0" || s == "false" || s == "no" || s == "off") return false;
        return {};
    } else if constexpr (std::same_as<T, double>) {
        return parse_double(s);
    } else if constexpr (std::is_arithmetic_v<T>) {
        return parse_number<T>(s);
    } else if constexpr (std::same_as<T, std::string>) {
        return std::string(raw);
    } else if constexpr (Named<T>) {
        return parse_name<T>(s);
    } else if constexpr (Textual<T>) {
        return T::parse(raw);
    } else if constexpr (std::same_as<T, std::optional<Binding>>) {
        if (s.empty() || s == "none" || s == "off" || s == "disabled") return T{};
        const auto b = Binding::parse(raw);
        return b ? std::optional<T>(b) : std::nullopt;
    } else if constexpr (std::same_as<T, std::optional<bool>>) {
        if (s.empty() || s == "auto") return T{};
        const auto b = from_text<bool>(raw);
        return b ? std::optional<T>(b) : std::nullopt;
    } else if constexpr (std::same_as<T, std::vector<std::string>>) {
        T out;
        for (const auto part : split(raw, ','))
            if (!trim(part).empty()) out.emplace_back(trim(part));
        return out;
    } else if constexpr (std::same_as<T, std::vector<Replacement>>) {
        return parse_replacements(raw);
    } else if constexpr (std::same_as<T, std::vector<Snippet>>) {
        return parse_snippets(raw);
    } else {
        return from_json<T>(raw);
    }
}

// " (expected png|jpg)", without the aliases. Empty if the type has no list of values.
template <class T> std::string expected_text() {
    if constexpr (std::same_as<T, bool>) {
        return " (expected true|false)";
    } else if constexpr (Named<T>) {
        std::string out;
        for (const auto & [value, name] : kNames<T>)
            if (name == name_of(value)) std::format_to(std::back_inserter(out), "{}{}", out.empty() ? "" : "|", name);
        return std::format(" (expected {})", out);
    } else if constexpr (std::same_as<T, Binding>) {
        return " (expected option-auto|option|right-option|both-options|cmd-shift|fn or -tap/-auto/-2x)";
    } else {
        return {};
    }
}

std::string to_file_text(const Settings & s, const json::Object & unknown) {
    static const Settings defaults;
    std::string           out;
    const auto            add = [&](std::string_view key, const std::string & value) { std::format_to(std::back_inserter(out), "{}  {}: {}", out.empty() ? "" : ",\n", json::quote(key), value); };
    for_each_field<Settings>([&](const auto & f) {
        if (s.*f.member != defaults.*f.member) add(f.name, to_json(s.*f.member));
    });
    for (const auto & [key, value] : unknown) add(key, json::print(value));
    return "{\n" + out + "\n}\n";
}

}  // namespace

std::optional<int64_t> cutoff(Retention r, int64_t now_ms) {
    constexpr int64_t day = 24 * 60 * 60 * 1000;
    switch (r) {
        case Retention::day: return now_ms - day;
        case Retention::week: return now_ms - 7 * day;
        case Retention::month: return now_ms - 30 * day;
        case Retention::off:
        case Retention::forever: break;
    }
    return {};
}
bool same_app(std::string_view a, std::string_view b) {
    constexpr std::pair<std::string_view, std::string_view> kSame[] = {
        { "com.kitlangton.opencode-rune", "anomaly.opencode-rune" }, { "com.kitlangton.opencode-rune-desktop", "anomaly.opencode-rune" },
        { "ai.opencode.desktop", "anomaly.opencode-rune" },          { "ai.opencode.desktop.dev", "anomaly.opencode-rune" },
        { "com.googlecode.iterm2", "com.apple.terminal" },
    };
    const auto main = [&](std::string_view id) {
        const auto at = std::ranges::find_if(kSame, [&](const auto & s) { return equal_ascii(s.first, trim(id)); });
        return at == std::end(kSame) ? trim(id) : at->second;
    };
    return equal_ascii(main(a), main(b));
}

bool detail::script_names(const std::string & s) {
    const auto names = split(s, ',');
    return trim(s).empty() || (names.size() <= 32 && std::ranges::all_of(names, [](std::string_view name) {
        name = trim(name);
        return !name.empty() && name.size() <= 64 && std::ranges::all_of(name, [](char c) { return is_alnum(c) || c == '-' || c == '_' || c == '.'; });
    }));
}

std::optional<std::string> setting_text(const Settings & s, std::string_view key) {
    std::optional<std::string> out;
    for_each_field<Settings>([&](const auto & f) {
        if (f.name == key) out = to_text(s.*f.member);
    });
    return out;
}
Result<> set_setting(Settings & s, std::string_view key, std::string_view text) {
    Result<> result = fail("there is no setting with the name {}", key);
    for_each_field<Settings>([&](const auto & f) {
        if (f.name != key) return;
        using T = std::remove_cvref_t<decltype(s.*f.member)>;
        auto v  = from_text<T>(text);
        if (v && (!f.valid || f.valid(*v))) s.*f.member = std::move(*v), result = {};
        else result = fail("{} does not accept the value \"{}\"{}", key, text, expected_text<T>());
    });
    return result;
}
std::vector<std::string> setting_keys() {
    std::vector<std::string> out;
    for_each_field<Settings>([&](const auto & f) { out.emplace_back(f.name); });
    return out;
}

// Without a good file, nobody knows how long the user wants to keep the data. So it stays.
static Settings careful_settings() { return { .history_retention = Retention::forever, .meetings_retention = Retention::forever }; }

SettingsStore::SettingsStore(std::string path) : path_(std::move(path)) {
    if (const auto ok = read(); !ok) now_ = careful_settings(), log("{}", ok.error().message);
}

Result<bool> SettingsStore::read() {
    struct stat st{};
    const bool  there = ::stat(path_.c_str(), &st) == 0;
    if (!there && errno != ENOENT) return os_error("read", path_);
    const auto stamp = there ? std::tuple<int64_t, int64_t, uint64_t>(st.st_mtimespec.tv_sec * 1'000'000'000 + st.st_mtimespec.tv_nsec, st.st_size, st.st_ino) : std::tuple<int64_t, int64_t, uint64_t>(0, 0, 0);
    if (stamp == stamp_) return false;
    if (!there) return stamp_ = stamp, now_ = {}, unknown_.clear(), true;
    const auto text = read_file(path_, 16 << 20);
    if (!text) return std::unexpected(text.error());
    stamp_ = stamp;
    auto j = json::parse(*text);
    if (!j || !j->object()) {
        // Keep the damaged file for the user, because the next change writes a new one.
        log("the settings file is damaged; the app uses the default settings");
        (void)write_file(path_ + ".damaged", *text);
        return now_ = careful_settings(), unknown_.clear(), true;
    }
    Settings s;
    from_json(*j, s);
    // A value that Cex does not know, for example from a newer version.
    for (const auto & [name, keep] : { std::pair("history_retention", &Settings::history_retention), std::pair("meetings_retention", &Settings::meetings_retention) }) {
        const json::Value * v = j->find(name);
        if (Retention known{}; v && !from_json(*v, known)) s.*keep = Retention::forever;
    }
    now_     = std::move(s);
    unknown_ = std::move(std::get<json::Object>(j->v));
    for_each_field<Settings>([&](const auto & f) {
        if (const auto it = unknown_.find(f.name); it != unknown_.end()) unknown_.erase(it);
    });
    return true;
}

void SettingsStore::reload() {
    const Settings before = now_;
    if (const auto news = read(); news && *news && before != now_) changed(before);
}

Result<> SettingsStore::update(Fn<void(Settings &)> change) {
    const Settings before = now_;
    {
        // The app and the command line can change different settings at the same time.
        if (auto made = make_folders(folder_of(path_)); !made) return made;
        const Fd lock(::open((path_ + ".lock").c_str(), O_RDWR | O_CREAT | O_CLOEXEC, 0600));
        if (!lock || flock(lock.fd, LOCK_EX) != 0) return os_error("lock", path_);
        // The new file would not have the settings that Cex cannot read.
        if (const auto ok = read(); !ok) return fail("The settings did not change: {}", ok.error().message);
        Settings next = now_;
        change(next);
        if (next != now_) {
            if (auto written = write_file(path_, to_file_text(next, unknown_)); !written) return written;
            now_ = std::move(next);
            struct stat st{};
            if (stat(path_.c_str(), &st) == 0) stamp_ = { st.st_mtimespec.tv_sec * 1'000'000'000 + st.st_mtimespec.tv_nsec, st.st_size, st.st_ino };
        }
    }
    if (before != now_) changed(before);
    return {};
}

}  // namespace cex
