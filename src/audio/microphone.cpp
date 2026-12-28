#include "microphone.hpp"

#include "../base/async.hpp"
#include "../base/log.hpp"
#include "blocks.hpp"
#include "devices.hpp"

#include <algorithm>

namespace cex {
namespace {

using namespace std::chrono_literals;

// The answer of the audio queue. The calls to macOS take some milliseconds, and some hundred for a Bluetooth device.
struct Look {
    Inputs                             inputs;
    std::shared_ptr<void>              watch;
    std::optional<InputDevice>         device;  // The device to use.
    std::optional<InputHardware::Open> open;    // Empty: the open device stays.
    uint64_t                           id;      // Of `open`.
    bool                               waits = false;  // Another device is better, but a recording runs.
    std::string                        error;
};

}  // namespace

struct Microphone::Listener::State {
    Impl *                         microphone;  // Null after the end.
    Fn<void(const AudioBlock &)> block;
};

struct Microphone::Impl {
    Impl(Microphone & m, std::unique_ptr<InputHardware> h) : owner(m), hardware(std::move(h)) {}
    ~Impl() {
        for (const auto & l : listeners) l->microphone = nullptr;
        close();
    }

    [[nodiscard]] bool recording() const { return !listeners.empty(); }
    [[nodiscard]] bool needed() const { return recording() || options.keep_open; }

    void update() { needed() ? look() : close(); }
    // Reads the list of the devices, and opens the best one if somebody needs it.
    void look() {
        if (looking) return void(again = true);
        looking = true;
        stale   = false;
        retry   = {};
        queue.run([this, w = alive.weak(), id = ++last_id, h = hardware, o = options, before = inputs, current = open ? device.uid : "", busy = recording(), needed = needed(), watched = watch != nullptr] {
            // The device calls these functions. An old device can call them after the start of a new one.
            const auto ready = [this, w] { if (!w.expired()) drain(); };
            const auto ended = [this, w, id] { if (!w.expired() && id == open_id) lost(); };
            Look       l{ .id = id };
            if (!watched) l.watch = h->watch([this, w] { if (!w.expired()) look(); });
            l.inputs            = h->inputs();
            const auto * target = choose_input(l.inputs, o);
            // A recording changes its device only if the device is gone, or if the system has a new default device.
            if (const auto * d = l.inputs.find(current); d && busy && before && before->standard == l.inputs.standard) l.waits = target != d, target = d;
            for (int attempt = 0; needed && target && attempt < 2 && !l.device; ++attempt) {
                if (target->uid == current) {
                    l.device = *target;
                } else if (auto opened = h->open(target->uid, ready, ended)) {
                    l.device = *target;
                    l.open   = std::move(*opened);
                } else {
                    l.error = opened.error().message;
                    target  = choose_input(l.inputs, o, target->uid);
                }
            }
            if (needed && !target && l.error.empty()) l.error = "No microphone input";
            on_main([this, w, l = std::move(l)]() mutable {
                if (!w.expired()) looked(std::move(l));
            });
        });
    }
    void looked(Look l) {
        looking = false;
        if (l.watch) watch = std::move(l.watch);
        const bool changed = inputs != l.inputs;
        inputs             = std::move(l.inputs);
        stale              = stale || l.waits;
        if (l.open) {
            drain();
            close();
            open      = std::move(l.open);
            open_id   = l.id;
            device    = *l.device;
            last_rate = static_cast<int>(open->tape->rate());
            read      = 0;
            backoff   = {};
            blocks.emplace(open->tape->rate(), gate);
            open->tape->wake(recording());
            log("microphone: {} at {:.0f} Hz", device.built_in ? "built-in" : "external", open->tape->rate());
        } else if (!l.error.empty()) {
            close();
            // A change of the devices also starts a new look, so the attempts can end.
            backoff = std::max<std::chrono::milliseconds>(250ms, 2 * backoff);
            if (backoff <= 4s) retry = Timer::once(backoff, [this] { update(); }, 50ms);
        }
        if (changed) owner.devices_changed();
        if (!open && !l.error.empty() && recording()) owner.failed(l.error);
        if (std::exchange(again, false)) look();
        else if (!needed()) close();
    }

    // The device ended or changed. The next look opens it again, or another one.
    void lost() {
        drain();
        close();
        update();
    }
    void close() {
        if (open) queue.run([o = std::exchange(open, {})] {});
        blocks.reset();
    }
    // A device can stop without a message, for example after sleep. A new device needs more time for its first sound.
    [[nodiscard]] bool stalled() const { return open && Clock::now() - open->tape->last_write() > (open->tape->end() ? 1500ms : 4000ms); }

