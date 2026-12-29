// The app runs its state on the main thread and moves slow work to other threads.
//
// Three tools do this:
//   on_main(f), in_background(f), after(delay, f)     Run a function somewhere else.
//   Timer                                             Runs a function again and again until the timer is destroyed.
//   Task<T>                                           A coroutine for work with several steps:
//
//     Task<> load(App & app) {
//         co_await background();                      // From here, on a worker thread.
//         auto text = read_file(path);
//         co_await main_thread();                     // From here, on the main thread.
//         app.show(text);
//     }
//     start(load(app));                               // Starts now and frees itself at the end.
//
// An object that a coroutine or a callback uses must live long enough. Hold a `Alive` token in the object and
// test it after each switch back to the main thread.
#pragma once
#include "clock.hpp"
#include "core.hpp"

#include <coroutine>
#include <exception>
#include <memory>
#include <stop_token>

struct dispatch_queue_s;
struct dispatch_source_s;

namespace cex {

enum class Qos { interactive, user, utility };

bool is_main_thread();
void on_main(Fn<void()> f);
void in_background(Fn<void()> f, Qos qos = Qos::user);
void after(std::chrono::nanoseconds delay, Fn<void()> f);  // On the main thread.

// Runs functions one at a time and in order, on a thread of its own.
class SerialQueue : NoCopy {
  public:
    explicit SerialQueue(const char * name, Qos qos = Qos::user);
    ~SerialQueue();  // Waits for the queued functions.
    void run(Fn<void()> f);
    void run_and_wait(Fn<void()> f);
    void run_after(std::chrono::nanoseconds delay, Fn<void()> f);  // The end of this object does not cancel `f`.
    [[nodiscard]] dispatch_queue_s * handle() const { return static_cast<dispatch_queue_s *>(queue_); }  // For the APIs of macOS.

  private:
    void * queue_;
};

// Runs `f` on the main thread. `leeway` lets the system join wake-ups, which saves energy.
class Timer {
  public:
    Timer() = default;
    Timer(std::chrono::nanoseconds interval, Fn<void()> f, std::chrono::nanoseconds leeway = {});
    static Timer once(std::chrono::nanoseconds delay, Fn<void()> f, std::chrono::nanoseconds leeway = {});
    explicit operator bool() const { return state_ != nullptr; }
    void stop() { state_.reset(); }

  private:
    struct State;
    std::shared_ptr<State> state_;
    Timer(std::chrono::nanoseconds first, std::chrono::nanoseconds interval, std::chrono::nanoseconds leeway, Fn<void()> f);
};

// `Alive alive_;` in an object, then `on_main([this, w = alive_.weak()] { if (w.expired()) return; ... })`.
class Alive : NoCopy {
  public:
    using Weak = std::weak_ptr<void>;
    [[nodiscard]] Weak weak() const { return token_; }

  private:
    std::shared_ptr<void> token_ = std::make_shared<int>();
};

// --- Coroutines ---------------------------------------------------------------------------------------------

template <class T = void> class [[nodiscard]] Task;

namespace detail {
struct PromiseBase {
    std::coroutine_handle<> waiter;  // Continues when this task ends.
    bool                    detached = false;

