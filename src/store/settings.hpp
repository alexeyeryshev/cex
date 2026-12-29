// All settings of the app. To add a setting: add a member with its default value, and one line in `kFields<Settings>`.
// The settings file, the command line, the control socket, and the settings window then know it.
#pragma once
#include "../base/fields.hpp"
#include "../base/signal.hpp"
#include "../input/binding.hpp"
#include "rules.hpp"

#include <ranges>

namespace cex {

enum class Skin : uint8_t { holy, standard, blood };
enum class Appearance : uint8_t { dark, light, system };
enum class AppIcon : uint8_t { grail, ruby, classic, garnet, capillary, eclipse };
enum class Scope : uint8_t { hex_pearl, hex_ember, ghost_matrix, silk_braid, horizon_line };
enum class HudMotion : uint8_t { glass_sonar, glass_melt, glass_tuck, orb, comet, heartbeat, cathode, sonar, prism, aperture, pendulum, quiet };
enum class HudAnchor : uint8_t { automatic, bottom, top, notch };
enum class Rim : uint8_t { sanguine, garnet, flare, pearl, split, prism, grail };
enum class Sound : uint8_t { off, taptic, felt, drop, whisper, soft, thock, kalimba, wood, analog, click, classic, subtle };
enum class OtherAudio : uint8_t { nothing, duck, muffle, mute, pause };  // What happens to music during a dictation.
enum class Device : uint8_t { automatic, metal, cpu };
enum class Retention : uint8_t { off, day, week, month, forever };
enum class MeetingPolicy : uint8_t { ask, always_record, never_offer };
enum class Corner : uint8_t { top_left, top_right, bottom_left, bottom_right };
enum class ImageFormat : uint8_t { png, jpeg };
enum class VideoCodec : uint8_t { h264, hevc };

template <> inline constexpr auto kNames<Skin>       = names<Skin>({ { Skin::holy, "holy" }, { Skin::standard, "standard" }, { Skin::blood, "blood" } });
template <> inline constexpr auto kNames<Appearance> = names<Appearance>({ { Appearance::dark, "dark" }, { Appearance::light, "light" }, { Appearance::system, "system" }, { Appearance::system, "auto" } });
template <> inline constexpr auto kNames<AppIcon> =
    names<AppIcon>({ { AppIcon::grail, "grail" }, { AppIcon::ruby, "ruby" }, { AppIcon::classic, "classic" }, { AppIcon::garnet, "garnet" }, { AppIcon::capillary, "capillary" }, { AppIcon::eclipse, "eclipse" } });
template <> inline constexpr auto kNames<Scope> = names<Scope>({
    { Scope::hex_pearl, "hex-pearl" },       { Scope::hex_ember, "hex-ember" }, { Scope::ghost_matrix, "ghost-matrix" }, { Scope::silk_braid, "silk-braid" },
    { Scope::horizon_line, "horizon-line" }, { Scope::hex_pearl, "pearl" },     { Scope::hex_pearl, "hex" },             { Scope::hex_pearl, "1" },
    { Scope::hex_ember, "ember" },           { Scope::hex_ember, "amber" },     { Scope::hex_ember, "2" },               { Scope::ghost_matrix, "ghost" },
    { Scope::ghost_matrix, "floating" },     { Scope::ghost_matrix, "3" },      { Scope::silk_braid, "silk" },           { Scope::silk_braid, "ribbon" },
    { Scope::silk_braid, "4" },              { Scope::horizon_line, "horizon" }, { Scope::horizon_line, "line" },        { Scope::horizon_line, "5" },
});
template <> inline constexpr auto kNames<HudMotion> = names<HudMotion>({
    { HudMotion::glass_sonar, "glass-sonar" }, { HudMotion::glass_melt, "glass-melt" }, { HudMotion::glass_tuck, "glass-tuck" }, { HudMotion::orb, "orb" },
    { HudMotion::comet, "comet" },             { HudMotion::heartbeat, "heartbeat" },   { HudMotion::cathode, "cathode" },       { HudMotion::sonar, "sonar" },
    { HudMotion::prism, "prism" },             { HudMotion::aperture, "aperture" },     { HudMotion::pendulum, "pendulum" },     { HudMotion::quiet, "quiet" },
    { HudMotion::glass_sonar, "caustic" },     { HudMotion::glass_sonar, "pop" },       { HudMotion::glass_melt, "melt" },       { HudMotion::glass_melt, "zip" },
    { HudMotion::glass_tuck, "tuck" },         { HudMotion::orb, "mercury" },           { HudMotion::heartbeat, "keycap" },      { HudMotion::cathode, "crt" },
    { HudMotion::sonar, "ripple" },            { HudMotion::aperture, "iris" },         { HudMotion::glass_sonar, "prism-caustic" }, { HudMotion::glass_sonar, "clean-pop" },
    { HudMotion::glass_sonar, "gsonar" },      { HudMotion::glass_melt, "zip-shut" },   { HudMotion::glass_melt, "gmelt" },     { HudMotion::glass_tuck, "edge-fade" },
    { HudMotion::glass_tuck, "gtuck" },        { HudMotion::orb, "drop" },              { HudMotion::orb, "classic" },
    // Hex 4 also has numbers.
    { HudMotion::glass_sonar, "0" }, { HudMotion::glass_melt, "1" }, { HudMotion::glass_tuck, "2" }, { HudMotion::orb, "3" },      { HudMotion::comet, "4" },     { HudMotion::heartbeat, "5" },
    { HudMotion::cathode, "6" },     { HudMotion::sonar, "7" },      { HudMotion::prism, "8" },      { HudMotion::aperture, "9" }, { HudMotion::pendulum, "10" }, { HudMotion::quiet, "11" },
});
template <> inline constexpr auto kNames<HudAnchor> = names<HudAnchor>({ { HudAnchor::automatic, "auto" }, { HudAnchor::bottom, "bottom_center" }, { HudAnchor::top, "top_center" },
                                                                        { HudAnchor::notch, "notch" }, { HudAnchor::bottom, "bottom" }, { HudAnchor::top, "top" } });
template <> inline constexpr auto kNames<Rim>       = names<Rim>({ { Rim::sanguine, "sanguine" }, { Rim::garnet, "garnet" }, { Rim::flare, "flare" }, { Rim::pearl, "pearl" }, { Rim::split, "split" }, { Rim::prism, "prism" }, { Rim::grail, "grail" } });
template <> inline constexpr auto kNames<Sound>     = names<Sound>({
    { Sound::off, "off" },       { Sound::taptic, "taptic" },     { Sound::felt, "felt" },   { Sound::drop, "drop" },     { Sound::whisper, "whisper" },
    { Sound::soft, "soft" },     { Sound::thock, "thock" },       { Sound::kalimba, "kalimba" }, { Sound::wood, "wood" }, { Sound::analog, "analog" },
    { Sound::click, "click" },   { Sound::classic, "classic" },   { Sound::subtle, "subtle" }, { Sound::off, "none" },    { Sound::kalimba, "signature" },
    { Sound::subtle, "on" },     { Sound::subtle, "true" },       { Sound::subtle, "1" },    { Sound::off, "false" },     { Sound::off, "0" },
    { Sound::taptic, "tick" },   { Sound::drop, "droplet" },      { Sound::drop, "water" },  { Sound::whisper, "air" },   { Sound::analog, "analogue" },
    // The names in Hex 3.
    { Sound::soft, "soft_tone" }, { Sound::soft, "soft-tone" }, { Sound::analog, "warm_synth" }, { Sound::analog, "warm-synth" }, { Sound::classic, "classic_keys" }, { Sound::classic, "classic-keys" },
});
template <> inline constexpr auto kNames<OtherAudio> = names<OtherAudio>({
    { OtherAudio::nothing, "nothing" }, { OtherAudio::duck, "duck" },  { OtherAudio::muffle, "muffle" }, { OtherAudio::mute, "mute" },
    { OtherAudio::pause, "pause" },     { OtherAudio::nothing, "off" }, { OtherAudio::nothing, "none" }, { OtherAudio::duck, "lower" },
    { OtherAudio::muffle, "underwater" }, { OtherAudio::muffle, "lowpass" },
});
template <> inline constexpr auto kNames<Device>    = names<Device>({ { Device::automatic, "auto" }, { Device::metal, "metal" }, { Device::cpu, "cpu" }, { Device::metal, "gpu" }, { Device::automatic, "" } });
template <> inline constexpr auto kNames<Retention> = names<Retention>({
    { Retention::off, "off" },     { Retention::day, "24h" },   { Retention::week, "7d" },     { Retention::month, "30d" },   { Retention::forever, "forever" },
    { Retention::off, "none" },    { Retention::day, "day" },   { Retention::week, "week" },   { Retention::month, "month" },
});
template <> inline constexpr auto kNames<MeetingPolicy> = names<MeetingPolicy>({
    { MeetingPolicy::ask, "ask" }, { MeetingPolicy::always_record, "always_record" }, { MeetingPolicy::never_offer, "never_offer" },
    { MeetingPolicy::always_record, "always" }, { MeetingPolicy::never_offer, "never" }, { MeetingPolicy::never_offer, "off" }, { MeetingPolicy::ask, "ask_each_time" },
});
template <> inline constexpr auto kNames<Corner>      = names<Corner>({ { Corner::top_left, "top_left" }, { Corner::top_right, "top_right" }, { Corner::bottom_left, "bottom_left" }, { Corner::bottom_right, "bottom_right" } });
template <> inline constexpr auto kNames<ImageFormat> = names<ImageFormat>({ { ImageFormat::png, "png" }, { ImageFormat::jpeg, "jpg" }, { ImageFormat::jpeg, "jpeg" } });
template <> inline constexpr auto kNames<VideoCodec>  = names<VideoCodec>({ { VideoCodec::h264, "h264" }, { VideoCodec::hevc, "hevc" }, { VideoCodec::hevc, "h265" } });

// Entries from before this time go away. Empty for `forever`, and also for `off`, which only stops new entries.
std::optional<int64_t> cutoff(Retention r, int64_t now_ms);
// Two bundle ids of the same app. OpenCode Rune has more than one, and iTerm counts as a terminal.
bool same_app(std::string_view bundle_id, std::string_view other);

// The answer to "record this meeting?" for one meeting app.
struct MeetingApp {
    std::string   key, label;
    MeetingPolicy policy = MeetingPolicy::ask;
    bool          operator==(const MeetingApp &) const = default;
};
template <> inline constexpr auto kFields<MeetingApp> = std::tuple{ Field{ "key", &MeetingApp::key }, Field{ "label", &MeetingApp::label }, Field{ "policy", &MeetingApp::policy } };
// As text: "us.zoom.xos|Zoom|ask;meet.google.com|Google Meet|always_record". An item that is not complete goes away.
std::vector<MeetingApp> parse_meeting_apps(std::string_view text);

inline constexpr int    kMaxHudGap = 400;  // Points.
inline constexpr size_t kMaxPhrase = 120, kMaxSignature = 200;  // Bytes.

struct Settings {
    // Shortcuts
    Binding                hotkey                 = Binding::dictation();
    std::vector<Binding>   extra_dictation_hotkeys;  // They work next to `hotkey`. At most four.
    std::optional<Binding> paste_last_hotkey      = Binding::paste_last();
    CancelKey              cancel_hotkey          = {};
    bool                   caps_lock_dictation    = false;
    bool                   middle_mouse_dictation = false;

