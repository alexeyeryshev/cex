#include "catalog.hpp"

#include "../base/text.hpp"

#include <algorithm>
#include <ranges>

namespace cex {
namespace {

constexpr std::string_view kTeams = "com.microsoft.teams2", kZoom = "us.zoom.xos", kSafari = "com.apple.Safari";

struct App {
    std::string_view prefix, label, key = prefix;  // The prefix also finds the helper processes.
    bool             browser = false;
};
constexpr App kApps[] = {
    { kSlackKey, "Slack huddles" },
    { "anomaly.blood-slack", "Slack huddles", kSlackKey },
    { kZoom, "Zoom" },
    { "com.microsoft.teams", "Microsoft Teams", kTeams },
    { "com.apple.FaceTime", "FaceTime" },
    { "com.apple.avconferenced", "FaceTime", "com.apple.FaceTime" },
    { "net.whatsapp.WhatsApp", "WhatsApp" },
    { "com.gather.GatherV2", "Gather" },
    { "com.hnc.Discord", "Discord" },
    { "app.tuple.app", "Tuple" },
    { "org.whispersystems.signal-desktop", "Signal" },
    { "ru.keepcoder.Telegram", "Telegram" },
    { "com.webex.meetingmanager", "Webex" },
    { "Cisco-Systems.Spark", "Webex", "com.webex.meetingmanager" },
    { "com.tencent.meeting", "Tencent Meeting" },
    { "com.larksuite.larkApp", "Lark" },
    { "inc.wonder.roam", "Roam" },
    { "com.apple.mobilephone", "Phone" },
    { .prefix = "com.brave.Browser", .label = "Brave", .browser = true },
    { .prefix = "com.google.Chrome", .label = "Chrome", .browser = true },
    { .prefix = "company.thebrowser.Browser", .label = "Arc", .browser = true },
    { .prefix = kSafari, .label = "Safari", .browser = true },
    { .prefix = "com.apple.WebKit", .label = "Safari", .key = kSafari, .browser = true },
    { .prefix = "org.mozilla.firefox", .label = "Firefox", .browser = true },
    { .prefix = "com.microsoft.edgemac", .label = "Edge", .browser = true },
    { .prefix = "com.vivaldi.Vivaldi", .label = "Vivaldi", .browser = true },
    { .prefix = "com.operasoftware.Opera", .label = "Opera", .browser = true },
    { .prefix = "app.zen-browser.zen", .label = "Zen", .browser = true },
};

struct Site {
    std::string_view host, label, key = host;
    std::string_view paths = "";  // The path starts with one of these words. "*" is any path, and "" is every page of the site.
    bool             subdomains = false;
};
constexpr Site kSites[] = {
    { .host = kMeetKey, .label = "Google Meet", .paths = "*" },
    { "teams.microsoft.com", "Microsoft Teams", kTeams },
    { "teams.cloud.microsoft", "Microsoft Teams", kTeams },
    { "teams.live.com", "Microsoft Teams", kTeams },
    { "zoom.us", "Zoom", kZoom, "j/ wc/ s/ my/", true },
    { "zoom.com", "Zoom", kZoom, "j/ wc/ s/ my/", true },
    { "app.slack.com", "Slack huddles", kSlackKey },
    { "web.whatsapp.com", "WhatsApp", "net.whatsapp.WhatsApp" },
    { "app.gather.town", "Gather", "com.gather.GatherV2" },
    { "app.v2.gather.town", "Gather", "com.gather.GatherV2" },
    { "discord.com", "Discord", "com.hnc.Discord" },
    { "webex.com", "Webex", "com.webex.meetingmanager", "", true },
    { "banshee.app", "Banshee" },
    { "meet.jit.si", "Jitsi" },
    { "talk.brave.com", "Brave Talk" },
    { "facetime.apple.com", "FaceTime (web)" },
    { "voice.google.com", "Google Voice" },
    { "messenger.com", "Messenger" },
    { "ro.am", "Roam", "inc.wonder.roam" },
    { .host = "whereby.com", .label = "Whereby", .paths = "*", .subdomains = true },
    { .host = "daily.co", .label = "Daily", .paths = "*", .subdomains = true },
    { .host = "cal.com", .label = "Cal Video", .paths = "video/" },
};

// The host in lowercase without "www.", and the path without the slashes at its ends.
struct Address {
    std::string host, path;
};
std::optional<Address> parse_url(std::string_view url) {
    const std::string s     = lower_ascii(trim(url));
    const size_t      start = s.starts_with("https://") ? 8 : s.starts_with("http://") ? 7 : 0;
    if (!start) return {};
    const size_t     end  = std::min(s.find_first_of("/?#", start), s.size());
    std::string_view host = std::string_view(s).substr(start, end - start), path = std::string_view(s).substr(end);
    host.remove_prefix(host.rfind('@') + 1);  // `npos + 1` is 0.
    if (host.starts_with('[')) return {};
    host = host.substr(0, host.find(':'));
    while (host.ends_with('.')) host.remove_suffix(1);
    if (host.starts_with("www.")) host.remove_prefix(4);
    if (host.empty() || std::ranges::any_of(host, [](unsigned char c) { return c <= ' ' || c == '\\' || c == ';' || c == '|'; })) return {};
    path = path.substr(0, path.find_first_of("?#"));
    while (path.starts_with('/')) path.remove_prefix(1);
    while (path.ends_with('/')) path.remove_suffix(1);
    return Address{ std::string(host), std::string(path) };
}

const Site * find_site(const Address & a) {
    const auto matches = [&](const Site & s) {
        const bool below = a.host.size() > s.host.size() && a.host.ends_with(s.host) && a.host[a.host.size() - s.host.size() - 1] == '.';
        if (a.host != s.host && !(s.subdomains && below)) return false;
        if (s.paths.empty()) return true;
        if (s.paths != "*") return std::ranges::any_of(split_words(s.paths), [&](std::string_view p) { return a.path.starts_with(p); });
        // The start pages of a service are not calls.
        if (s.host == kMeetKey && (a.path == "landing" || a.path == "new")) return false;
        return !a.path.empty() && (s.host != "daily.co" || below);
    };
    const auto it = std::ranges::find_if(kSites, matches);
    return it == std::end(kSites) ? nullptr : &*it;
}

// The name of a Google Meet from the title of its tab: "Meet - Design sync - Brave" is "Design sync".
std::string_view meet_name(std::string_view tab) {
    tab = trim(tab);
    for (const std::string_view end : { " - Audio playing - Brave", " - Brave", " - Audio playing - Google Chrome", " - Google Chrome", " - Arc", " - Safari", " - Microsoft Edge",
                                        " — Mozilla Firefox", " - Mozilla Firefox", " - Google Meet", " | Google Meet" })
        if (tab.ends_with(end)) tab = trim(tab.substr(0, tab.size() - end.size()));
    for (const std::string_view start : { "Meet - ", "Meet – ", "Meet — " })
        if (tab.starts_with(start)) return trim(tab.substr(start.size()));
    return {};
}
// "abc-defg-hij": a meeting without a name.
bool is_meet_code(std::string_view s) {
    constexpr std::string_view kShape = "aaa-aaaa-aaa";
    return std::ranges::equal(s, kShape, [](char c, char shape) { return shape == '-' ? c == '-' : is_alpha(c); });
}

// Microsoft Teams had two web pages with keys of their own in older versions.
std::string_view rule_key(std::string_view key) { return key == "teams.live.com" || key == "teams.microsoft.com" ? kTeams : key; }

}  // namespace

std::string Call::headline() const { return key == kSlackKey ? "Slack huddle detected" : label + " call detected"; }

std::optional<Call> call_of_app(std::string_view bundle_id) {
    for (const App & a : kApps)
        if (bundle_id.starts_with(a.prefix)) return Call{ .key = std::string(a.key), .label = std::string(a.label), .browser = std::string(a.browser ? a.key : ""), .known = !a.browser };
    return {};
}

std::vector<Call> call_apps(std::span<const std::string> bundle_ids) {
    std::vector<Call> out;
    for (const std::string & id : bundle_ids)
        if (auto call = call_of_app(id); call && !std::ranges::contains(out, call->key, &Call::key)) out.push_back(std::move(*call));
    std::ranges::stable_partition(out, [](const Call & c) { return c.browser.empty(); });
    return out;
}

Call call_on_page(Call call, const Page & page) {
    const auto             address = parse_url(page.url);
    const std::string_view name    = meet_name(page.title);
    if (address) {
        const Site * const site = find_site(*address);
        call.key                = site ? site->key : address->host;
        call.label              = site ? site->label : address->host;
        call.known              = site != nullptr;
    } else if (!name.empty()) {
        call.key = kMeetKey, call.label = "Google Meet", call.known = true;
    }
    if (call.key == kMeetKey && call.known && name != "Google Meet" && !is_meet_code(name)) call.title = name;
    return call;
}

Page call_page(std::span<const std::string> urls, std::span<const std::string> titles) {
    const auto best = [](std::span<const std::string> all, auto is_call) {
        const auto it = std::ranges::find_if(all, is_call);
        return it != all.end() ? *it : all.empty() ? std::string() : all.front();
    };
    const auto calls = [](const std::string & url) {
        const auto a = parse_url(url);
        return a && find_site(*a);
    };
    return { best(urls, calls), best(titles, [](const std::string & title) { return !meet_name(title).empty(); }) };
}

MeetingPolicy policy_of(const Settings & s, std::string_view key) {
    const auto it = std::ranges::find(s.meetings_providers, rule_key(key), [](const MeetingApp & a) { return rule_key(a.key); });
    return it == s.meetings_providers.end() ? s.meetings_policy : it->policy;
}
void set_policy(Settings & s, const std::string & key, const std::string & label, MeetingPolicy policy) {
    const MeetingApp rule{ std::string(rule_key(key)), label, policy };
    auto &           all = s.meetings_providers;
    const auto       it  = std::ranges::find(all, rule.key, [](const MeetingApp & a) { return rule_key(a.key); });
    if (it == all.end()) return all.push_back(rule);
    *it = rule;
    all.erase(std::remove_if(std::next(it), all.end(), [&](const MeetingApp & a) { return rule_key(a.key) == rule.key; }), all.end());
}
void set_default_policy(Settings & s, MeetingPolicy policy) {
    for (MeetingApp & a : s.meetings_providers)
        if (a.policy == s.meetings_policy) a.policy = policy;
    s.meetings_policy = policy;
}

}  // namespace cex
