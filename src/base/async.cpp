#include "async.hpp"

#include <CoreFoundation/CoreFoundation.h>
#include <dispatch/dispatch.h>
#include <pthread.h>

extern "C" void * objc_autoreleasePoolPush(void);
extern "C" void   objc_autoreleasePoolPop(void *);

namespace cex {
namespace {

void call(void * p) {
    const std::unique_ptr<Fn<void()>> f(static_cast<Fn<void()> *>(p));
    void *                            pool = objc_autoreleasePoolPush();
    (*f)();
    objc_autoreleasePoolPop(pool);
}
void * job(Fn<void()> f) { return new Fn<void()>(std::move(f)); }

qos_class_t class_of(Qos q) { return q == Qos::interactive ? QOS_CLASS_USER_INTERACTIVE : q == Qos::user ? QOS_CLASS_USER_INITIATED : QOS_CLASS_UTILITY; }

}  // namespace

bool is_main_thread() { return pthread_main_np() != 0; }
void on_main(Fn<void()> f) { dispatch_async_f(dispatch_get_main_queue(), job(std::move(f)), call); }
void in_background(Fn<void()> f, Qos qos) { dispatch_async_f(dispatch_get_global_queue(class_of(qos), 0), job(std::move(f)), call); }
void after(std::chrono::nanoseconds delay, Fn<void()> f) {
    dispatch_after_f(dispatch_time(DISPATCH_TIME_NOW, delay.count()), dispatch_get_main_queue(), job(std::move(f)), call);
}

void run_main_loop() { CFRunLoopRun(); }
void stop_main_loop() { CFRunLoopStop(CFRunLoopGetMain()); }

SerialQueue::SerialQueue(const char * name, Qos qos)
    : queue_(dispatch_queue_create(name, dispatch_queue_attr_make_with_qos_class(DISPATCH_QUEUE_SERIAL, class_of(qos), 0))) {}
SerialQueue::~SerialQueue() {
    const auto q = static_cast<dispatch_queue_t>(queue_);
    dispatch_sync_f(q, nullptr, [](void *) {});
    dispatch_release(q);
}
void SerialQueue::run(Fn<void()> f) { dispatch_async_f(static_cast<dispatch_queue_t>(queue_), job(std::move(f)), call); }
void SerialQueue::run_and_wait(Fn<void()> f) { dispatch_sync_f(static_cast<dispatch_queue_t>(queue_), job(std::move(f)), call); }
void SerialQueue::run_after(std::chrono::nanoseconds delay, Fn<void()> f) {
    dispatch_after_f(dispatch_time(DISPATCH_TIME_NOW, delay.count()), static_cast<dispatch_queue_t>(queue_), job(std::move(f)), call);
}

struct Timer::State : NoCopy {
    dispatch_source_t source = nullptr;
    Fn<void()>        f;
    ~State() {
        dispatch_source_cancel(source);
        dispatch_release(source);
    }
};

Timer::Timer(std::chrono::nanoseconds first, std::chrono::nanoseconds interval, std::chrono::nanoseconds leeway, Fn<void()> f)
    : state_(std::make_shared<State>()) {
    state_->f      = std::move(f);
    state_->source = dispatch_source_create(DISPATCH_SOURCE_TYPE_TIMER, 0, 0, dispatch_get_main_queue());
    // The callback holds the state while it runs, so the function can destroy its own timer.
    dispatch_set_context(state_->source, new std::weak_ptr<State>(state_));
    dispatch_set_finalizer_f(state_->source, [](void * p) { delete static_cast<std::weak_ptr<State> *>(p); });
    dispatch_source_set_event_handler_f(state_->source, [](void * p) {
        if (const auto state = static_cast<std::weak_ptr<State> *>(p)->lock()) {
            void * pool = objc_autoreleasePoolPush();
            state->f();
            objc_autoreleasePoolPop(pool);
        }
    });
    const auto repeat = interval.count() ? static_cast<uint64_t>(interval.count()) : DISPATCH_TIME_FOREVER;
    dispatch_source_set_timer(state_->source, dispatch_time(DISPATCH_TIME_NOW, first.count()), repeat, static_cast<uint64_t>(leeway.count()));
    dispatch_resume(state_->source);
}
Timer::Timer(std::chrono::nanoseconds interval, Fn<void()> f, std::chrono::nanoseconds leeway) : Timer(interval, interval, leeway, std::move(f)) {}
Timer Timer::once(std::chrono::nanoseconds delay, Fn<void()> f, std::chrono::nanoseconds leeway) {
    return Timer(delay, std::chrono::nanoseconds{ 0 }, leeway, std::move(f));
}

}  // namespace cex
