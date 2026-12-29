// The permissions of macOS that the app needs. Main thread only.
//
//   if (!permissions.granted(Permission::microphone)) permissions.request(Permission::microphone);
//   watch   = permissions.watch();                                    // While a view shows the permissions.
//   changed = permissions.changed.connect([this](Permission) { ... });
#pragma once
#include "../base/async.hpp"
#include "../base/signal.hpp"

namespace cex {

enum class Permission : uint8_t { microphone, accessibility, input_monitoring, screen_recording, system_audio, calendar };
// macOS does not tell if the user denied accessibility, input monitoring, or screen recording. The answer is then `unknown`.
enum class Access : uint8_t { unknown, denied, granted };
Access ask_macos(Permission p);  // For any thread. This takes 2 ms.

// The list of `Permission::accessibility` in the System Settings. macOS 27 changed its name two times.
struct ControlList {
    std::string name = "Accessibility";
    bool        plus = false;  // The user adds the app with "+". Before macOS 27.3, the app is in the list after its question, with a switch.
    static ControlList of_macos();
};

class Permissions : NoCopy {
  public:
    // The answer of macOS. A question to macOS takes 2 ms, so the answer `granted` stays until the end of the app, and a
    // watch keeps the other answers. Hold a watch while a view shows them. No call asks the user, except `request`.
    [[nodiscard]] Access operator[](Permission p) const;
    [[nodiscard]] bool   granted(Permission p) const { return (*this)[p] == Access::granted; }
    // Shows the question of macOS, or the page of the System Settings if the user answered before.
    void request(Permission p);
    // After an update with another signature, macOS shows the app as allowed but does not let it work. This deletes the
    // old answer and asks again.
    void request_again(Permission p);
    void open_settings(Permission p);
    // macOS sends no message after a change, so the app looks once each second while someone holds a watch.
    [[nodiscard]] std::shared_ptr<void> watch();

    Signal<Permission> changed;

  private:
    Task<>                                       look();
    mutable std::array<std::optional<Access>, 6> last_;  // Empty if nobody read the permission before.
    std::weak_ptr<void>                          watch_;
    Timer                                        timer_;
    Alive                                        alive_;
};

}  // namespace cex
