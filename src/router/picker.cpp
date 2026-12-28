#include "picker.hpp"

#include "../base/files.hpp"

#include <algorithm>

namespace cex {
namespace router {

std::vector<Session> rank_sessions(std::vector<Session> list, std::string_view suggested, size_t max) {
    std::vector<Session> out;
    for (Session & s : list) {
        s.id = trim(s.id);
        if (!s.id.empty() && !std::ranges::contains(out, s.id, &Session::id)) out.push_back(std::move(s));
    }
    std::ranges::stable_sort(out, std::greater{}, [&](const Session & s) { return std::pair(s.id == trim(suggested), s.updated_ms); });
    if (out.size() > max) out.resize(max);
    return out;
}

}  // namespace router

using namespace router;

void RouterPicker::open(std::string dir, Context context) {
    dir_ = std::move(dir), context_ = std::move(context);
    sessions_.clear(), suggested_.clear();
    remember_ = false;
    say("Checking OpenCode sessions…");
    start(refresh());
}
void RouterPicker::close() {
    dir_.clear();
    changed();
}

Task<> RouterPicker::refresh() {
    const auto        gone = alive_.weak();
    const std::string dir  = dir_;
    auto              list = co_await router_.sessions();
    if (gone.expired() || dir_ != dir) co_return;
    // Here the user decides, so the settings for automatic deliveries do not matter.
    Config config        = router_.state().config();
    config.send_captures = true;
    const auto live      = list.value_or(std::vector<Session>());
    suggested_           = decide(config, context_, live).session;
    sessions_            = rank_sessions(live, suggested_, 12);
    say(!list ? "OpenCode server not reachable" : sessions_.empty() ? "No active OpenCode sessions found" : "");
}

Task<> RouterPicker::send(Session session) {
    const auto        gone  = alive_.weak();
    const std::string title(session.name()), dir = dir_;
    say(std::format("Sending to {}…", title));
    const Outcome out = co_await router_.deliver({ dir, {}, session.id, title, "picker", context_, remember_ });
    if (gone.expired()) co_return;
    if (out.ok && dir_ == dir) close();
    say(out.text);
}

void RouterPicker::skip() {
    const bool saved = router_.change([&](Config & c) { refuse(c, context_, suggested_); });
    suggested_.clear();
    say(saved ? std::format("Won't suggest that session for {}", one_line(scope(), 36)) : "Could not save routing preference");
}

std::string RouterPicker::scope() const {
    const std::string host = host_of(context_.url), app(trim(context_.app));
    return !host.empty() ? host : !app.empty() ? app : std::string(trim(context_.bundle_id));
}

void RouterPicker::draw(ui::Column & page) {
    using namespace ui;
    if (!active()) return;
    const std::string place = scope(), file = file_name(dir_);
    page.card([&](Card & card) {
        Ui &       ui     = card.ui;
        Rect       head   = card.next(48);
        Rect       right  = head.inset(size::row_pad, 0);
        const auto button = [&](std::string_view label, Here here = {}) {
            const float w     = Ui::button_width(label);
            const bool  click = ui.button(right.cut_right(w).at_right({ w, size::control_h }), label, { .tone = Tone::on_card }, here);
            right.cut_right(8);
            return click;
        };
        card.detail_height = size::row;
        const bool dismiss = button("Dismiss"), skips = !suggested_.empty() && !place.empty() && button("Skip"), refreshes = !sessions_.empty() && button("Refresh");
        card.text(head, { .title = "Send annotation to session",
                          .detail = !place.empty() ? std::format("{} · {}", one_line(place, 24), one_line(file, 28)) : one_line(file, 48) }, right.w - 8);

        bool again = refreshes;
        if (sessions_.empty()) again = card.button({ .title = "No active OpenCode sessions", .detail = "Start OpenCode locally and refresh." }, "Refresh") || again;
        std::optional<Session> chosen;
        for (const Session & s : sessions_) {
            const auto                    row = ui.scope(s.id);
            std::vector<std::string_view> about;
            const std::string             folder = file_name(trim(s.directory));
            if (!folder.empty()) about.push_back(folder);
            if (s.id == suggested_) about.push_back("Suggested");
            if (s.busy) about.push_back("Busy");
            const std::string title = one_line(s.name(), 64), detail = join(about, " · ");
            if (card.button({ .title = title, .detail = detail }, "Send", { .tone = s.id == suggested_ ? Tone::accent : Tone::on_card })) chosen = s;
        }
        if (!place.empty() && !sessions_.empty() && card.toggle({ .title = std::format("Always send captures from {} here", one_line(place, 36)) }, remember_)) remember_ = !remember_, changed();

        // Last, because each of these changes the lists that the card just drew.
        if (dismiss) close(), note("");
        else if (skips) skip();
        else if (again) say("Refreshing OpenCode sessions…"), start(refresh());
        else if (chosen) start(send(*chosen));
    });
}

}  // namespace cex