    std::suspend_always initial_suspend() noexcept { return {}; }
    struct Final {
        bool await_ready() noexcept { return false; }
        template <class P> std::coroutine_handle<> await_suspend(std::coroutine_handle<P> h) noexcept {
            const auto next = h.promise().waiter;
            if (h.promise().detached) h.destroy();
            return next ? next : std::noop_coroutine();
        }
        void await_resume() noexcept {}
    };
    Final final_suspend() noexcept { return {}; }
    [[noreturn]] void unhandled_exception() noexcept { std::terminate(); }  // Errors travel in `Result`, not in exceptions.
};
template <class T> struct Promise : PromiseBase {
    std::optional<T> value;
    Task<T>          get_return_object();
    template <class U = T> void return_value(U && v) { value.emplace(std::forward<U>(v)); }
    T take() { return std::move(*value); }
};
template <> struct Promise<void> : PromiseBase {
    Task<void> get_return_object();
    void       return_void() {}
    void       take() {}
};
}  // namespace detail

template <class T> class [[nodiscard]] Task {
  public:
    using promise_type = detail::Promise<T>;
    using Handle       = std::coroutine_handle<promise_type>;

    explicit Task(Handle h) : h_(h) {}
    Task(Task && o) noexcept : h_(std::exchange(o.h_, {})) {}
    Task & operator=(Task && o) noexcept { return std::swap(h_, o.h_), *this; }
    ~Task() {
        if (h_) h_.destroy();
    }

    auto operator co_await() && {
        struct Awaiter {
            Handle                  h;
            bool                    await_ready() { return false; }
            std::coroutine_handle<> await_suspend(std::coroutine_handle<> next) { return h.promise().waiter = next, h; }
            T                       await_resume() { return h.promise().take(); }
        };
        return Awaiter{ h_ };
    }
    friend void start(Task && t) {
        const Handle h = std::exchange(t.h_, {});
        h.promise().detached = true;
        h.resume();
    }

  private:
    Handle h_;
};
template <class T> Task<T> detail::Promise<T>::get_return_object() { return Task<T>(std::coroutine_handle<Promise>::from_promise(*this)); }
inline Task<void> detail::Promise<void>::get_return_object() { return Task<void>(std::coroutine_handle<Promise>::from_promise(*this)); }

// Runs the main loop until the task ends. For a program that has no other loop.
void run_main_loop();
void stop_main_loop();
template <class T> T wait_for(Task<T> task) {
    std::optional<T> out;
    start([](Task<T> t, std::optional<T> & to) -> Task<> {
        to = co_await std::move(t);
        stop_main_loop();
    }(std::move(task), out));
    while (!out) run_main_loop();
    return std::move(*out);
}

inline auto main_thread() {
    struct Awaiter {
        bool await_ready() { return is_main_thread(); }
        void await_suspend(std::coroutine_handle<> h) { on_main([h] { h.resume(); }); }
        void await_resume() {}
    };
    return Awaiter{};
}
inline auto background(Qos qos = Qos::user) {
    struct Awaiter {
        Qos  qos;
        bool await_ready() { return false; }
        void await_suspend(std::coroutine_handle<> h) { in_background([h] { h.resume(); }, qos); }
        void await_resume() {}
    };
    return Awaiter{ qos };
}
// Continues on the thread of a queue, after the functions that the queue already has.
inline auto on(SerialQueue & queue) {
    struct Awaiter {
        SerialQueue & queue;
        bool          await_ready() { return false; }
        void          await_suspend(std::coroutine_handle<> h) { queue.run([h] { h.resume(); }); }
        void          await_resume() {}
    };
    return Awaiter{ queue };
}
// Continues on the main thread.
inline auto sleep(std::chrono::nanoseconds delay) {
    struct Awaiter {
        std::chrono::nanoseconds delay;
        bool                     await_ready() { return false; }
        void                     await_suspend(std::coroutine_handle<> h) { after(delay, [h] { h.resume(); }); }
        void                     await_resume() {}
    };
    return Awaiter{ delay };
}

// A value that arrives one time, for the completion handlers of macOS. All copies share it. Nobody reads a late value.
// Only `send` can run on another thread. The coroutines that wait are on the main thread.
//
//     const Later<int> answer;
//     [api askWithCompletionHandler:^(int v) { answer.send(v); }];
//     after(10s, [answer] { answer.set(-1); });
//     const int v = co_await answer;
template <class T> class Later {
    struct State {
        std::optional<T>                     value;
        std::vector<std::coroutine_handle<>> waiters;
    };
    std::shared_ptr<State> state_ = std::make_shared<State>();

  public:
    void set(T value) const {  // On the main thread. The first value counts.
        if (state_->value) return;
        state_->value = std::move(value);
        const auto waiters = std::exchange(state_->waiters, {});  // `this` can end in the loop.
        for (const auto h : waiters) h.resume();
    }
    void send(T value) const {  // From any thread.
        on_main([to = *this, v = std::move(value)]() mutable { to.set(std::move(v)); });
    }
    auto operator co_await() const {
        struct Awaiter {
            std::shared_ptr<State> state;
            bool                   await_ready() { return state->value.has_value(); }
            void                   await_suspend(std::coroutine_handle<> h) { state->waiters.push_back(h); }
            T                      await_resume() { return *state->value; }
        };
        return Awaiter{ state_ };
    }
};

}  // namespace cex
