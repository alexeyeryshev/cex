#include "scene.hpp"

#include "../base/text.hpp"

#include <ranges>

namespace cex::guide {
namespace {

using enum Step::Kind;
constexpr float kRead = -1;     // The scene waits until the user read the line.
constexpr float kFreeze = 1.5f;
constexpr Step  say(int who, std::string_view text, float hold = 0) { return { says, text, hold, 0, who }; }
constexpr Step  type_in(std::string_view text, float from, float to) { return { types, text, from, to }; }
constexpr Step  pause(float seconds) { return { wait, {}, seconds }; }
constexpr Step  writes(float seconds) { return { dots, {}, seconds }; }
constexpr Step  react(Mark mark_, float after) { return { mark, {}, after, 0, static_cast<int>(mark_) }; }

constexpr Person kLaunchPeople[]{ { "Jay", Tint::cobalt }, { "Priya", Tint::lilac }, { "Marcus", Tint::amber }, { "Dana", Tint::mint } };
constexpr Step   kLaunch[]{
    say(0, "The investors are in the room."),
    say(0, "Are we ready to ship?"),
    { start },
    say(0, "they're asking right now", 0.9f),
    type_in("Yse, we're deady", 0, 0.75f),
    pause(0.4f), { erase, {}, 0, 0, 1 }, pause(0.23f), { slip }, pause(kFreeze), { read }, pause(0.8f), writes(0.9f),
    say(0, "what??", kRead),
    type_in("oh god *reayd", 0.8f, 1), { send }, writes(0.8f),
    say(0, "ready or dead?", kRead),
    type_in("yes", 1, 1), { send }, pause(0.6f), writes(1),
    say(0, "they can see my screen", 1.25f), writes(1.25f),
    say(0, "Clear your desk.", 1),
    type_in("wait no i mea", 1, 1), pause(0.12f),
    { ends, "Jay removed you from “Launch Room”" },
};

constexpr Person kDatePeople[]{ { "Sam", Tint::coral } };
constexpr Step   kDate[]{
    say(0, "I'm here! got us a table by the window"),
    { start },
    say(0, "where are you?", 0.35f),
    type_in("runnign late, so srry", 0.3f, 0.45f), { send }, react(Mark::thumbs_up, 0.45f), pause(0.3f),
    say(0, "no worries! how long?", 0.3f),
    type_in("5 mins, love you", 0.45f, 0.55f), { send }, pause(kFreeze), { read }, pause(0.6f),
    say(0, "love you??", 0.3f),
    type_in("sorry that was for my mom", 0.75f, 0.9f), { send }, react(Mark::question, 0.4f), pause(0.3f),
    say(0, "you say love you to your mom mid text?", 0.5f),
    type_in("she worries", 0.9f, 0.9f),
    { ends, "Sam blocked you" },
};

constexpr Person kJobPeople[]{ { "Morgan", Tint::mint } };
constexpr Step   kJob[]{
    say(0, "Great news. The team loved you."),
    { start },
    say(0, "Can you start Monday?", 0.35f),
    type_in("Yes!! Absolutley", 0.35f, 0.5f), { send }, react(Mark::heart, 0.45f), pause(0.3f),
    say(0, "Wonderful. The team is thrilled.", 0.35f),
    type_in("me tooo, cant wiat", 0.4f, 0.5f), { send }, react(Mark::thumbs_up, 0.4f), pause(0.3f),
    say(0, "Last thing: does 90k work for you?", 0.4f),
    type_in("Yes, 9", 0.55f, 0.65f), { slip }, pause(kFreeze), { read }, pause(0.5f),
    say(0, "9?", 0.25f),
    say(0, "Love the humility. 9 it is.", 0.5f), react(Mark::bang, 0.35f),
    type_in("NO WAIT", 0.95f, 0.95f),
    { ends, "Morgan sent your offer: $9 a year" },
};

constexpr Person kFamilyPeople[]{ { "Mom", Tint::coral }, { "Dad", Tint::blue }, { "Grandma", Tint::lilac } };
constexpr Step   kFamily[]{
    say(0, "Who's bringing what on Sunday?"),
    { start },
    say(0, "you're still doing the pie?", 0.35f),
    type_in("yes!! pecan", 0.25f, 0.4f), { send }, react(Mark::heart, 0.4f), pause(0.3f),
    say(1, "and the folding chairs?", 0.35f), { elbow },
    type_in("ILL BRING EVERYTHING", 0.55f, 0.7f), { send }, pause(0.2f),
    say(2, "WHY ARE WE YELLING", 0.3f),
    say(1, "nobody's yelling mom", 0.3f),
    say(0, "honey, your caps lock", 0.4f),
    type_in("WHAT", 0.8f, 0.8f), { send }, pause(0.3f),
    say(2, "DON'T TAKE THAT TONE WITH ME", 0.4f),
    type_in("SORRY GRANDMA", 0.9f, 0.9f), { send }, react(Mark::bang, 0.3f), pause(0.6f),
    say(2, "THAT'S IT", 0.8f),
    { ends, "Grandma removed you from “Family”" },
};

constexpr std::string_view kRemoved = "You are no longer in this conversation.";
constexpr Script           kLaunchScript{ .title = "Launch Room", .group = "Jay, you, and 3 investors", .lead = "Investors are waiting. One quick reply by hand.",
                                          .banner = "Jay is presenting", .locked = kRemoved, .faces = true, .people = kLaunchPeople, .steps = kLaunch };
constexpr Script           kWaiting[kWaitingScripts]{
    { .title = "Sam", .lead = "Your first date is waiting. One quick reply by hand.", .locked = "You can't message Sam.", .people = kDatePeople, .steps = kDate },
    { .title = "Morgan Lee", .lead = "Your dream job is calling. One quick reply by hand.", .locked = "There's no one left to read this.", .people = kJobPeople, .steps = kJob },
    { .title = "Family", .group = "Mom, Dad, Grandma, and you", .lead = "The family wants an answer. One quick reply by hand.", .locked = kRemoved, .people = kFamilyPeople, .steps = kFamily },
};

// Letters that the hands look for.
bool hard(char c) { return std::string_view("qzxjkypQZXJKYP',*").contains(c); }

float key_noise(int n, double salt) {
    const double v = std::sin(n * 12.9898 + salt * 78.233) * 43758.545;
    return static_cast<float>(std::abs(v - std::trunc(v)));
}
float wobble(int n) { return 0.78f + 0.44f * key_noise(n, 0); }

}  // namespace

const Script & launch_script() { return kLaunchScript; }
const Script & waiting_script(int n) { return kWaiting[n % kWaitingScripts]; }

Scene::Scene(const Script & s, float opening) : script(&s) {
    const auto before = std::ranges::find(s.steps, start, &Step::kind) - s.steps.begin();
    float      at     = -(opening + 0.1f + 0.4f * static_cast<float>(before));
    for (const Step & step : s.steps) {
        if (step.kind == start) {
            live_ = true;
            dots.push_back({ 0.5f - opening, at = 0.35f });
        } else {
            play(step, at);
        }
    }
    end = at;
    for (const Look & l : looks_) cuts_.push_back(l.at);
    for (const Line & l : lines) cuts_.insert(cuts_.end(), { l.at, l.at + 0.8f });
    if (slip_at_ < kNever) cuts_.push_back(slip_at_ + 0.28f);
    std::ranges::sort(cuts_);
    cuts_.erase(std::ranges::unique(cuts_, [](float a, float b) { return b - a < 0.0005f; }).begin(), cuts_.end());
}

void Scene::press(float at, float gap, uint8_t key, bool shift) { strokes_.push_back({ at, key, shift, std::min(0.072f, std::max(gap, 0.05f) * 0.8f), typed_ }); }
void Scene::write(float at, int who, std::string text) {
    lines.push_back({ at, who, std::move(text) });
    if (live_) looks_.push_back({ at, On::line, lines.size() - 1 });
}

void Scene::play(const Step & s, float & at) {
    switch (s.kind) {
        case start: break;
        case says:
            if (!live_) at += 0.4f;
            write(at, s.n, std::string(s.text));
            if (live_) at += s.from >= 0 ? s.from : 0.75f + 0.2f * static_cast<float>(count_words(s.text));
            break;
        case types:
            looks_.push_back({ at, On::field });
            at += 0.3f - 0.18f * s.from;
            for (size_t i = 0; i < s.text.size(); ++i) {
                const char c = s.text[i];
                panic_       = std::lerp(s.from, s.to, static_cast<float>(i) / static_cast<float>(std::max<size_t>(s.text.size(), 2) - 1));
                const float calm = 1 - panic_, pace = std::lerp(0.25f, 0.068f, panic_), burst = key_noise(++count_, 1);
                const bool  capital = c >= 'A' && c <= 'Z', shifted = c == '*' || c == '!' || c == '?' || (capital && caps_at_ == kNever);
                float       gap     = pace * wobble(count_);
                if (burst < 0.3f) gap *= 0.55f;
                if (burst > 0.82f) gap += 0.2f * calm;
                if (hard(c)) gap += 0.14f * calm;
                gap += c == ' ' ? 0.05f * calm : shifted ? 0.035f : 0;
                if (i == 0) gap = 0;
                at += gap;
                typed_ += c;
                const char on_key = c == '*' ? '8' : c == '!' ? '1' : c == '?' ? '/' : c >= 'a' && c <= 'z' ? static_cast<char>(c - 32) : c;
                press(at, std::max(gap, pace), static_cast<uint8_t>(on_key), shifted);
            }
            break;
        case erase:
            for (int i = 0; i < s.n; ++i) {
                if (!typed_.empty()) typed_.pop_back();
                const float gap = std::lerp(0.12f, 0.055f, panic_) * wobble(++count_);
                press(at += gap, gap, keys::erase);
                if (panic_ >= 0.6f) shudders_.push_back({ at, 1.2f });
            }
            break;
        case wait: at += s.from; break;
        case send:
        case slip: {
            const float gap  = s.kind == slip ? 0.11f : 0.16f;
            std::string text = std::exchange(typed_, {});
            press(at += gap, gap, keys::enter);
            write(at, kYou, std::move(text));
            knocks_.push_back({ at, s.kind == slip ? 6.f : 3.5f });
            if (s.kind == slip) slip_line_ = lines.size() - 1, slip_at_ = at, shudders_.push_back({ at, 3 });
            at += 0.35f;
            break;
        }
        case read: {
            const auto mine = std::ranges::find_last(lines, kYou, &Line::who).begin();
            mine->read      = at;
            looks_.push_back({ at, On::line, static_cast<size_t>(mine - lines.begin()) });
            break;
        }
        case Step::Kind::dots:
            looks_.push_back({ at, On::dots });
            dots.push_back({ at, at + s.from });
            at += s.from;
            break;
        case elbow:
            caps_at_ = at, ++count_;
            for (const uint8_t key : { keys::caps, keys::tab, static_cast<uint8_t>('A'), keys::shift }) press(at, 0.2f, key);
            shudders_.push_back({ at, 4 });
            break;
        case mark: reactions.push_back({ at + s.from, lines.size() - 1, static_cast<Mark>(s.n) }); break;
        case ends:
            write(at, kNotice, std::string(s.text));
            knocks_.push_back({ at, 4 });
            at += 2;
            break;
    }
}

size_t Scene::shown(float t) const { return static_cast<size_t>(std::ranges::upper_bound(lines, t, {}, &Line::at) - lines.begin()); }
Scene::Look Scene::focus(float t) const {
    const auto next = std::ranges::upper_bound(looks_, t, {}, &Look::at);
    return next == looks_.begin() ? looks_.front() : next[-1];
}
std::string Scene::draft(float t) const {
    const auto next = std::ranges::upper_bound(strokes_, t, {}, &Stroke::at);
    return next == strokes_.begin() || ended_at() <= t ? std::string() : next[-1].draft;
}

bool Scene::pauses_between(float a, float b) const {
    if (a < end && b >= end) return true;
    return std::ranges::any_of(lines, [&](const Line & sent) {
        if (sent.who != kYou || sent.at < 0) return false;
        float next = kNever;
        for (const Line & l : lines)
            if (l.at > sent.at) next = std::min(next, l.at);
        for (const Dots & d : dots)
            if (d.from > sent.at) next = std::min(next, d.from);
        const float stop = std::max(next - 0.05f, sent.at);
        return next < kNever && a < stop && b >= stop;
    });
}

bool Scene::frozen(float t) const {
    const Look now = focus(t);
    return ended_at() <= t || (slip_at_ < kNever && now.on == On::line && now.line == slip_line_);
}
float Scene::flash(float t) const {
    const float u = (t - slip_at_) / 0.28f;
    return u >= 0 && u < 1 ? 1 - u * u : 0;
}
float Scene::ringing(const std::vector<Hit> & hits, float t, float hertz) {
    float sum = 0;
    for (const Hit & h : hits)
        if (const float u = t - h.at; u >= 0 && u < 0.5f) sum += h.force * std::exp(-9 * u) * std::sin(u * kTurn * hertz);
    return sum;
}
float Scene::knock(float t) const { return ringing(knocks_, t, 8.5f); }
Point Scene::shudder(float t) const { return { ringing(shudders_, t, 11), 0.4f * ringing(shudders_, t + 0.013f, 7) }; }

float Scene::depth(float t, uint8_t key) const {
    float deepest = 0;
    for (const Stroke & s : strokes_) {
        const bool own = s.key == key;
        if (!own && !(s.shift && key == keys::shift)) continue;
        // Shift goes down before the letter and comes up after it.
        const float down = own ? s.at : s.at - 0.052f, up = s.at + s.hold + (own ? 0 : 0.0312f);
        deepest = std::max(deepest, std::min(ramp(t, down - 0.022f, down), 1 - ramp(t, up, up + 0.11f)));
    }
    return deepest;
}

float Scene::eased(auto && goal, float t, float response) const {
    float v = goal(t);
    for (const float at : cuts_)
        if (at <= t && t - at <= 2.5f * response) v -= (goal(at + 0.0002f) - goal(at - 0.0002f)) * (1 - spring(t - at, response));
    return v;
}
float Scene::light(float t, size_t line) const {
    return eased([&](float at) {
        const Look look = at < 0 ? Look{ 0, On::nothing } : focus(at);
        if (look.on == On::nothing || (look.on == On::line && look.line == line)) return 1.f;
        const size_t n = shown(at);
        const bool   over = ended_at() <= at;
        if (over && line + 2 == n) return 0.82f;
        if (over && line + 3 == n) return 0.55f;
        if (frozen(at)) return 0.28f;
        if (look.on == On::field) {
            if (at - lines[line].at < 0.8f) return 1.f;
            // The line that the user answers.
            const auto asked = std::ranges::find_last_if(lines.begin(), lines.begin() + static_cast<ptrdiff_t>(n), [](const Line & l) { return l.who >= 0; });
            if (asked.begin() - lines.begin() == static_cast<ptrdiff_t>(line)) return 0.9f;
        }
        return n <= line + 5 ? 0.8f : 0.65f;
    }, t, 0.32f);
}
float Scene::field_light(float t) const {
    return eased([&](float at) { return ended_at() <= at || typing(at) ? 1.f : 0.6f; }, t, 0.32f);
}
float Scene::keys_light(float t) const {
    return eased([&](float at) {
        constexpr float kIdle = 0.52f;
        if (at < 0) return kIdle;
        if (typing(at) || flash(at) > 0) return 0.92f;
        return frozen(at) ? kKeysFrozen : kIdle;
    }, t, 0.36f);
}

}  // namespace cex::guide
