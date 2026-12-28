#include "tape.hpp"

#include <algorithm>
#include <bit>
#include <dispatch/dispatch.h>

namespace cex {

Tape::Tape(double rate, Fn<void()> ready)
    : rate_(rate), ring_(std::bit_ceil(static_cast<size_t>(2 * rate))), ready_(dispatch_source_create(DISPATCH_SOURCE_TYPE_DATA_ADD, 0, 0, dispatch_get_main_queue())) {
    // The source owns the function, because the main thread can run it while another thread destroys the tape.
    dispatch_set_context(ready_, new Fn<void()>(std::move(ready)));
    dispatch_source_set_event_handler_f(ready_, [](void * f) { (*static_cast<Fn<void()> *>(f))(); });
    dispatch_source_set_cancel_handler_f(ready_, [](void * f) { delete static_cast<Fn<void()> *>(f); });
    dispatch_resume(ready_);
}
Tape::~Tape() {
    dispatch_source_cancel(ready_);
    dispatch_release(ready_);
}

void Tape::write(std::span<const float> samples) {
    // Only this thread changes `end_`. The samples are atomic because the main thread can read an old one at the same time.
    uint64_t end = end_.load(std::memory_order_relaxed);
    for (const float v : samples) ring_[end++ & (ring_.size() - 1)].store(v, std::memory_order_relaxed);
    end_.store(end, std::memory_order_release);
    last_write_.store(Clock::now().time_since_epoch().count(), std::memory_order_relaxed);
    if (end < next_wake_ || !wake_.load(std::memory_order_relaxed)) return;
    next_wake_ = end + static_cast<uint64_t>(rate_ / 50);
    dispatch_source_merge_data(ready_, 1);
}

std::vector<float> Tape::read(uint64_t from, uint64_t to) const {
    // The audio thread can write while this copy runs, so the oldest tenth of a second is not safe.
    const uint64_t oldest = end() + static_cast<uint64_t>(rate_ / 10), size = ring_.size();
    from                  = std::min(to, std::max(from, oldest > size ? oldest - size : 0));
    std::vector<float> out(to - from);
    for (float & v : out) v = ring_[from++ & (size - 1)].load(std::memory_order_relaxed);
    return out;
}

}  // namespace cex
