#include "check.hpp"

#include "../../src/base/text.hpp"
#include "../../src/listen/worker.hpp"

#include <algorithm>

namespace cex {
using namespace listen;
namespace {

std::string plan_of(const Lexicon & lexicon, Mode mode, std::string_view text, bool continuation = false) {
    std::vector<std::string> names;
    for (const Intent & i : lexicon.plan(mode, text, continuation)) names.push_back(lexicon.name_of(i));
    return join(names, " ");
}
std::string plan_of(Mode mode, std::string_view text, bool continuation = false) { return plan_of({}, mode, text, continuation); }

constexpr float kVoice[] = { 0, 0.04f, -0.11f, 0.04f, 0, -0.08f, 0.12f, 0 }, kSilence[8] = {};

}  // namespace

TEST("a phrase is a command only as a whole and on its surface") {
    const struct {
        Mode             mode;
        std::string_view text;
        Intent           want;
    } cases[] = {
        { Mode::standby, "Up.", {} },
        { Mode::standby, "Game mode.", Mode::board },
        { Mode::board, "UP!", Action::up },
        { Mode::board, "Up to you.", {} },
        { Mode::board, "Don't go left.", {} },
        { Mode::opencode, "Next session", Action::next },
        { Mode::opencode, "Next session works for me.", {} },
        { Mode::opencode, "Start a draft.", Mode::dictation },
        { Mode::opencode, "Scroll down", Action::scroll_down },
        { Mode::board, "Scroll down", {} },
        { Mode::dictation, "Next.", Action::dictate },
        { Mode::dictation, "Up to you.", Action::dictate },
        { Mode::dictation, "I said all right, submit", Action::dictate },
        { Mode::dictation, "All right, submit.", Action::submit },
        { Mode::opencode, "All right, submit.", {} },
        { Mode::opencode, "Check on it later.", Action::ask },
        { Mode::board, "Ask Cex to leave", Action::ask },
        { Mode::dictation, "Check on it later.", Action::dictate },
        { Mode::dictation, "Stop listening.", Mode::standby },
        { Mode::dictation, "Cex stop!", Mode::standby },
        { Mode::captions, "Game mode.", {} },
        { Mode::captions, "Right.", {} },
        { Mode::captions, "All right, submit.", {} },
    };
    for (const auto & c : cases) CHECK(intent_of(c.mode, c.text) == c.want);
}

TEST("one sentence can hold several moves") {
    const struct {
        Mode             mode;
        std::string_view text, want;
        bool             continuation = false;
    } cases[] = {
        { Mode::board, "Right twice, down, then left.", "right right down left" },
        { Mode::board, "Write twice", "right right" },
        { Mode::board, "right right!", "right right" },
        { Mode::board, "move right 2 times", "right right" },
        { Mode::board, "two rights", "right right" },
        { Mode::board, "2 rights", "right right" },
        { Mode::board, "to rights", "right right" },
        { Mode::board, "Double right", "right right" },
        { Mode::board, "Right", "right" },
        { Mode::board, "Go up and then move to the right, left down", "up right left down" },
        { Mode::board, "Then left.", "" },
        { Mode::board, "Then left.", "left", true },
        { Mode::board, "Show me the session list, next, then start a draft", "opencode next dictation" },
        { Mode::opencode, "Next twice and previous", "next next previous" },
        { Mode::board, "Up and next", "" },
        { Mode::opencode, "Next and left", "" },
        { Mode::opencode, "Next and start a draft and submit", "" },
        { Mode::dictation, "Up then down", "dictate", true },
        { Mode::dictation, "Next and submit", "dictate", true },
        { Mode::captions, "Right twice, then up.", "", true },
        { Mode::captions, "Start a draft.", "" },
        { Mode::board, "I go right and then up.", "right up" },
        { Mode::board, "Wait, go left twice.", "left left" },
        { Mode::board, "I go to the store.", "" },
        { Mode::board, "Oh sorry, right now.", "" },
        { Mode::board, "Okay, don't go left.", "" },
        { Mode::board, "Wait.", "" },
        { Mode::board, "Please.", "" },
    };
    for (const auto & c : cases) CHECK_EQ(plan_of(c.mode, c.text, c.continuation), c.want);
    for (const std::string_view text : { "Right now", "Up to you.", "Left to right", "Up then", "Left, no, wait", "Write it down", "Down the street.", "Left right now",
                                         "Go right twice for me", "Two rights twice", "Right 0 times", "Right 17 times", "Up 7 times, down 6 times", "Go", "Triple",
                                         "Down then go", "and", "not right", "Up, then ask Hex to leave" })
        CHECK_EQ(plan_of(Mode::board, text, true), "");
}

TEST("a lexicon adds moves but no other commands") {
    const auto v = Lexicon::parse(R"({"motions":[{"id":"game.hop","say":["jump","hop"]},{"id":"game.dance","say":["turn left"]}],"hints":["Rune"]})");
    CHECK(v.has_value());
    CHECK_EQ(plan_of(*v, Mode::board, "Right twice, jump, turn left, then up."), "right right game.hop game.dance up");
    CHECK_EQ(plan_of(*v, Mode::board, "Hop twice"), "game.hop game.hop");
    CHECK_EQ(plan_of(*v, Mode::board, "Okay, uh, can you do a jump and then turn left?"), "game.hop game.dance");
    CHECK_EQ(plan_of(*v, Mode::board, "Please go right two spaces and do a jump."), "right right game.hop");
    CHECK_EQ(plan_of(*v, Mode::board, "Jump to conclusions"), "");
    CHECK_EQ(plan_of(*v, Mode::board, "Jump then submit"), "");
    CHECK_EQ(plan_of(*v, Mode::board, "Rune"), "");
    CHECK_EQ(plan_of(*v, Mode::dictation, "Jump twice"), "dictate");
    CHECK_EQ(plan_of(*v, Mode::opencode, "Jump twice"), "");
    CHECK_EQ(plan_of(Mode::board, "Jump twice"), "");
    const auto german = Lexicon::parse(R"({"motions":[{"id":"game.open","say":["öffne"]}]})");
    CHECK(german && plan_of(*german, Mode::board, "Öffne.") == "game.open" && plan_of(*german, Mode::board, "ÖFFNE, up") == "game.open up");
    CHECK(Lexicon::parse("{}").has_value());
    for (const std::string_view bad : { "", "[]", R"({"motions":[],"motions":[]})", R"({"motions":5})", R"({"hints":[7]})", R"({"hints":["x"]})",
                                        R"({"hints":["a\tb"]})", R"({"motions":[{"id":"submit","say":["jump"]}]})",
                                        R"({"motions":[{"id":"game.","say":["jump"]}]})", R"({"motions":[{"id":"game.Hop","say":["jump"]}]})", R"({"motions":[{"id":"game.hop","say":[]}]})",
                                        R"({"motions":[{"id":"game.hop","say":["Jump"]}]})", R"({"motions":[{"id":"game.open","say":["Öffne"]}]})", R"({"motions":[{"id":"game.hop","say":["up"]}]})",
                                        R"({"motions":[{"id":"game.hop","say":["jump"]},{"id":"game.hop","say":["hop"]}]})",
                                        R"({"motions":[{"id":"game.hop","say":["jump"]},{"id":"game.dance","say":["jump"]}]})" })
        CHECK(!Lexicon::parse(bad));
}

TEST("the gate keeps a pause in a sentence and refuses a sentence that is too long") {
    using enum Gate::Edge;
    Gate       g;
    const auto push = [&](std::span<const float> samples, int times, Mode mode = Mode::board) {
        for (int i = 0; i < times; ++i)
            if (const auto edge = g.push(samples, mode); edge != none) return std::pair(edge, i);
        return std::pair(none, times);
    };
    CHECK(push(kSilence, 1).first == none);
    CHECK(push(kVoice, 1).first == start);
    CHECK(push(kVoice, 399).first == none);
    CHECK(push(kSilence, 320).first == none);  // The gap in "left ... right".
    CHECK(push(kVoice, 550).first == none);
    CHECK(push(kSilence, 1'000) == std::pair(decode, 359));
    CHECK_EQ(g.take.size(), kLeadIn + 8 * (400 + 320 + 550 + 360));
    CHECK(push(kVoice, 1).first == start);
    CHECK(push(kVoice, 24'999).first == none);
    CHECK(push(kSilence, 1'000) == std::pair(discard, 359));
    CHECK(g.take.size() <= kLongest);
    CHECK(push(kVoice, 1, Mode::captions).first == start);
    CHECK(push(kVoice, 79, Mode::captions).first == none);
    CHECK(push(kSilence, 1'000, Mode::captions) == std::pair(decode, 359));
    CHECK(push(kVoice, 1, Mode::dictation).first == start);
    CHECK(push(kVoice, 100, Mode::dictation).first == none);
    CHECK(push(kSilence, 1'000, Mode::dictation) == std::pair(decode, 799));
}

TEST("captions follow the speed of the decoder and join with clean spaces") {
    CHECK_EQ(caption_interval(0), 4'000u);
    CHECK_EQ(caption_interval(100'000), 4'000u);
    CHECK_EQ(caption_interval(150'000), 4'800u);
    CHECK_EQ(caption_interval(400'000), 7'680u);
    CHECK_EQ(join_caption("", ""), "");
    CHECK_EQ(join_caption("", "  hello "), "hello");
    CHECK_EQ(join_caption("hello", ""), "hello");
    CHECK_EQ(join_caption("hello world", " again"), "hello world again");
    CHECK_EQ(join_caption("hello", ", world"), "hello, world");
}

namespace {

// Speaks to a worker whose recognizer always hears `says`.
struct Talk {
    std::string              says;
    std::vector<std::string> lines, hints;
    std::vector<size_t>      decodes;  // The lengths of the audio.
    Worker                   worker;

    explicit Talk(std::optional<Mode> mode)
        : worker(mode, [this](std::span<const float> pcm, const std::vector<std::string> & h) -> Result<std::string> { return decodes.push_back(pcm.size()), hints = h, says; },
                 [this](std::string_view line) { lines.emplace_back(line.substr(0, line.rfind(",\"asr_us\""))); }) {}
    bool send(std::string_view bytes) { return worker.feed({ reinterpret_cast<const uint8_t *>(bytes.data()), bytes.size() }).has_value(); }
    // Sends packets of 10 ms. `tag` 0 means a fixed mode.
    bool speak(char tag, bool voice, int ms) {
        std::string packet;
        if (tag) packet += tag;
        for (size_t i = 0; i < kFrame; ++i) {
            const auto v = static_cast<int16_t>(voice ? kVoice[i % 8] * 32'768 : 0);
            packet += static_cast<char>(v & 255), packet += static_cast<char>(v >> 8);
        }
        for (int t = 0; t < ms; t += 10)
            if (!send(packet)) return false;
        return true;
    }
};

}  // namespace

TEST("the worker writes one record for each start, preview, and phrase") {
    Talk t(Mode::board);
    CHECK_EQ(t.lines[0], R"({"seq":0,"sample":0,"mode":"board","action":"ready","text":"","steps":[])");
    t.says = "Right twice, then up.";
    CHECK(t.speak(0, true, 300) && t.speak(0, false, 400));
    t.says = "Show me the session list.";
    CHECK(t.speak(0, true, 300) && t.speak(0, false, 400));
    CHECK_EQ(join(t.lines, "\n"), R"({"seq":0,"sample":0,"mode":"board","action":"ready","text":"","steps":[]
{"seq":1,"sample":160,"mode":"board","action":"start","text":"","steps":[]
{"seq":1,"sample":6720,"mode":"board","action":"sequence","text":"Right twice, then up.","steps":["right","right","up"]
{"seq":2,"sample":11360,"mode":"board","action":"start","text":"","steps":[]
{"seq":2,"sample":18880,"mode":"opencode","action":"mode","text":"Show me the session list.","steps":[])");
    CHECK(t.worker.complete());
    CHECK_EQ(t.decodes.size(), 2u);  // The decode in the silence is also the last one.
    CHECK_EQ(t.decodes[0], 24'000u + 6'400);
}

TEST("the focus mode takes the surface and the lexicon from the audio") {
    Talk t(std::nullopt);
    CHECK(t.send("@{\"motions\":[{\"id\":\"game.hop\",\"say\":[\"jump\"]}],\"hints\":[\"Rune\"]}\n"));
    t.says = "Jump";
    CHECK(t.speak('b', true, 300) && t.speak('b', false, 400));
    CHECK_EQ(t.hints, std::vector<std::string>{ "Rune" });
    CHECK_EQ(t.lines[2], R"({"seq":1,"sample":5760,"mode":"board","action":"preview","text":"Jump","steps":["game.hop"])");
    CHECK_EQ(t.lines[3], R"({"seq":1,"sample":6880,"mode":"board","action":"sequence","text":"Jump","steps":["game.hop"])");
    // Another surface in the middle of a phrase cancels it.
    CHECK(t.speak('b', true, 200) && t.speak('s', true, 100) && t.speak('s', false, 400));
    CHECK(t.lines.back().contains(R"("mode":"board","action":"ignore","text":"")"));
    CHECK(t.worker.complete());
    CHECK(t.send("b") && !t.worker.complete());
    CHECK(t.send(std::string(2 * kFrame, '\0')) && !t.send("x"));
    Talk bad(std::nullopt);
    CHECK(!bad.send("@{\"motions\":[{\"id\":\"submit\",\"say\":[\"jump\"]}]}\n"));
    Talk endless(std::nullopt);
    CHECK(!endless.send("@" + std::string(9'000, ' ')));
}

TEST("captions show text during the speech and never lose the start of a long one") {
    Talk t(std::nullopt);
    t.says = "one";
    CHECK(t.speak('v', true, 13'000));
    CHECK(t.lines[2].contains(R"("mode":"captions","action":"suggest","text":"one")"));
    CHECK(t.lines.back().contains(R"("text":"one one")"));
    CHECK(t.speak('v', false, 200));
    CHECK(t.lines.back().contains(R"("action":"final","text":"one one")"));
    CHECK(std::ranges::all_of(t.decodes, [](size_t n) { return n <= kLongest + 6'400; }));
}

TEST("a short word without a text gets a second slower try") {
    Talk t(Mode::board);
    CHECK(t.speak(0, true, 100) && t.speak(0, false, 600));
    CHECK(t.lines.back().contains(R"("action":"ignore","text":"")"));
    CHECK_EQ(t.decodes.size(), 4u);  // Two tries in the silence, and two at the end.
}

}  // namespace cex
