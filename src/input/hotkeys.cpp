#include "hotkeys.hpp"

#include <Carbon/Carbon.h>

namespace cex {
namespace {
constexpr OSType kOwner = 'CexK';

UInt32 carbon_mods(Mods held) {
    return (held & mod::cmd ? cmdKey : 0) | (held & mod::shift ? shiftKey : 0) | (held & mod::opt ? optionKey : 0) | (held & mod::ctrl ? controlKey : 0);
}
}  // namespace

Hotkeys::~Hotkeys() {
    set({}, 0);
    if (handler_) RemoveEventHandler(handler_);
}

void Hotkeys::set(std::span<const Key> keys, Mods held) {
    for (const auto key : keys_) UnregisterEventHotKey(key);
    keys_.clear();
    held_ = held;
    if (keys.empty()) return;
    if (!handler_) {
        constexpr EventTypeSpec kEvents[] = { { kEventClassKeyboard, kEventHotKeyPressed }, { kEventClassKeyboard, kEventHotKeyReleased } };
        InstallEventHandler(
            GetApplicationEventTarget(),
            [](EventHandlerCallRef, EventRef event, void * context) -> OSStatus {
                const auto &  self = *static_cast<Hotkeys *>(context);
                EventHotKeyID id{};
                if (GetEventParameter(event, kEventParamDirectObject, typeEventHotKeyID, nullptr, sizeof id, nullptr, &id) != noErr || id.signature != kOwner) return eventNotHandledErr;
                const auto kind = GetEventKind(event) == kEventHotKeyPressed ? KeyEvent::Kind::down : KeyEvent::Kind::up;
                self.on_event_({ .kind = kind, .key = static_cast<KeyCode>(id.id), .mods = self.held_, .time = Clock::now() });
                return noErr;
            },
            std::size(kEvents), kEvents, this, &handler_);
    }
    for (const Key & k : keys) {
        EventHotKeyRef key = nullptr;
        if (RegisterEventHotKey(k.code, carbon_mods(held), { kOwner, k.letter }, GetApplicationEventTarget(), 0, &key) == noErr) keys_.push_back(key);
    }
}

}  // namespace cex