    // Speech
    std::string model_path;          // Empty: the default model.
    std::string model_lang           = "auto";
    Device      compute_device       = Device::automatic;
    std::string mic_uid;             // Empty: the default microphone of the system.
    bool        avoid_bt_hfp         = true;  // Do not use a Bluetooth microphone: it damages the sound of the headphones.
    bool        keep_mic_open        = true;
    bool        save_audio           = false;
    bool        streaming            = false;
    bool        screen_vocab_enabled = true;

    // Text
    bool                     cleanup_enabled        = true;
    bool                     commands_enabled       = true;
    bool                     spoken_symbols_enabled = false;
    bool                     stop_phrase_enabled    = false;
    std::string              stop_phrase_text       = "stop dictation";
    std::string              dictation_transform;
    bool                     ax_continuation_enabled = true;
    bool                     app_modes_enabled       = true;
    std::vector<Replacement> replacements;
    std::vector<Snippet>     snippets;
    std::vector<Term>        vocabulary;
    std::vector<TextCommand> personal_commands;
    std::vector<Mode>        dictation_modes = { Mode{ .id = "global", .name = "Global", .global = true } };

    // Output
    Sound                    sfx_preset            = Sound::off;
    double                   sfx_volume            = 0.65;
    OtherAudio               while_dictating_media = OtherAudio::nothing;
    std::vector<std::string> auto_submit_apps      = { "anomaly.opencode-rune" };  // The app presses Return after a paste.

