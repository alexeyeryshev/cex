#include "devices.hpp"

#include "../base/text.hpp"
#include "hal.hpp"

#include <algorithm>

namespace cex {

// A virtual device that plays the sound of other apps.
static bool is_loopback(std::string_view name) {
    constexpr std::string_view kNames[] = { "BlackHole", "Loopback", "Soundflower", "Background Music", "Hex Microphone" };
    return std::ranges::any_of(kNames, [&](auto n) { return find_ascii(name, n) != std::string::npos; });
}

const InputDevice * Inputs::find(std::string_view uid) const {
    const auto it = std::ranges::find(devices, uid, &InputDevice::uid);
    return it == devices.end() ? nullptr : &*it;
}

const InputDevice * choose_input(const Inputs & inputs, const Microphone::Options & options, std::string_view failed) {
    const auto * chosen = inputs.find(options.device);
    if (!options.device.empty() && !(chosen && inputs.off(*chosen))) {
        if (chosen && chosen->uid != failed) return chosen;
        failed = options.device;
    }
    const auto * standard = inputs.find(inputs.standard);
    if (standard && inputs.off(*standard)) standard = nullptr;
    const auto best = [&](const auto & allowed) {
        const InputDevice * found = nullptr;
        for (const auto & d : inputs.devices)
            if (d.uid != failed && !inputs.off(d) && allowed(d) && (!found || (found->built_in && !d.built_in))) found = &d;  // An external microphone is better.
        return found;
    };
    if (options.avoid_bluetooth && standard && standard->bluetooth)
        if (const auto * d = best([](const auto & x) { return !x.bluetooth && !is_loopback(x.name); })) return d;
    if (standard && standard->uid != failed && (failed.empty() || !options.avoid_bluetooth || !standard->bluetooth)) return standard;
    return best([&](const auto & x) { return !options.avoid_bluetooth || !x.bluetooth; });
}

namespace {

constexpr auto kDevices  = kAudioHardwarePropertyDevices;
constexpr auto kStandard = kAudioHardwarePropertyDefaultInputDevice;

class SystemInputs final : public InputHardware {
  public:
    Inputs inputs() override {
        Inputs     all{ .lid_closed = hal::lid_is_closed() };
        const auto standard = hal::get<AudioObjectID>(kAudioObjectSystemObject, hal::property(kStandard)).value_or(kAudioObjectUnknown);
        for (const auto id : hal::list<AudioObjectID>(kAudioObjectSystemObject, hal::property(kDevices))) {
            if (hal::list<AudioObjectID>(id, hal::property(kAudioDevicePropertyStreams, kAudioObjectPropertyScopeInput)).empty()) continue;
            const auto  transport = hal::get<UInt32>(id, hal::property(kAudioDevicePropertyTransportType)).value_or(0);
            InputDevice d{ .uid       = hal::text(id, kAudioDevicePropertyDeviceUID),
                           .name      = hal::text(id, kAudioObjectPropertyName),
                           .bluetooth = transport == kAudioDeviceTransportTypeBluetooth || transport == kAudioDeviceTransportTypeBluetoothLE,
                           .built_in  = transport == kAudioDeviceTransportTypeBuiltIn };
            if (d.uid.empty() || d.uid.starts_with(kOwnDevice) || (id != standard && is_loopback(d.name))) continue;
            if (d.name.empty()) d.name = d.uid;
            if (id == standard) all.standard = d.uid;
            all.devices.push_back(std::move(d));
        }
        return all;
    }

    Result<Open> open(const std::string & uid, Fn<void()> ready, Fn<void()> lost) override {
        for (const auto id : hal::list<AudioObjectID>(kAudioObjectSystemObject, hal::property(kDevices))) {
            if (hal::text(id, kAudioDevicePropertyDeviceUID) != uid) continue;
            const auto format  = hal::get<AudioStreamBasicDescription>(id, hal::property(kAudioDevicePropertyStreamFormat, kAudioObjectPropertyScopeInput));
            auto       capture = hal::Capture::start(id, format.value_or(AudioStreamBasicDescription{}), std::move(ready));
            if (!capture) return std::unexpected(capture.error());
            return Open{ (*capture)->tape, std::make_shared<Running>(id, *capture, std::move(lost)) };
        }
        return fail("No microphone input");
    }

    std::shared_ptr<void> watch(Fn<void()> changed) override {
        struct Watches {
            explicit Watches(Fn<void()> f) : changed(std::move(f)) {}
            Fn<void()>    changed;
            hal::Watch    devices{ kAudioObjectSystemObject, kDevices, [this] { changed(); } }, standard{ kAudioObjectSystemObject, kStandard, [this] { changed(); } };
            hal::LidWatch lid{ [this] { changed(); } };
        };
        return std::make_shared<Watches>(std::move(changed));
    }

  private:
    struct Running {
        Running(AudioObjectID device, std::shared_ptr<hal::Capture> c, Fn<void()> f)
            : capture(std::move(c)), lost(std::move(f)), service(kAudioObjectSystemObject, kAudioHardwarePropertyServiceRestarted, [this] { lost(); }),
              alive(device, kAudioDevicePropertyDeviceIsAlive, [this, device] {
                  if (!hal::get<UInt32>(device, hal::property(kAudioDevicePropertyDeviceIsAlive)).value_or(0)) lost();
              }),
              rate(device, kAudioDevicePropertyNominalSampleRate, [this, device] {
                  if (hal::get<Float64>(device, hal::property(kAudioDevicePropertyNominalSampleRate)) != capture->tape->rate()) lost();
              }) {}
        std::shared_ptr<hal::Capture> capture;
        Fn<void()>                    lost;
        hal::Watch                    service, alive, rate;
    };
};

}  // namespace

std::unique_ptr<InputHardware> system_inputs() { return std::make_unique<SystemInputs>(); }

std::vector<InputDevice>   input_devices() { return SystemInputs().inputs().devices; }
std::optional<InputDevice> default_input_device() {
    const auto   all = SystemInputs().inputs();
    const auto * d   = all.find(all.standard);
    return d ? std::optional(*d) : std::nullopt;
}

}  // namespace cex
