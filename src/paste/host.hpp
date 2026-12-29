// The parts of macOS that a paste needs: keys, and the app in front. A test uses a fake, because real keys go to the app of
// the user. The clipboard needs no fake: $CEX_CLIPBOARD selects a private one.
#pragma once
#include "../input/keyboard.hpp"
#include "../system/apps.hpp"

namespace cex {

class PasteHost : NoCopy {
  public:
    virtual ~PasteHost() = default;
    virtual void                       prepare()                              = 0;  // Reads the keyboard layout now, so that `press` is fast.
    virtual bool                       press(KeyCode letter, Mods held)       = 0;  // False without the accessibility permission.
    virtual bool                       type(std::string_view text)            = 0;  // As one key press. 20 bytes at most.
    [[nodiscard]] virtual bool         secure_input()                         = 0;  // The user types a password.
    [[nodiscard]] virtual AppInfo      front_app()                            = 0;
    virtual bool                       activate(const std::string & bundle_id) = 0;
    [[nodiscard]] virtual Subscription on_front_app(Fn<void(const AppInfo &)> f) = 0;
    // Puts a text on the clipboard that stays there, but that clipboard managers ignore.
    virtual void keep_on_clipboard(std::string_view text) = 0;
};
std::unique_ptr<PasteHost> mac_paste_host();

}  // namespace cex