    // Look
    Skin                 theme                = Skin::holy;
    Appearance           appearance           = Appearance::dark;
    AppIcon              app_icon             = AppIcon::grail;
    bool                 show_dock_icon       = true;
    bool                 hud_visible          = true;
    std::optional<bool>  live_preview;        // Unset: on if the model can stream.
    Scope                scope                = Scope::hex_pearl;
    HudMotion            hud_motion           = HudMotion::glass_sonar;
    int                  hud_height           = 28;
    HudAnchor            anchor               = HudAnchor::automatic;
    Rim                  live_words_rim       = Rim::grail;
    int                  live_words_max_width = 420;
    bool                 haptics              = true;

    // History
    Retention history_retention   = Retention::forever;
    int       typing_wpm          = 45;
    bool      history_stats_strip = true;

    // Labs
    bool        keep_on_clipboard           = false;
    bool        copy_only                   = false;
    bool        return_to_app               = false;
    bool        toggle_stop_immediately     = false;
    bool        cancel_any_mode             = false;
    bool        keep_cancelled_words        = false;
    bool        unload_idle                 = false;
    int         unload_idle_minutes         = 15;
    bool        hide_menu_bar_icon          = false;
    bool        labs_hud_height             = false;  // The gap below replaces its default. The thickness of the pill is `hud_height`.
    int         labs_hud_bottom_gap         = 24;     // Points between the pill and the Dock.
    bool        spoken_formatting_enabled   = false;
    bool        filler_words_enabled        = false;
    bool        tech_words_enabled          = false;
    bool        strip_trailing_period       = false;
    bool        signature_enabled           = false;
    bool        signature_same_line         = false;
    std::string signature_text;
    bool        clipboard_phrase_enabled    = false;
    std::string clipboard_phrase_text       = "paste clipboard";
    bool        meeting_exclude_dictation   = false;
    bool        hide_meeting_menu_bar_timer = false;
    bool        screenshot_auto_close       = false;
    bool        confirm_quick_access_delete = false;

