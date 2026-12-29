// The shortcuts that the user can set. One place knows their names and which keys are free, for the pages, the sheet of
// shortcuts, and the command line.
//
//   keys_of(settings, Slot::paste_last)                         The keys, or nothing.
//   set_keys(settings, extra_slot(0), Binding::parse("fn"))     The first extra shortcut of the dictation.
//   taken_by(settings, keys, extra_slot(0))                     "Paste last", if that shortcut has the same keys.
#pragma once
#include "settings.hpp"

namespace cex {

enum class Slot : uint8_t { dictation, paste_last, cancel, area, window, screen, text, record, annotate, extra };  // `extra` is the first of four.

inline constexpr size_t         kMaxExtraShortcuts = 4;
constexpr Slot                  extra_slot(size_t i) { return static_cast<Slot>(std::to_underlying(Slot::extra) + i); }
constexpr std::optional<size_t> extra_index(Slot slot) { return slot < Slot::extra ? std::nullopt : std::optional<size_t>(std::to_underlying(slot) - std::to_underlying(Slot::extra)); }

std::string            name_of(Slot slot);  // "Paste last", "Extra shortcut 2".
std::optional<Binding> keys_of(const Settings & s, Slot slot);
void                   set_keys(Settings & s, Slot slot, const std::optional<Binding> & keys);  // Without keys, an extra shortcut goes away.
// The name of another shortcut with these keys. Empty: they are free.
std::string taken_by(const Settings & s, const Binding & keys, Slot self);

}  // namespace cex
