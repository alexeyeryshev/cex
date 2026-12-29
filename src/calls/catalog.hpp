// Which apps and web pages make calls, and the answer of the user for each of them.
//
//     auto zoom = call_of_app("us.zoom.xos.helper");                           // { "us.zoom.xos", "Zoom" }
//     auto tab  = call_of_app("com.brave.Browser");                            // A browser, but not yet a page.
//     *tab      = call_on_page(*tab, { "https://meet.google.com/abc-defg-hij", "Meet - Design sync - Brave" });
//     // { "meet.google.com", "Google Meet", "com.brave.Browser", known, title "Design sync" }
//     open_url(call_link("Join: https://us02web.zoom.us/j/123. Our page: https://acme.example"));  // Only the first one.
//
// The names of the services are tables at the start of catalog.cpp.
#pragma once
#include "../store/settings.hpp"

#include <span>

namespace cex {

// An app or a web page that can use the microphone for a call.
struct Call {
    std::string key, label;    // The identity in the settings (a bundle id, or the host of a page), and the name to show.
    std::string browser;       // The bundle id of the browser that shows the page. Empty for an app.
    std::string title;         // The name of the meeting, if the page tells it.
    bool        known = true;  // False for a page that is not a call service: perhaps it only records a voice note.
    bool        notes = false;  // The service also records voice notes.

    bool operator==(const Call &) const = default;
    // "Always record" for a browser without a known page would record every web page.
    [[nodiscard]] bool        can_always_record() const { return key != browser; }
    [[nodiscard]] std::string headline() const;  // "Zoom call detected".
};
inline constexpr std::string_view kSlackKey = "com.tinyspeck.slackmacgap", kMeetKey = "meet.google.com";
inline constexpr std::string_view kBrowserCalls = "Browser calls";  // The key and the label of the rule for each page without a rule of its own.

struct Page {
    std::string url, title;
};

// The call app or the browser with this bundle id. Helper processes belong to their app.
std::optional<Call> call_of_app(std::string_view bundle_id);
// One entry for each app that can make calls, and the browsers after the apps.
std::vector<Call> call_apps(std::span<const std::string> bundle_ids);
Call              call_on_page(Call browser, const Page & page);
// The page with the call, from all the addresses and titles that a browser shows.
Page call_page(std::span<const std::string> urls, std::span<const std::string> titles);

// The first link to a call in a text that somebody else wrote, such as an invitation. Empty if there is none, because
// another link can lead to any page.
std::string call_link(std::string_view text);

// The settings keep only the rules that the user changed. Null: this app or page has no rule.
const MeetingApp * rule_of(const Settings & s, std::string_view key);
// The rule for a call: the one of its app or page, then the one for all calls in browsers, then the standard.
MeetingPolicy policy_of(const Settings & s, const Call & call);
void          set_policy(Settings & s, const std::string & key, const std::string & label, MeetingPolicy policy);
void          set_default_policy(Settings & s, MeetingPolicy policy);  // Also moves the rules that had the old default.

}  // namespace cex
