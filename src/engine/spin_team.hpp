// A small fork-join team for jobs that last a few microseconds.
//
// The decoder is sequential, but each of its products splits by rows. GCD needs several microseconds
// for each fork, which is as long as the job, so these workers spin while a `Session` is open and
// sleep on a futex at all other times.
//
// The caller also claims chunks. If the scheduler gives no time to a worker, the caller does the work.
#pragma once
#include <pthread.h>

#include <atomic>
#include <cstdint>
#include <thread>
#include <vector>

namespace cex {

class SpinTeam {
  public:
    explicit SpinTeam(int workers) {
        for (int i = 0; i < workers; ++i) threads_.emplace_back([this] { work(); });
    }
    ~SpinTeam() {
        quit_.store(true);
        gate_.fetch_add(2);
        gate_.notify_all();
        for (auto & t : threads_) t.join();
    }
    SpinTeam(const SpinTeam &)             = delete;
    SpinTeam & operator=(const SpinTeam &) = delete;

    // Keeps the workers awake during its lifetime. An odd gate value means "open".
    class Session {
      public:
        explicit Session(SpinTeam & t) : team_(t) {
            team_.gate_.fetch_add(1);
            team_.gate_.notify_all();
        }
        ~Session() { team_.gate_.fetch_add(1); }
        Session(const Session &)             = delete;
        Session & operator=(const Session &) = delete;

      private:
        SpinTeam & team_;
    };

    // Runs job(chunk) for each chunk in [0, chunks) and returns when all are complete.
    template <class Job> void run(uint32_t chunks, Job && job) {
        context_.store(&job, std::memory_order_relaxed);
        call_.store([](void * c, uint32_t i) { (*static_cast<std::remove_reference_t<Job> *>(c))(i); }, std::memory_order_relaxed);
        done_.store(0, std::memory_order_relaxed);
        epoch_ += 1;
        ticket_.store(uint64_t{ epoch_ } << 32 | chunks, std::memory_order_release);
        while (claim()) {}
        while (done_.load(std::memory_order_acquire) != chunks) pause();
    }

  private:
    using Call = void (*)(void *, uint32_t);

    static void pause() { __asm__ volatile("isb"); }

    // The ticket holds the epoch and the number of unclaimed chunks. A successful exchange proves that
    // the epoch did not change after the job was read, because `run` cannot return, and thus cannot
    // publish another job, while a chunk of this epoch is unclaimed.
    bool claim() {
        uint64_t t = ticket_.load(std::memory_order_acquire);
        while (static_cast<uint32_t>(t) != 0) {
            const Call   call    = call_.load(std::memory_order_relaxed);
            void * const context = context_.load(std::memory_order_relaxed);
            if (ticket_.compare_exchange_weak(t, t - 1, std::memory_order_acquire, std::memory_order_acquire)) {
                call(context, static_cast<uint32_t>(t) - 1);
                done_.fetch_add(1, std::memory_order_release);
                return true;
            }
        }
        return false;
    }

    void work() {
        pthread_set_qos_class_self_np(QOS_CLASS_USER_INTERACTIVE, 0);
        for (;;) {
            // Read the gate before `quit_`. The destructor writes them in the opposite order, so a worker that
            // sees the last gate value also sees `quit_`, and it cannot sleep on a gate that never changes again.
            const uint32_t gate = gate_.load(std::memory_order_acquire);
            if (quit_.load(std::memory_order_relaxed)) return;
            if ((gate & 1) == 0) {
                gate_.wait(gate);
            } else if (!claim()) {
                pause();
            }
        }
    }

    alignas(128) std::atomic<uint64_t> ticket_{ 0 };
    alignas(128) std::atomic<uint32_t> done_{ 0 };
    alignas(128) std::atomic<Call> call_{ nullptr };
    std::atomic<void *>      context_{ nullptr };
    std::atomic<uint32_t>    gate_{ 0 };
    std::atomic<bool>        quit_{ false };
    uint32_t                 epoch_ = 0;
    std::vector<std::thread> threads_;
};

}  // namespace cex
