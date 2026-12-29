#include "catalog.hpp"

#include "../base/text.hpp"

#include <algorithm>
#include <ranges>

namespace cex {
namespace {

constexpr std::string_view kTeams = "com.microsoft.teams2", kZoom = "us.zoom.xos", kFaceTime = "com.apple.FaceTime", kWhatsApp = "net.whatsapp.WhatsApp", kGather = "com.gather.GatherV2",
                           kDiscord = "com.hnc.Discord", kTelegram = "ru.keepcoder.Telegram", kWebex = "com.webex.meetingmanager", kRoam = "inc.wonder.roam", kElement = "im.riot.app",
                           kRingCentral = "com.ringcentral.glip", kDialpad = "com.electron.dialpad", kGoTo = "com.logmein.goto", k8x8 = "com.electron.8x8---virtual-office",
                           kTencent = "com.tencent.meeting", kVooV = "com.tencent.tencentmeeting", kFeishu = "com.electron.lark", kLark = "com.larksuite.larkApp",
                           kDingTalk = "com.alibaba.DingTalkMac", kWeCom = "com.tencent.WeWorkMac", kAircall = "io.aircall.workspace", kQuo = "ca.illusive.openphone", kSafari = "com.apple.Safari",
                           kFirefox = "org.mozilla.firefox", kZen = "app.zen-browser.zen", kBrave = "com.brave.Browser", kMessenger = "messenger.com";

// `notes`: the app also records voice notes, so it needs more time until its use of the microphone is a call.
enum class Kind : uint8_t { calls, notes, browser };

struct App {
    std::string_view start, label;  // The start of the bundle id also finds the helper processes.
    Kind             kind = Kind::calls;
    std::string_view key  = start;
};
constexpr App kApps[] = {
    { kSlackKey, "Slack huddles", Kind::notes },
    { "anomaly.blood-slack", "Slack huddles", Kind::notes, kSlackKey },
    { "us.zoom.", "Zoom", Kind::calls, kZoom },
    { "com.microsoft.teams", "Microsoft Teams", Kind::calls, kTeams },
    { kFaceTime, "FaceTime" },
    { "com.apple.avconferenced", "FaceTime", Kind::calls, kFaceTime },
    { kWhatsApp, "WhatsApp" },
    { "desktop.WhatsApp", "WhatsApp", Kind::calls, kWhatsApp },
    { "com.gather.Gather", "Gather", Kind::calls, kGather },
    { kDiscord, "Discord" },
    { "dev.vencord.vesktop", "Discord", Kind::calls, kDiscord },
    { "app.tuple.", "Tuple", Kind::calls, "app.tuple.app" },
    { "org.whispersystems.signal-desktop", "Signal" },
    { kTelegram, "Telegram" },
    { "com.tdesktop.Telegram", "Telegram", Kind::calls, kTelegram },
    { "org.telegram.desktop", "Telegram", Kind::calls, kTelegram },
    { kWebex, "Webex" },
    { "Cisco-Systems.Spark", "Webex", Kind::calls, kWebex },
    { "com.cisco.webexmeetingsapp", "Webex", Kind::calls, kWebex },
    { kTencent, "Tencent Meeting" },
    { kLark, "Lark" },
    { "com.larksuite.macos.lark", "Lark", Kind::calls, kLark },
    { kRoam, "Roam" },
    { "com.apple.mobilephone", "Phone" },
    { "com.tencent.xinWeChat", "WeChat", Kind::notes },
    { "jp.naver.line.mac", "LINE", Kind::notes },
    { kElement, "Element", Kind::notes },
    { kRingCentral, "RingCentral" },
    { kDialpad, "Dialpad" },
    { kGoTo, "GoTo" },
    { k8x8, "8x8 Work" },
    { kVooV, "VooV Meeting" },
    { kFeishu, "Feishu", Kind::notes },
    { "com.bytedance.lark", "Feishu", Kind::notes, kFeishu },
    { kDingTalk, "DingTalk", Kind::notes },
    { "com.alibaba.dingtalk-helper", "DingTalk", Kind::notes, kDingTalk },
    { "com.dingtalk.mac", "DingTalk", Kind::notes, kDingTalk },
    { "5ZSL2CJU2T.com.dingtalk.mac", "DingTalk", Kind::notes, kDingTalk },
    { kWeCom, "WeCom", Kind::notes },
    { "com.tencent.wework-helper", "WeCom", Kind::notes, kWeCom },
    { "io.aircall", "Aircall", Kind::calls, kAircall },
    { kQuo, "Quo" },
    { "Mattermost.Desktop", "Mattermost", Kind::notes },
    { "com.nextcloud.talk.mac", "Nextcloud Talk", Kind::notes },
    { "com.viber.osx", "Viber", Kind::notes },
    { "com.kakao.KakaoTalkMac", "KakaoTalk", Kind::notes },
    { "com.vng.zalo", "Zalo", Kind::notes },
    { kBrave, "Brave", Kind::browser },
    { "com.google.Chrome", "Chrome", Kind::browser },
    { "company.thebrowser.Browser", "Arc", Kind::browser },
    { "company.thebrowser.dia", "Dia", Kind::browser },
    { kSafari, "Safari", Kind::browser },
    { "com.apple.WebKit", "Safari", Kind::browser, kSafari },
    { kFirefox, "Firefox", Kind::browser },
    { "org.mozilla.plugincontainer", "Firefox", Kind::browser, kFirefox },
    { "com.microsoft.edgemac", "Edge", Kind::browser },
    { "com.vivaldi.Vivaldi", "Vivaldi", Kind::browser },
    { "com.operasoftware.Opera", "Opera", Kind::browser },
    { "app.zen-browser.", "Zen", Kind::browser, kZen },
    { "net.imput.helium", "Helium", Kind::browser },
    { "com.ardia.browser", "Ardia", Kind::browser },
    { "at.studio.AsideBrowser", "Aside", Kind::browser },
};

// The hosts of a service: only the one in the table, also those below it, or only those below it.
enum class Hosts : uint8_t { one, all, below };

struct Site {
    std::string_view host, label;
    std::string_view key   = "";   // Empty: the host.
    std::string_view paths = "";   // The path starts with one of these words. "*" is the name of a room, and "" is every page of the site.
    Hosts            hosts = Hosts::one;
    Kind             kind  = Kind::calls;
};
constexpr std::string_view kZoomPaths = "j/ w/ wc/ s/ my/";
constexpr Site             kSites[]   = {
    { kMeetKey, "Google Meet", "", "*" },
    { "teams.microsoft.com", "Microsoft Teams", kTeams },
    { "teams.cloud.microsoft", "Microsoft Teams", kTeams },
    { "teams.live.com", "Microsoft Teams", kTeams },
    { "zoom.us", "Zoom", kZoom, kZoomPaths, Hosts::all },
    { "zoom.com", "Zoom", kZoom, kZoomPaths, Hosts::all },
    { "zoomgov.com", "Zoom", kZoom, kZoomPaths, Hosts::all },
    { "app.slack.com", "Slack huddles", kSlackKey, "", Hosts::one, Kind::notes },
    { "web.whatsapp.com", "WhatsApp", kWhatsApp },
    { "app.gather.town", "Gather", kGather },
    { "app.v2.gather.town", "Gather", kGather },
    { "discord.com", "Discord", kDiscord },
    { "webex.com", "Webex", kWebex, "", Hosts::all },
    { "banshee.app", "Banshee" },
    { "meet.jit.si", "Jitsi" },
    { "talk.brave.com", "Brave Talk" },
    { "facetime.apple.com", "FaceTime (web)" },
    { "voice.google.com", "Google Voice" },
    { kMessenger, "Messenger" },
    { "facebook.com", "Messenger", kMessenger, "messages/" },
    { "m.facebook.com", "Messenger", kMessenger, "messages/" },
    { "ro.am", "Roam", kRoam },
    { "whereby.com", "Whereby", "", "*", Hosts::all },
    { "daily.co", "Daily", "", "*", Hosts::below },
    { "cal.com", "Cal Video", "", "video/" },
    { "app.cal.com", "Cal Video", "cal.com", "video/" },
    { "chat.google.com", "Google Chat", "", "", Hosts::one, Kind::notes },
    { "mail.google.com", "Google Chat", "chat.google.com", "chat", Hosts::one, Kind::notes },
    { "web.groupme.com", "GroupMe", "", "", Hosts::one, Kind::notes },
    { "call.element.io", "Element", kElement, "*" },
    { "v.ringcentral.com", "RingCentral", kRingCentral, "join/" },
    { "app.ringcentral.com", "RingCentral", kRingCentral },
    { "meetings.dialpad.com", "Dialpad", kDialpad, "*" },
    { "app.goto.com", "GoTo", kGoTo },
    { "meet.goto.com", "GoTo", kGoTo, "*" },
    { "global.gotomeeting.com", "GoTo", kGoTo, "join/" },
    { "8x8.vc", "8x8 Work", k8x8, "*" },
    { "work.8x8.com", "8x8 Work", k8x8 },
    { "meeting.tencent.com", "Tencent Meeting", kTencent, "j/ dm/" },
    { "voovmeeting.com", "VooV Meeting", kVooV, "dm/" },
    { "vc.feishu.cn", "Feishu", kFeishu, "j/" },
    { "meetings.feishu.cn", "Feishu", kFeishu, "*" },
    { "meetings.larksuite.com", "Lark", kLark, "*" },
    { "larksuite.com", "Lark", kLark, "j/", Hosts::all },
    { "meeting.dingtalk.com", "DingTalk", kDingTalk, "app/room" },
    { "workspace.aircall.io", "Aircall", kAircall },
    { "phone.aircall.io", "Aircall", kAircall },
    { "my.quo.com", "Quo", kQuo },
    { "my.openphone.com", "Quo", kQuo },
    { "meet.livekit.io", "LiveKit Meet", "", "rooms/ custom" },
    { "doxy.me", "Doxy.me", "", "*", Hosts::all },
    { "video.simplepractice.com", "SimplePractice", "", "*" },
    { "app.gong.io", "Gong", "gong.io", "", Hosts::below },
    { "app.coderpad.io", "CoderPad", "", "*" },
    { "app.karat.io", "Karat", "", "*" },
    // Each school and each company has its own host.
    { "", "BigBlueButton", "", "html5client/join html5client/guestwait", Hosts::all },
};
// These pages have a place for the name of a room, but they are not calls. The first word of a host can be one of them too.
constexpr std::string_view kNoRooms = "_meet about account api assets auth billing blog connection-test css dashboard docs en enterprise error features help helpcenter images information js landing libs login new "
                                      "org pads patients premium pricing privacy providers questions register screen settings sign-in sign-up sign_in signin signup site sounds static status support "
                                      "terms tokens user users v2 welcome widget";

// The host in lowercase without "www.", and the path without the slashes at its ends.
struct Address {
    std::string host, path;
};
std::optional<Address> parse_url(std::string_view url) {
    const std::string s     = lower_ascii(trim(url));
    const size_t      start = s.starts_with("https://") ? 8 : s.starts_with("http://") ? 7 : 0;
    if (!start) return {};
    const size_t     end  = std::min(s.find_first_of("/\\?#", start), s.size());  // A browser reads "\" as "/".
    std::string_view host = std::string_view(s).substr(start, end - start), path = std::string_view(s).substr(end);
    host.remove_prefix(host.rfind('@') + 1);  // `npos + 1` is 0.
    if (host.starts_with('[')) return {};
    host = host.substr(0, host.find(':'));
    while (host.ends_with('.')) host.remove_suffix(1);
    if (host.starts_with("www.")) host.remove_prefix(4);
    if (host.empty() || std::ranges::any_of(host, [](unsigned char c) { return c <= ' ' || c == ';' || c == '|'; })) return {};
    path = path.substr(0, path.find_first_of("?#"));
    while (path.starts_with('/')) path.remove_prefix(1);
    while (path.ends_with('/')) path.remove_suffix(1);
    return Address{ std::string(host), std::string(path) };
}

const Site * find_site(const Address & a) {
    const auto word    = [](std::string_view text, char end) { return text.substr(0, text.find(end)); };
    const auto room    = [](std::string_view name) { return !name.empty() && !std::ranges::contains(split_words(kNoRooms), name); };
    const auto matches = [&](const Site & s) {
        const bool same  = a.host == s.host, under = s.host.empty() || a.host.ends_with('.' + std::string(s.host));
        if (!(same && s.hosts != Hosts::below) && !(under && s.hosts != Hosts::one)) return false;
        if (s.paths == "*") return room(word(a.path, '/')) && (same || room(word(a.host, '.')));
        return s.paths.empty() || std::ranges::any_of(split_words(s.paths), [&](std::string_view p) { return a.path.starts_with(p); });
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

// Older versions had two keys for the pages of Microsoft Teams, and they saved the rule for all browsers with the key of Brave.
std::string_view rule_key(std::string_view key, std::string_view label = "") {
    return key == "teams.live.com" || key == "teams.microsoft.com" ? kTeams : key == kBrave && label == kBrowserCalls ? kBrowserCalls : key;
}
std::string_view key_of(const MeetingApp & rule) { return rule_key(rule.key, rule.label); }

}  // namespace

std::string Call::headline() const { return key == kSlackKey ? "Slack huddle detected" : label + " call detected"; }

std::optional<Call> call_of_app(std::string_view bundle_id) {
    for (const App & a : kApps)
        if (starts_ascii(bundle_id, a.start)) {
            const bool browser = a.kind == Kind::browser;
            return Call{ .key = std::string(a.key), .label = std::string(a.label), .browser = std::string(browser ? a.key : ""), .known = !browser, .notes = a.kind == Kind::notes };
        }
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
        call.key = call.label = address->host;
        if (site && !site->host.empty()) call.key = site->key.empty() ? site->host : site->key;
        if (site) call.label = site->label;
        call.known = site != nullptr;
        call.notes = site && site->kind == Kind::notes;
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

std::string call_link(std::string_view text) {
    const auto ends = [](char c) { return static_cast<unsigned char>(c) <= ' ' || c == 0x7f || std::string_view("<>\"'()[]{}|\\^`").contains(c); };
    for (size_t at = 0; (at = find_ascii(text, "http", at)) != std::string::npos; ++at) {
        std::string_view url = text.substr(at);
        url                  = url.substr(0, static_cast<size_t>(std::ranges::find_if(url, ends) - url.begin()));
        while (std::string_view(".,;:!?").contains(url.back())) url.remove_suffix(1);
        if (const auto a = parse_url(url); a && find_site(*a)) return std::string(url);
    }
    return {};
}

const MeetingApp * rule_of(const Settings & s, std::string_view key) {
    const auto it = std::ranges::find(s.meetings_providers, rule_key(key), key_of);
    return it == s.meetings_providers.end() ? nullptr : &*it;
}
MeetingPolicy policy_of(const Settings & s, const Call & call) {
    if (const auto * own = rule_of(s, call.key)) return own->policy;
    const auto * all = call.browser.empty() ? nullptr : rule_of(s, kBrowserCalls);
    if (!all) return s.meetings_policy;
    return all->policy == MeetingPolicy::always_record && !call.known ? MeetingPolicy::ask : all->policy;
}
void set_policy(Settings & s, const std::string & key, const std::string & label, MeetingPolicy policy) {
    const MeetingApp rule{ std::string(rule_key(key)), label, policy };
    auto &           all = s.meetings_providers;
    const auto       it  = std::ranges::find(all, rule.key, key_of);
    if (it == all.end()) return all.push_back(rule);
    *it = rule;
    all.erase(std::remove_if(std::next(it), all.end(), [&](const MeetingApp & a) { return key_of(a) == rule.key; }), all.end());
}
void set_default_policy(Settings & s, MeetingPolicy policy) {
    for (MeetingApp & a : s.meetings_providers)
        if (a.policy == s.meetings_policy) a.policy = policy;
    s.meetings_policy = policy;
}

}  // namespace cex