    // Meetings
    bool                    meetings_enabled               = false;
    MeetingPolicy           meetings_policy                = MeetingPolicy::ask;
    Retention               meetings_retention             = Retention::week;
    std::vector<MeetingApp> meetings_providers;
    bool                    meetings_indicator             = true;
    bool                    meetings_reminder              = true;  // Before an event of the calendar.
    bool                    meetings_stop_on_end           = false;
    bool                    meetings_speaker_names         = true;
    bool                    meetings_descriptive_filenames = true;
    std::string             meetings_output_folder;
    Corner                  meeting_capsule_corner         = Corner::top_right;

    // Capture
    bool                   capture_enabled          = true;
    ImageFormat            capture_format           = ImageFormat::png;
    int                    capture_jpeg_quality     = 90;
    bool                   capture_scale_1x         = false;
    bool                   capture_copy_file        = true;
    bool                   capture_save_file        = true;
    bool                   capture_quick_access     = true;
    Corner                 capture_stack_corner     = Corner::bottom_left;
    bool                   capture_freeze_screen    = true;
    int                    capture_timer_seconds    = 0;
    int                    capture_frame_rate       = 60;
    int                    capture_max_resolution   = 0;  // Pixels of the short side. 0: no limit.
    VideoCodec             capture_record_codec     = VideoCodec::h264;
    bool                   capture_record_mic       = true;
    bool                   capture_record_sys_audio = false;
    bool                   capture_record_copy_file = false;
    bool                   capture_record_save_file = true;
    std::optional<Binding> capture_area_hotkey, capture_window_hotkey, capture_screen_hotkey, capture_text_hotkey, capture_record_hotkey, capture_annotate_hotkey;
    std::string            capture_folder;

