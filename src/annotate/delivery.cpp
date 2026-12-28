#include "delivery.hpp"

#include "../router/picker.hpp"

namespace cex::annotate {

using namespace router;
using Show = Island::Show;

namespace {

constexpr size_t           kMostSessions = 500;
constexpr std::string_view kReasons[]    = { "", "Alias", "Site rule", "Folder match", "App rule", "Last pick" };

size_t first_choice(const std::vector<ScopeOption> & scopes) {
    const auto at = std::ranges::find(scopes, true, &ScopeOption::first_choice);
    return at == scopes.end() ? 0 : static_cast<size_t>(at - scopes.begin());
}

}  // namespace

Delivery::Delivery(Router & router, Island & island) : router_(router), island_(island) {
    island.copy     = [this] { copy(offer_.summary), note("Copied annotation summary"); };
    island.inspect  = [this] { reveal(offer_.picture.empty() ? offer_.dir : offer_.picture); };
    island.send     = [this](const Session & to, bool always) { start(send(to, always)); };
    island.undo     = [this] { start(take_back()); };
    island.remember = [this](size_t scope, size_t target) { save_rule(scope, target); };
    island.forget   = [this] { remove_rule(); };
    island.closed   = [this] { drop(); };
}

void Delivery::offer(Offer o) {
    drop();
    offer_ = std::move(o);
    start(look(true));
}
void Delivery::drop() {
    ++turn_;
    offer_ = {}, sessions_.clear(), sent_ = {}, rule_ = {};
}

// Finds the sessions. Then a rule decides, or the user.
Task<> Delivery::look(bool automatic) {
    const auto     gone = alive_.weak();
    const uint64_t turn = ++turn_;
    show_saved("Checking OpenCode…");
    auto live = co_await router_.sessions();
    if (gone.expired() || turn != turn_) co_return;
    if (!live) co_return show_saved("OpenCode offline");
    sessions_ = *std::move(live);
    const State state = router_.state();
    const auto  d     = decide(state.config(), offer_.context, sessions_);
    if (!automatic || !state.configured() || d.kind != Decision::deliver) co_return ask();
    const auto at = std::ranges::find(sessions_, d.session, &Session::id);
    Session    to = at == sessions_.end() ? Session{ .id = d.session, .title = {}, .directory = {} } : *at;
    to.title      = d.title;
    start(send(std::move(to), false, d));
}

void Delivery::show_saved(std::string detail) { island_.show({ .show = Show::saved, .text = offer_.text, .detail = std::move(detail), .picture = offer_.picture }); }
void Delivery::ask() {
    if (sessions_.empty()) return show_saved("No open sessions");
    const auto d     = decide(router_.state().config(), offer_.context, sessions_);
    auto       place = default_scope(offer_.context, router_.home());
    if (place) place->label = scope_label(offer_.context, router_.home());
    island_.show({ .show = Show::saved, .text = offer_.text, .picture = offer_.picture, .sessions = rank_sessions(sessions_, d.session, kMostSessions), .suggested = d.session,
                   .reason = std::string(kReasons[std::to_underlying(d.reason)]), .place = std::move(place) });
}

Task<> Delivery::send(Session to, bool remember, std::optional<Decision> rule) {
    const auto        gone  = alive_.weak();
    const uint64_t    turn  = ++turn_;
    const std::string title(to.name());
    const bool        saved = rule && rule->rule;
    rule_       = { .scopes = rule_scopes(offer_.context, offer_.apps, router_.home()), .targets = rule_targets(to, router_.home()), .saved = saved || remember };
    rule_.scope = first_choice(rule_.scopes);
    if (saved) std::tie(rule_.scope, rule_.target) = select_rule(rule_.scopes, rule_.targets, *rule, router_.home());

    island_.show({ .show = Show::sending, .text = std::format("Sending to {}…", title) });
    Outcome out = co_await router_.deliver({ .dir = offer_.dir, .capture_id = {}, .session = to.id, .title = title, .via = "capsule", .context = offer_.context, .remember = remember });
    if (gone.expired()) co_return;
    note(out.text);
    if (turn != turn_) co_return;
    if (!out.ok) co_return island_.show({ .show = Show::error, .text = out.text });
    sent_ = std::move(out);
    show_sent();
}
void Delivery::show_sent() {
    const Record & r = sent_.record;
    island_.show({ .show = Show::sent, .text = "Sent to " + r.title, .undo = std::chrono::milliseconds(r.undo_until_ms - r.sent_at_ms),
                   .rule = rule_.scopes.empty() ? std::nullopt : std::optional(rule_) });
}

// After an undo, the user can pick another session.
Task<> Delivery::take_back() {
    const auto     gone = alive_.weak();
    const uint64_t turn = ++turn_;
    island_.show({ .show = Show::sending, .text = "Taking back…" });
    const Undone done = co_await router_.take_back(sent_);
    if (gone.expired()) co_return;
    note(done.text);
    if (turn != turn_) co_return;
    if (done.kind == Undone::taken_back) ask();
    else island_.show({ .show = done.kind == Undone::kept ? Show::sent : Show::error, .text = done.text });
}

void Delivery::save_rule(size_t scope, size_t target) {
    const ScopeOption  old = rule_.scopes[rule_.scope], at = rule_.scopes[scope];
    const TargetOption to  = rule_.targets[target];
    const bool         done = router_.change([&](Config & c) {
        if (rule_.saved && scope != rule_.scope) router::remove_rule(c, old.scope, old.pattern);
        router::save_rule(c, at.scope, at.pattern, to.target, to.label);
    });
    if (done) rule_.scope = scope, rule_.target = target, rule_.saved = true, show_sent();
    note(done ? std::format("Always sending {} to {}", at.label, to.label) : std::format("Could not save routing rule for {}", at.label));
}
void Delivery::remove_rule() {
    const ScopeOption at   = rule_.scopes[rule_.scope];
    const bool        done = router_.change([&](Config & c) { router::remove_rule(c, at.scope, at.pattern); });
    if (done) rule_.scope = first_choice(rule_.scopes), rule_.target = 0, rule_.saved = false, show_sent();
    note(std::format("{} routing rule for {}", done ? "Removed" : "Could not remove", at.label));
}

}  // namespace cex::annotate
