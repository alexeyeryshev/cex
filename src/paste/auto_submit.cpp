#include "auto_submit.hpp"

#include <algorithm>

namespace cex {
namespace {
constexpr auto kTimeToPrevent = 380ms;  // After the user stopped the recording.
constexpr auto kSettle        = 100ms;  // After the paste. Some apps need this time to show the text.
}  // namespace

void AutoSubmit::schedule(Order order, Fn<void()> sent) {
    cancel();
    if (order.app.empty() || !untouched(order)) return;
    order_    = std::make_shared<Order>(std::move(order));
    on_front_ = host_.on_front_app([this](const AppInfo & now) {
        if (order_ && now.bundle_id != order_->app) cancel();
    });
    start(run(order_, std::move(sent)));
    changed();
}

void AutoSubmit::cancel() {
    if (!order_) return;
    order_.reset();
    on_front_.stop();
    changed();
}

// If `order` expires during a wait, something prevented the Return.
Task<> AutoSubmit::run(std::weak_ptr<Order> order, Fn<void()> sent) {
    const auto due = std::max(order.lock()->released + kTimeToPrevent, Clock::now() + kSettle);
    if (const std::string page = order.lock()->page; !page.empty()) {
        const bool same = co_await screen_.page_url() == page;
        if (order.expired()) co_return;
        if (!same) co_return cancel();
    }
    co_await sleep(due - Clock::now());
    const auto o = order.lock();
    if (!o) co_return;
    const bool send = untouched(*o) && paster_.taken() && !host_.secure_input() && host_.press(key::enter, 0);
    cancel();
    if (send && sent) sent();
}

}  // namespace cex
