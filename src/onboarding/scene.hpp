// The short plays of the guide: a chat in which somebody types replies by hand, and it goes wrong. A script is data. `Scene` gives each step its
// time, and each question about a moment is a function of the time, in seconds. The first key goes down soon after 0.
//
//     const Scene scene(launch_script(), 0.8f);
//     scene.draft(t);  scene.depth(t, 'A');  scene.light(t, line);
#pragma once
#include "kit.hpp"

namespace cex::guide {

enum class Mark : uint8_t { heart, thumbs_up, bang, question };
struct Person {
    std::string_view name;
    Tint             tint;
};
inline constexpr int kYou = -1, kNotice = -2;  // Who writes a line, if it is no person of the script.

// Keys have the letter on them as their name. These have none.
namespace keys {
inline constexpr uint8_t shift = 1, caps = 2, fn = 3, control = 4, option = 5, command = 6, right_shift = 7, erase = 8, tab = 9, right_command = 10, right_option = 11, enter = 13, up = 14, down = 15,
                         left = 16, right = 17, space = 32;
}

struct Step {
    enum class Kind : uint8_t { says, start, types, erase, wait, send, slip, read, dots, elbow, mark, ends } kind;
    std::string_view text = {};
    float            from = 0, to = 0;  // Seconds, or the panic of the hands from 0 to 1.
    int              n = 0;             // A person, a number of letters, or a `Mark`.
};
struct Script {
    std::string_view        title, group, lead, banner, locked;  // `locked` replaces the message field at the end.
    bool                    faces = false;                       // The faces of the people are the icon of the chat.
    std::span<const Person> people;
    std::span<const Step>   steps;
};
const Script & launch_script();        // Each first run opens with it.
const Script & waiting_script(int n);  // For the time of the download.
inline constexpr int kWaitingScripts = 3;

class Scene {
  public:
    struct Line {
        float       at;
        int         who;
        std::string text;
        float       read = kNever;
    };
    struct Reaction {
        float  at;
        size_t line;
        Mark   mark;
    };
    struct Dots {
        float from, to;
    };

    // The first new message comes 0.35 s after 0. The messages before it start `opening` seconds earlier.
    Scene(const Script & script, float opening);

    const Script *        script;
    std::vector<Line>     lines;
    std::vector<Reaction> reactions;
    std::vector<Dots>     dots;  // When the first person of the script writes.
    float                 end = 0;

    [[nodiscard]] float       lead_in() const { return 0.3f - lines.front().at; }  // The scene starts this long before 0.
    [[nodiscard]] float       ended_at() const { return lines.back().at; }
    [[nodiscard]] size_t      shown(float t) const;  // The number of lines.
    [[nodiscard]] bool        typing(float t) const { return t >= 0 && focus(t).on == On::field; }
    [[nodiscard]] std::string draft(float t) const;
    // True if the scene can stop between `a` and `b`: a reply is out, and nobody answered yet.
    [[nodiscard]] bool        pauses_between(float a, float b) const;

    [[nodiscard]] float flash(float t) const;  // The red light of the return key after a slip.
    [[nodiscard]] bool  caps_lock(float t) const { return caps_at_ <= t; }
    [[nodiscard]] float knock(float t) const;  // How far a message throws the card.
    [[nodiscard]] Point shudder(float t) const;  // How far the keyboard shakes.
    [[nodiscard]] float depth(float t, uint8_t key) const;  // 1 while the key is down.

    // How strong a part of the picture is. It moves with the attention of the scene.
    [[nodiscard]] float light(float t, size_t line) const;
    [[nodiscard]] float field_light(float t) const;
    [[nodiscard]] float keys_light(float t) const;
    static constexpr float kKeysFrozen = 0.28f;

  private:
    enum class On : uint8_t { nothing, line, dots, field };
    struct Look {
        float  at;
        On     on;
        size_t line = 0;
    };
    struct Stroke {
        float       at;
        uint8_t     key;
        bool        shift;
        float       hold;
        std::string draft;
    };
    struct Hit {
        float at, force;
    };

    void               play(const Step & step, float & at);
    void               press(float at, float gap, uint8_t key, bool shift = false);
    void               write(float at, int who, std::string text);
    [[nodiscard]] Look focus(float t) const;
    [[nodiscard]] bool frozen(float t) const;
    static float       ringing(const std::vector<Hit> & hits, float t, float hertz);
    // The value of `goal` at `t`, with a spring after each of its changes.
    float eased(auto && goal, float t, float response) const;

    std::vector<Stroke> strokes_;
    std::vector<Look>   looks_{ { 0, On::nothing } };
    std::vector<Hit>    knocks_, shudders_;
    std::vector<float>  cuts_{ 0 };  // The moments when the attention moves.
    std::string         typed_;      // These four change while the script plays.
    float               panic_ = 0;
    int                 count_ = 0;
    bool                live_ = false;
    size_t              slip_line_ = 0;
    float               slip_at_ = kNever, caps_at_ = kNever;
};

}  // namespace cex::guide