    // Gives the new audio to all listeners.
    void drain() {
        if (!open || !recording()) return;
        const uint64_t end   = open->tape->end();
        const auto     audio = open->tape->read(std::exchange(read, end), end);
        const auto     now   = listeners;  // A listener can end during this loop.
        blocks->add(audio, [&](const AudioBlock & b) {
            for (const auto & l : now)
                if (l->microphone) l->block(b);
        });
    }
    void begin(const std::shared_ptr<Listener::State> & l, std::chrono::milliseconds before) {
        if (stalled()) close();
        if (open) {
            drain();
            const uint64_t end = open->tape->end(), past = std::min(end, static_cast<uint64_t>(open->tape->rate() * static_cast<double>(before.count()) / 1000));
            if (!recording()) {
                learn(end - past);
                gate.begin();
            }
            // The new listener gets the past from a converter of its own. The first listener shares it from now on.
            BlockMaker own(open->tape->rate(), gate);
            own.add(open->tape->read(end - past, end), l->block);
            if (!recording()) blocks.emplace(std::move(own)), read = end;
            open->tape->wake(true);
        }
        listeners.push_back(l);
        watchdog = Timer(500ms, [this] { if (stalled()) lost(); }, 100ms);
        if (!open) update();
    }
    void end(Listener::State & l) {
        l.microphone = nullptr;
        std::erase_if(listeners, [](const auto & x) { return !x->microphone; });
        if (recording()) return;
        watchdog = {};
        if (open) open->tape->wake(false);
        // The rules for a recording are different, so look again. Without `keep_open` this closes the device.
        if (std::exchange(stale, false) || !options.keep_open) update();
    }
    // Hears the noise of the room before a recording, up to the position.
    void learn(uint64_t to) {
        const double rate = open->tape->rate();
        const auto   room = open->tape->read(read, to);
        const auto   step = static_cast<size_t>(rate / 50);
        for (size_t at = 0; at + step <= room.size(); at += step) gate.learn(level_of(std::span(room).subspan(at, step)).rms, 320);
    }

    Microphone &                                  owner;
    std::shared_ptr<InputHardware>                hardware;
    Options                                       options;
    std::vector<std::shared_ptr<Listener::State>> listeners;
    std::optional<Inputs>                         inputs;  // After the first look.
    std::shared_ptr<void>                         watch;
    std::optional<InputHardware::Open>            open;
    InputDevice                                   device;  // Of `open`.
    int                                           last_rate = 0;
    uint64_t                                      read = 0;  // The position in the tape after the last block.
    VoiceGate                                     gate;
    std::optional<BlockMaker>                     blocks;
    bool                                          looking = false, again = false, stale = false;
    uint64_t                                      last_id = 0, open_id = 0;
    std::chrono::milliseconds                     backoff{};
    Timer                                         retry, watchdog;
    Alive                                         alive;
    SerialQueue                                   queue{ "local.cex.microphone", Qos::interactive };
};

Microphone::Microphone() : Microphone(system_inputs()) {}
Microphone::Microphone(std::unique_ptr<InputHardware> hardware) : impl_(std::make_unique<Impl>(*this, std::move(hardware))) {}
Microphone::~Microphone() = default;

void Microphone::configure(const Options & options) {
    if (std::exchange(impl_->options, options) == options) return;
    if (impl_->recording()) impl_->stale = true;
    else impl_->update();
}
std::span<const InputDevice> Microphone::devices() const {
    if (!impl_->inputs) return impl_->look(), std::span<const InputDevice>{};
    return impl_->inputs->devices;
}
bool Microphone::open() const { return impl_->open.has_value(); }
int  Microphone::rate() const { return impl_->last_rate; }

Result<std::unique_ptr<Microphone::Listener>> Microphone::listen(std::chrono::milliseconds before, Fn<void(const AudioBlock &)> block) {
    if (impl_->inputs && impl_->watch && impl_->inputs->devices.empty()) return fail("No microphone input");
    auto listener    = std::make_unique<Listener>();
    listener->state_ = std::make_shared<Listener::State>(impl_.get(), std::move(block));
    impl_->begin(listener->state_, before);
    return listener;
}
Microphone::Listener::~Listener() {
    if (state_->microphone) state_->microphone->end(*state_);
}
void Microphone::Listener::flush() {
    if (state_->microphone) state_->microphone->drain();
}

}  // namespace cex
