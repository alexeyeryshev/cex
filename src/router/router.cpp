#include "router.hpp"

#include "../base/files.hpp"

#include <algorithm>

namespace cex {
namespace router {
namespace {

constexpr int64_t kUndoGrace = 30'000;

// Reads the annotation. The text of an error is for the user.
Result<Parcel> prepare(const Order & order, const ReadParcel & read) {
    if (const auto info = file_info(order.dir); info && info->link) return fail("bundle directory cannot be a symlink");
    const std::string dir = real_path(order.dir);
    if (dir.empty()) return fail("cannot resolve bundle directory");
    auto parcel = read(dir);
    if (parcel && !order.capture_id.empty()) parcel->id = order.capture_id;
    return parcel;
}

}  // namespace

Task<Outcome> send(State state, Endpoint server, ReadParcel read, Order order, int64_t now) {
    Outcome out;
    if (server.host != "127.0.0.1" && server.host != "::1" && !equal_ascii(server.host, "localhost")) co_return out.text = "non-loopback host rejected", out;
    if (server.port < 1 || server.port > 65'535) co_return out.text = "invalid port (expected 1..=65535)", out;
    if (!safe_session_id(order.session)) co_return out.text = "invalid session id", out;

    co_await background();  // A contact sheet can have some megabytes.
    const Config config = state.config();
    const auto   parcel = prepare(order, read);
    std::string  body   = parcel ? prompt_body(*parcel, config.delivery) : "";
    co_await main_thread();
    if (!parcel) co_return out.text = parcel.error().message, out;
    const HttpReply reply = co_await call(server, "POST", std::format("/api/session/{}/prompt", order.session), std::move(body), 5s);

    co_await background();
    out.ok     = good(reply.status);
    out.record = { parcel->id, parcel->dir, order.session, order.title, order.via, now, now + std::min<int64_t>(config.undo_window_sec, 86'400) * 1000, out.ok ? "sent" : "retry" };
    if (out.ok) {
        out.message_id = parse_message_id(reply.body);
        state.remove_retry(parcel->id);
        const bool saved = state.save_undo(out.record);
        state.log(out.record, "deliver", order.via, now);
        out.text = std::format("delivered {} -> {}{}", parcel->id, order.session, state.save_receipt(*parcel, now) && saved ? "" : " (warning: failed to persist local undo/receipt)");
    } else {
        const bool queued = state.save_retry(out.record);
        state.log(out.record, queued ? "retry" : "retry_save_failed", reply.status ? std::format("http {}", reply.status) : "unreachable", now);
        out.text = (reply.status ? std::format("delivery failed (HTTP {}); ", reply.status) : "OpenCode loopback unreachable; ") + (queued ? "queued for retry" : "failed to save retry record");
    }
    co_await main_thread();
    co_return out;
}

Task<Undone> take_back(State state, Endpoint server, Outcome sent, int64_t now) {
    const Record & r   = sent.record;
    const auto     end = [&](Undone::Kind kind, std::string text, std::string_view action, std::string_view detail) { return state.log(r, action, detail, now), Undone{ kind, std::move(text) }; };
    if (!safe_session_id(r.session)) co_return end(Undone::failed, "Couldn't undo", "undo_failed", "invalid session");

    // The ring around the undo button stops while the pointer is on it, so a click can come after the end.
    const int64_t late = now - r.undo_until_ms;
    if (const auto token = state.take_undo(r.capture_id, late > 0 && late <= kUndoGrace ? r.undo_until_ms : now); !token && token.error().message == "too-old")
        co_return end(Undone::failed, "Too late to undo", "undo_too_old", "too-old");

    const std::string path   = std::format("/api/session/{}/", r.session);
    int               status = (co_await call(server, "POST", path + "interrupt?resume=false", "{}")).status;
    if (status == 404) co_return end(Undone::taken_back, "Taken back", "undo_gone", "session 404");
    if (!good(status)) co_return end(Undone::failed, "Couldn't undo (OpenCode unreachable)", "undo_failed", std::format("interrupt {}", status));
    if (sent.message_id.empty()) co_return end(Undone::kept, std::format("Interrupted {} (message kept)", r.title), "undo_interrupted", "no message id");

    status = (co_await call(server, "POST", path + "revert/stage", std::format(R"({{"messageID":"{}"}})", sent.message_id))).status;
    if (status == 404) co_return end(Undone::taken_back, "Taken back", "undo_gone", "stage 404");
    if (!good(status)) co_return end(Undone::failed, std::format("Couldn't revert — already started in {}", r.title), "undo_too_late", std::format("stage {}", status));

    status = (co_await call(server, "POST", path + "revert/commit", "{}")).status;
    if (good(status) || status == 404) co_return end(Undone::taken_back, "Taken back", "undo_reverted", sent.message_id);
    co_await call(server, "DELETE", path + "revert", {}, 1s);
    co_return end(Undone::failed, std::format("Couldn't revert — message kept in {}", r.title), "undo_unstaged", "cleared staged revert");
}

std::string retry_note(size_t sent, size_t total, size_t skipped, size_t left) {
    if (total == 0) return "No failed deliveries queued";
    if (skipped == total) return std::format("Skipped {}/{} queued (already sending)", skipped, total);
    if (left) return std::format("Delivered {}/{} ({}{} retry file(s) stayed on disk)", sent, total, skipped ? std::format("{} skipped, already sending, ", skipped) : "", left);
    return std::format("Retried {}/{} queued deliveries{}", sent, total, skipped ? std::format(" ({} skipped, already sending)", skipped) : "");
}

}  // namespace router

using namespace router;

bool Router::change(const Fn<void(Config &)> & edit) {
    Config config = state().config();
    edit(config);
    const bool saved = state().save(config);
    changed();
    return saved;
}

bool Router::automatic() const {
    const Config config = state().config();
    return config.send_captures && config.auto_send != AutoSend::never;
}
std::string Router::set_automatic(bool on) {
    const bool saved = change([&](Config & c) {
        c.send_captures = on;
        if (on && c.auto_send == AutoSend::never) c.auto_send = AutoSend::rules;
    });
    return !saved ? "Could not save annotation router settings" : on ? "Annotation auto-delivery enabled" : "Annotation auto-delivery paused";
}

Task<std::optional<std::vector<Session>>> Router::sessions() {
    const Endpoint server = options_.server();
    if (!co_await alive(server)) co_return std::nullopt;
    co_return co_await fetch_sessions(server);
}

Task<Outcome> Router::deliver(Order order) {
    if (std::ranges::contains(sending_, order.dir)) co_return Outcome{ .text = "another delivery is already in progress", .record = {}, .message_id = {} };
    const auto  gone  = alive_.weak();
    const State state = this->state();
    sending_.push_back(order.dir);
    Outcome out = co_await send(state, options_.server(), options_.read, order, options_.now());
    if (gone.expired()) co_return out;
    std::erase(sending_, order.dir);
    if (out.ok && !order.context.empty()) {
        if (!change([&](Config & c) { learn(c, order.context, order.session, order.title, order.remember, options_.home); })) out.text += " (rule not saved)";
        else if (order.remember) out.text += " · remembered rule";
    } else {
        changed();
    }
    co_return out;
}

Task<Undone> Router::take_back(Outcome sent) { return router::take_back(state(), options_.server(), std::move(sent), options_.now()); }

Task<std::string> Router::retry_all() {
    const State               state   = this->state();
    const std::vector<Record> records = state.retries();
    const auto                gone    = alive_.weak();
    size_t                    sent = 0, skipped = 0, left = 0;
    if (std::exchange(retrying_, true)) co_return retry_note(0, records.size(), records.size(), 0);
    for (const Record & r : records) {
        if (std::ranges::any_of(sending_, [&](const std::string & dir) { return dir == r.bundle_dir || real_path(dir) == r.bundle_dir; })) {
            ++skipped;
            continue;
        }
        sending_.push_back(r.bundle_dir);
        const Outcome out = co_await send(state, options_.server(), options_.read, { r.bundle_dir, r.capture_id, r.session, r.title, r.via, {} }, options_.now());
        if (gone.expired()) co_return "";
        std::erase(sending_, r.bundle_dir);
        sent += out.ok;
        left += out.ok && state.has_retry(r.capture_id);
    }
    retrying_ = false;
    changed();
    co_return retry_note(sent, records.size(), skipped, left);
}

}  // namespace cex
