// The chat card of the guide: faces, bubbles with reactions, notices, and the message field. Each line knows when it came and when it left, so the
// same moment always gives the same picture.
//
//     p.sheet({ 20, 20, kChatWidth, chat_height() }, kChatRadius);
//     draw_chat(p, { 20, 20 }, chat_at(scene, t), t, photo, [&](Rect r, float alpha) { p.fill(r, fade(p.sheet(), alpha)); });
#pragma once
#include "scene.hpp"

namespace cex::guide {

inline constexpr float kChatWidth = 472, kChatRadius = 22;
inline constexpr Point kChatWords{ 26, 307 };  // The first letter in the message field.
inline float chat_height() { return 328 + type::field.line; }

struct ChatLine {
    int         who;  // A person of the script, `kYou`, or `kNotice`.
    std::string text;
    float       at, gone = kNever;
    bool        dots = false;                 // This person writes.
    bool        first = false, last = false;  // The first line of a person shows the name, and the last one the face.
    bool        good  = false;                // Good news, for a notice.
    float       light = 1, read = kNever;
    std::vector<Scene::Reaction> reactions = {};
};
struct Draft {
    std::string text = {};
    bool        caret = false, hint = false, focus = false;
    bool        locked = false;  // Nobody can write. `text` says why.
    float       light = 1;
};
struct Chat {
    const Script *        script;
    std::string_view      title, banner;
    float                 flare = 0;  // The light of a new banner.
    std::vector<ChatLine> lines = {};
    Draft                 draft = {};
};
Chat chat_at(const Scene & scene, float t);

// Draws the content of the card. Old lines fade out at the top of the thread: `surface` paints a part of the empty card over them.
void draw_chat(Pen & p, Point at, const Chat & chat, float now, const ui::Image & photo, const Fn<void(Rect, float alpha)> & surface);
void draw_messages_icon(Pen & p, Point at);  // 32 points wide.
// One line of text in a field that has the size `r`, and its caret.
void draw_field(Pen & p, Rect r, const Draft & draft, std::string_view hint);

}  // namespace cex::guide