    // Connections
    bool local_api_enabled = false;  // The HTTP server on 127.0.0.1 for other programs of the user.

    // State
    bool first_launch_done     = false;
    int  updater_rollout_bucket = -1;

    bool operator==(const Settings &) const = default;
};

namespace detail {
template <auto... Allowed> constexpr bool one_of(const int & v) { return ((v == Allowed) || ...); }
template <int Min, int Max> constexpr bool in_range(const int & v) { return v >= Min && v <= Max; }
constexpr bool has_key(const std::optional<Binding> & b) { return !b || b->key; }
template <size_t Max> constexpr bool short_text(const std::string & s) { return s.size() <= Max; }
constexpr bool two_words(const std::string & s) { return s.size() <= kMaxPhrase && trim(s).contains(' '); }
// A short phrase would end a dictation by accident. Each letter that is not ASCII starts with one of these bytes.
constexpr bool stop_phrase(const std::string & s) { return two_words(s) && std::ranges::count_if(s, [](char c) { return is_alpha(c) || (c & 0xC0) == 0xC0; }) >= 6; }
bool           script_names(const std::string & s);  // "lowercase, my-script". Without a script: "", "none", or "off".
bool           language(const std::string & s);      // "auto", or a tag such as "en" or "zh-hans".
constexpr bool unit(const double & v) { return v >= 0 && v <= 1; }
constexpr bool keeps(const Retention & r) { return r != Retention::off; }

inline constexpr const char * kKeys = "none, or a shortcut with a key such as custom:tap:opt+shift+V";
}  // namespace detail

#define CEX_SETTING(name, ...) Field{ #name, &Settings::name __VA_OPT__(, ) __VA_ARGS__ }
template <> inline constexpr auto kFields<Settings> = std::tuple{
    CEX_SETTING(hotkey, nullptr, "option-auto|option|right-option|both-options|cmd-shift|fn or -tap/-auto/-2x"),
    CEX_SETTING(extra_dictation_hotkeys, nullptr, "at most 4 shortcuts with different keys, such as custom:auto:End right-option-tap"),
    CEX_SETTING(paste_last_hotkey, detail::has_key, detail::kKeys),
    CEX_SETTING(cancel_hotkey, nullptr, "esc, none, or a shortcut such as custom:tap:F13"),
    CEX_SETTING(caps_lock_dictation),
    CEX_SETTING(middle_mouse_dictation),
    CEX_SETTING(model_path),
    CEX_SETTING(model_lang, detail::language, "auto or ISO language code"),
    CEX_SETTING(compute_device),
    CEX_SETTING(mic_uid),
    CEX_SETTING(avoid_bt_hfp),
    CEX_SETTING(keep_mic_open),
    CEX_SETTING(save_audio),
    CEX_SETTING(streaming),
    CEX_SETTING(screen_vocab_enabled),
    CEX_SETTING(cleanup_enabled),
    CEX_SETTING(commands_enabled),
    CEX_SETTING(spoken_symbols_enabled),
    CEX_SETTING(stop_phrase_enabled),
    CEX_SETTING(stop_phrase_text, detail::stop_phrase, "at least two words and six letters"),
    CEX_SETTING(dictation_transform, detail::script_names, "names of scripts, such as lowercase,my-script"),
    CEX_SETTING(ax_continuation_enabled),
    CEX_SETTING(app_modes_enabled),
    CEX_SETTING(replacements),
    CEX_SETTING(snippets),
    CEX_SETTING(vocabulary),
    CEX_SETTING(personal_commands),
    CEX_SETTING(dictation_modes),
    CEX_SETTING(sfx_preset),
    CEX_SETTING(sfx_volume, detail::unit, "a number from 0 to 1"),
    CEX_SETTING(while_dictating_media),
    CEX_SETTING(auto_submit_apps),
    CEX_SETTING(theme),
    CEX_SETTING(appearance),
    CEX_SETTING(app_icon),
    CEX_SETTING(show_dock_icon),
    CEX_SETTING(hud_visible),
    CEX_SETTING(live_preview),
    CEX_SETTING(scope),
    CEX_SETTING(hud_motion),
    CEX_SETTING(hud_height, detail::one_of<26, 28, 30>, "26|28|30"),
    CEX_SETTING(anchor),
    CEX_SETTING(live_words_rim),
    CEX_SETTING(live_words_max_width, detail::one_of<320, 420, 492>, "320|420|492"),
    CEX_SETTING(haptics),
    CEX_SETTING(history_retention),
    CEX_SETTING(typing_wpm, detail::in_range<0, 10'000>, "integer 0..10000"),
    CEX_SETTING(history_stats_strip),
    CEX_SETTING(keep_on_clipboard),
    CEX_SETTING(copy_only),
    CEX_SETTING(return_to_app),
    CEX_SETTING(toggle_stop_immediately),
    CEX_SETTING(cancel_any_mode),
    CEX_SETTING(keep_cancelled_words),
    CEX_SETTING(unload_idle),
    CEX_SETTING(unload_idle_minutes, detail::one_of<5, 15, 30, 60>, "5|15|30|60"),
    CEX_SETTING(hide_menu_bar_icon),
    CEX_SETTING(labs_hud_height),
    CEX_SETTING(labs_hud_bottom_gap, detail::in_range<0, kMaxHudGap>, "0..400"),
    CEX_SETTING(spoken_formatting_enabled),
    CEX_SETTING(filler_words_enabled),
    CEX_SETTING(tech_words_enabled),
    CEX_SETTING(strip_trailing_period),
    CEX_SETTING(signature_enabled),
    CEX_SETTING(signature_same_line),
    CEX_SETTING(signature_text, detail::short_text<kMaxSignature>, "at most 200 bytes"),
    CEX_SETTING(clipboard_phrase_enabled),
    CEX_SETTING(clipboard_phrase_text, detail::two_words, "at least two words"),
    CEX_SETTING(meeting_exclude_dictation),
    CEX_SETTING(hide_meeting_menu_bar_timer),
    CEX_SETTING(screenshot_auto_close),
    CEX_SETTING(confirm_quick_access_delete),
    CEX_SETTING(meetings_enabled),
    CEX_SETTING(meetings_policy),
    CEX_SETTING(meetings_retention, detail::keeps, "24h|7d|30d|forever"),
    CEX_SETTING(meetings_providers),
    CEX_SETTING(meetings_indicator),
    CEX_SETTING(meetings_reminder),
    CEX_SETTING(meetings_stop_on_end),
    CEX_SETTING(meetings_speaker_names),
    CEX_SETTING(meetings_descriptive_filenames),
    CEX_SETTING(meetings_output_folder),
    CEX_SETTING(meeting_capsule_corner),
    CEX_SETTING(capture_enabled),
    CEX_SETTING(capture_format),
    CEX_SETTING(capture_jpeg_quality, detail::in_range<1, 100>, "integer 1..100"),
    CEX_SETTING(capture_scale_1x),
    CEX_SETTING(capture_copy_file),
    CEX_SETTING(capture_save_file),
    CEX_SETTING(capture_quick_access),
    CEX_SETTING(capture_stack_corner),
    CEX_SETTING(capture_freeze_screen),
    CEX_SETTING(capture_timer_seconds, detail::in_range<0, 60>, "integer 0..60"),
    CEX_SETTING(capture_frame_rate, detail::in_range<1, 120>, "integer 1..120"),
    CEX_SETTING(capture_max_resolution, detail::in_range<0, 16'384>, "integer 0..16384"),
    CEX_SETTING(capture_record_codec),
    CEX_SETTING(capture_record_mic),
    CEX_SETTING(capture_record_sys_audio),
    CEX_SETTING(capture_record_copy_file),
    CEX_SETTING(capture_record_save_file),
    CEX_SETTING(capture_area_hotkey, detail::has_key, detail::kKeys),
    CEX_SETTING(capture_window_hotkey, detail::has_key, detail::kKeys),
    CEX_SETTING(capture_screen_hotkey, detail::has_key, detail::kKeys),
    CEX_SETTING(capture_text_hotkey, detail::has_key, detail::kKeys),
    CEX_SETTING(capture_record_hotkey, detail::has_key, detail::kKeys),
    CEX_SETTING(capture_annotate_hotkey, detail::has_key, detail::kKeys),
    CEX_SETTING(capture_folder),
    CEX_SETTING(local_api_enabled),
    CEX_SETTING(first_launch_done),
    CEX_SETTING(updater_rollout_bucket),
};
#undef CEX_SETTING

// A setting as text, for the command line and the control socket: "1", "option-auto", "a=>b;c=>d". Other lists of structs are
// JSON. They also know the names `scope_style` and `onboarding_done` of Hex 4.
std::optional<std::string> setting_text(const Settings & s, std::string_view key);
// A new list replaces the old one, so a list with a damaged item is an error. Only an empty text or "[]" removes everything.
Result<>                   set_setting(Settings & s, std::string_view key, std::string_view text);
std::vector<std::string>   setting_keys();
std::string                setting_values(std::string_view key);  // What `set_setting` accepts: "26|28|30". Empty for any text.

// Keeps the settings in a JSON file that contains only the values that differ from the defaults. A damaged file gets a copy
// with the name "settings.json.damaged". If Cex does not know how long the user wants to keep the data, it keeps the data.
//
//   settings->haptics                                        Reads a value.
//   settings.update([](Settings & s) { s.haptics = false; })  Writes the file, then tells the app.
class SettingsStore : NoCopy {
  public:
    explicit SettingsStore(std::string path);
    const Settings & operator*() const { return now_; }
    const Settings * operator->() const { return &now_; }

    Result<> update(Fn<void(Settings &)> change);
    // Reads the file again if another program changed it.
    void reload();
    [[nodiscard]] const std::string & path() const { return path_; }

    Signal<const Settings &> changed;  // The argument is the state before the change.

  private:
    Result<bool> read();  // True if the file is different from the last read. An error if it is there, but Cex cannot read it.
    std::string               path_;
    Settings                  now_;
    json::Object              unknown_;  // Values from a newer version of the app. They stay in the file.
    std::tuple<int64_t, int64_t, uint64_t> stamp_{ -1, -1, 0 };
};

}  // namespace cex
