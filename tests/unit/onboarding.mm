#include "check.hpp"
#include "onboarding/onboarding.hpp"
#include "onboarding/guide.hpp"

#include "base/text.hpp"
#include "ui/window.hpp"

#include <ranges>
#include <set>

namespace cex {
using namespace guide;

namespace {

constexpr uint64_t         kModelBytes = 731'357'568;
constexpr std::string_view kPages[]{ "setup", "models", "demo", "microphone", "accessibility", "waiting", "sketch", "practice", "ready" };

// One page at one moment, and what is special about it.
enum class Twist : uint8_t { none, failed, stalled, denied, asked, stale, granted, here, picked, login, tap };
struct Moment {
    Page  page;
    Twist twist = Twist::none;
    float at    = 3;  // Seconds. Each page but the demo is at rest then.
};

// The guide without the app. The test changes the world, and `asked` has what the guide wants from the app.
struct Tour {
    std::string asked;
    Progress    saved;
    Flow        flow{ requests() };
    World &     world = flow.world;
    double      clock = 100;

    Tour(bool model, bool allowed) {
        world.choices       = { { .id = "parakeet", .name = "Parakeet 0.6B", .path = model ? "/m/parakeet.gguf" : "", .bytes = kModelBytes }, { .id = "cohere", .name = "Cohere Transcribe 2.0", .path = "", .bytes = 2 * kModelBytes, .multilingual = true } };
        world.in_use        = world.choices[0].path;
        world.engine        = World::Engine::ready;
        world.microphone    = allowed ? Access::granted : Access::unknown;
        world.accessibility = world.microphone;
    }
    Requests requests() {
        const auto note = [this](std::string_view what) { asked += asked.empty() ? "" : ", ", asked += what; };
        return {
            .download      = [=, this](const std::string & id) { note("download " + id), world.download = Download{ .id = id, .total = kModelBytes }; },
            .stop_download = [=, this] { note("stop"), world.download.reset(); },
            .use_model     = [=, this](const std::string & path) { note("use " + path), world.in_use = path; },
            .choose_file   = [=] { note("file"); },
            .allow         = [=](Permission p) { note(p == Permission::microphone ? "allow microphone" : "allow accessibility"); },
            .allow_again   = [=] { note("allow again"); },
            .toggle_login  = [=, this] { note("login"), world.starts_at_login = !world.starts_at_login; },
            .use_tap       = [=, this] { note("tap"), world.shortcut.press = Press::tap; },
            .save          = [this](const Progress & p) { saved = p; },
            .leave         = [=](bool settings) { note(settings ? "settings" : "leave"); },
        };
    }
    std::string        take() { return std::exchange(asked, {}); }
    [[nodiscard]] bool on(Page page) const { return flow.page() == page; }
    void               grant(Access a = Access::granted) { world.microphone = world.accessibility = a; }
    void               fail_download() { world.download = Download{ .id = "parakeet", .phase = Download::Phase::failed, .error = "Couldn't reach huggingface.co" }; }
    void               land() { world.download.reset(), world.choices[0].path = world.in_use = "/m/parakeet.gguf"; }  // The model is here now.
    // Runs the guide for some time, or until it opens another page.
    void wait(double seconds) {
        const Page page = flow.page();
        for (const double end = clock + seconds; clock < end && on(page);) flow.step(clock += 1 / 60.);
    }
    void say(std::string_view text) {
        flow.practice->observe(Hearing::started, "", flow.now());
        flow.practice->observe(Hearing::heard, text, flow.now());
    }
};

// The guide on a stage, at one moment.
struct Visit : Tour {
    Guide     guide{ flow };
    Page      page;
    ui::Stage stage;

    explicit Visit(const Moment & m, float size = 1, bool dark = true, bool still = false, float pixels = 1, Skin skin = Skin::standard)
        : Tour(m.page >= Page::practice, m.page >= Page::waiting || m.twist == Twist::failed), page(m.page),
          stage([this](ui::Ui & u) { guide.view(u); }, { size * kPageSize.w, size * kPageSize.h }, ui::make_theme(dark, skin), pixels) {
        flow.still = still;
        if (page == Page::models) {
            world.choices[1].path = "/m/cohere.gguf";
            world.choices.push_back({ .name = "Qwen3 ASR 1.7B", .path = "/m/qwen.gguf", .bytes = kModelBytes });
        }
        if (page == Page::accessibility) world.microphone = Access::granted;
        if (m.twist == Twist::denied) world.microphone = Access::denied;
        if (m.page < Page::practice && (m.page != Page::models || m.twist == Twist::picked)) world.download = Download{ .id = "parakeet", .done = 227'000'000, .total = kModelBytes };
        if (m.twist == Twist::failed) fail_download();
        flow.open(page == Page::models ? Page::setup : page == Page::sketch ? Page::waiting : page, page != Page::models);
        CHECK(on(page) || page == Page::sketch);

        if (page == Page::sketch) flow.watch_another();
        if (m.twist == Twist::asked || m.twist == Twist::stale) flow.allow(Permission::accessibility);
        if (m.twist == Twist::stalled) go(31);
        if (m.twist == Twist::stale) go(7);
        if (m.twist == Twist::picked) flow.pick(world.choices[0]);
        if (m.twist == Twist::here) land();
        if (m.twist == Twist::granted) go(2), grant();
        if (m.twist == Twist::login) go(2), flow.toggle_login();
        for (int i = 0; i < 2 && m.twist == Twist::tap; ++i) flow.practice->observe(Hearing::started, "", 0), flow.practice->observe(Hearing::discarded, "", 0);
        go(m.at);
        asked.clear();
    }
    // Runs the guide without a picture, and then shows one frame.
    void go(double seconds) {
        for (const double end = clock + seconds; clock + .04 < end;) flow.step(clock += .05);
        stage.advance(1 / 60.);
    }
    // The lines that the page does not show.
    [[nodiscard]] std::string lacks(std::string_view lines) const {
        std::string out;
        for (const auto line : lines | std::views::split('|'))
            if (!stage.find(std::string_view(line))) out += std::format("\"{}\" ", std::string_view(line));
        return out;
    }
    // Clicks on a text, and tells what happens.
    std::string click(std::string_view label) {
        const ui::AxNode * const node = stage.find(label);
        if (!node) return "no such text";
        stage.click(node->rect.center());
        return outcome();
    }
    std::string press(KeyCode key) {
        stage.key(key);
        return outcome();
    }
    std::string outcome() {
        stage.advance(1 / 60.);
        std::string out = take();
        if (!on(page)) out += std::format("{}to {}", out.empty() ? "" : ", ", kPages[static_cast<size_t>(flow.page())]);
        page = flow.page();
        return out;
    }
    // Plays the practice until a time on the clock of its page. The user answers each message.
    void play(float until, bool goes_on = false) {
        static constexpr std::string_view kAnswers[]{ "Sure, oat or normal? Back in ten.", "Asking anyway.", "Alex Morgan", "Tell the goose I'm coming.", "Sure, five minutes." };
        for (Practice & g = *flow.practice; flow.now() < until; flow.step(clock += .05)) {
            const float         now  = flow.now();
            const Round * const next = g.next();
            if (goes_on && g.scored(now - 2)) g.keep_playing(now);
            if (!g.playing() || !next) continue;
            // These times are between two steps, so the rounding of a number does not matter.
            if (g.holding() && now > g.turned() + .98f) g.observe(Hearing::heard, kAnswers[static_cast<size_t>(next->n) % 5], now);
            else if (!g.holding() && now > next->lit + .48f) g.observe(Hearing::started, "", now);
        }
        stage.advance(1 / 60.);
    }
};

// The largest change of the light in one part of a picture, 0 to 255. A part has 20 × 20 pixels.
int difference(const std::vector<uint32_t> & a, const std::vector<uint32_t> & b) {
    constexpr size_t kPart = 20, kWide = 980, kColumns = kWide / kPart;
    std::array<int, kColumns * 760 / kPart> light{};
    for (size_t i = 0; i < std::min(a.size(), b.size()); ++i) light[i / kWide / kPart * kColumns + i % kWide / kPart] += static_cast<int>(b[i] >> 8 & 255) - static_cast<int>(a[i] >> 8 & 255);
    return a.size() == b.size() ? std::ranges::max(light | std::views::transform([](int sum) { return std::abs(sum); })) / static_cast<int>(kPart * kPart) : 255;
}

// Answers the next message and waits until it is burnt.
void answer(Practice & g, std::string_view text, float & now) {
    g.observe(Hearing::heard, text, now);
    g.tidy(now += 4);
}

}  // namespace

// --- The steps --------------------------------------------------------------------------------------------------

TEST("the guide opens for a new user, and goes on after a restart until it is done") {
    CHECK(opens_at({}, true) == Page::setup);
    CHECK(!opens_at({}, false));  // The user had the app before the guide.
    CHECK(!opens_at({ .step = Page::practice, .done = true, .best = 0 }, true));
    for (const Page p : { Page::setup, Page::demo, Page::microphone, Page::accessibility, Page::waiting, Page::practice, Page::ready }) {
        const auto after = from_json<Progress>(to_json(Progress{ .step = p, .done = false, .best = 12 }));
        CHECK(after && opens_at(*after, false) == p && after->best == 12);
    }
    for (const auto bad : { "", "{", "[]", R"({"step":"nowhere","done":1,"best":"lots"})" }) CHECK(!opens_at(from_json<Progress>(bad).value_or(Progress{}), false));
}

TEST("a first run downloads the model behind the demo, and stops for what is missing") {
    Tour t(false, false);
    t.flow.open(Page::setup, false);
    CHECK(t.on(Page::setup) && !t.flow.had_model());
    t.wait(1.5);
    CHECK_EQ(t.take(), "download parakeet");
    CHECK(t.on(Page::setup));
    t.wait(.5);
    CHECK(t.on(Page::demo));
    t.wait(30);
    CHECK(t.on(Page::demo));
    t.wait(10);
    CHECK(t.on(Page::microphone));

    // The card rests with its check mark, flies away, and the next page comes.
    t.flow.allow(Permission::microphone);
    CHECK_EQ(t.take(), "allow microphone");
    for (const Access a : { Access::granted, Access::denied }) t.world.microphone = a, t.wait(.5);
    CHECK(t.on(Page::microphone) && t.flow.since_grant() < 0);  // The user changed it back, so the card stays.
    t.wait(5);
    t.world.microphone = Access::granted;
    t.wait(1);
    CHECK(t.on(Page::microphone));
    t.wait(.6);
    CHECK(t.on(Page::accessibility));
    t.world.accessibility = Access::granted;
    t.wait(2);
    CHECK(t.on(Page::waiting));
    t.land();
    t.wait(.5);
    CHECK(t.on(Page::waiting));
    t.wait(1);
    CHECK(t.on(Page::practice));

    // Without an answer, "Done" shows the last page. With one, the score comes first.
    t.flow.finish_practice();
    CHECK(t.on(Page::ready));
    t.flow.try_again();
    CHECK(t.on(Page::practice));
    t.say("On my way.");
    t.flow.finish_practice();
    CHECK(t.on(Page::practice) && t.flow.practice->score());
    t.wait(.1);
    CHECK(t.saved.best == 1 && t.saved.step == Page::practice);  // The user can close the window now.
    t.flow.next();
    CHECK(t.on(Page::ready) && t.asked.empty());
    t.flow.next();
    CHECK_EQ(t.take(), "leave");
    CHECK(!t.flow.active() && t.flow.progress.done && !t.flow.progress.step);
}

TEST("a model that is here needs no setup, and a restart skips what is done") {
    Tour t(true, true);
    t.flow.open(Page::setup, false);
    CHECK(t.on(Page::demo) && t.flow.had_model());
    t.wait(1);
    t.flow.next();
    CHECK(t.on(Page::practice) && t.asked.empty());

    const auto opens = [](Page at, bool model, bool allowed) {
        Tour other(model, allowed);
        other.flow.open(at, false);
        return other.flow.page();
    };
    for (const Page p : { Page::microphone, Page::accessibility, Page::waiting, Page::sketch, Page::practice }) {
        CHECK(opens(p, true, true) == Page::practice);
        CHECK(opens(p, false, true) == Page::waiting);
        CHECK(opens(p, true, false) == Page::microphone);
    }
    CHECK(opens(Page::ready, true, false) == Page::ready && opens(Page::demo, false, false) == Page::demo);

    // "Skip" on the demo does not show the practice.
    Tour skips(true, true);
    skips.flow.open(Page::demo, false);
    skips.flow.skip();
    CHECK(skips.on(Page::ready));

    // Somebody takes accessibility away during the practice. The user does not practise again after this page.
    t.world.accessibility = Access::unknown;
    t.flow.next();
    CHECK(t.on(Page::accessibility));
    t.grant();
    t.wait(2);
    CHECK(t.on(Page::ready));
}

TEST("other models on this Mac are a choice at the start") {
    const auto others = [](Tour & t) {
        t.world.choices[1].path = t.world.in_use = "/m/cohere.gguf";
        t.world.choices.push_back({ .name = "Qwen3 ASR 1.7B", .path = "/m/qwen.gguf" });
    };
    Tour t(false, false);
    others(t);
    t.flow.open(Page::setup, false);
    t.wait(5);
    CHECK(t.on(Page::models) && t.flow.chosen().id == "parakeet" && !t.flow.picked() && t.asked.empty());

    // A choice starts at once.
    t.flow.pick(t.world.choices[0]);
    t.wait(1);
    CHECK_EQ(t.take(), "download parakeet");
    t.flow.pick(t.world.choices[2]);
    t.wait(1);
    CHECK_EQ(t.take(), "stop, use /m/qwen.gguf");
    t.flow.next();
    CHECK(t.on(Page::demo) && t.flow.had_model());
    t.flow.back();
    CHECK(t.on(Page::models));

    // The second time, the model in use stays.
    Tour again(false, false);
    others(again);
    again.world.in_use = "/m/qwen.gguf";
    again.flow.open(Page::setup, true);
    again.wait(1);
    CHECK(again.on(Page::demo) && again.flow.chosen().path == "/m/qwen.gguf" && again.asked.empty());
    again.flow.back();
    CHECK(again.on(Page::demo));
}

TEST("a change of the model does not start two downloads") {
    Tour t(false, true);
    t.flow.open(Page::waiting, false);
    t.wait(5);
    CHECK_EQ(t.take(), "download parakeet");
    t.flow.pick(t.world.choices[1]);
    t.flow.pick(t.world.choices[0]);
    t.flow.pick(t.world.choices[1]);
    t.wait(5);
    CHECK_EQ(t.take(), "stop, download cohere");
    t.flow.pick(t.world.choices[1]);
    t.wait(5);
    CHECK_EQ(t.take(), "");

    // A download of another part of the app comes first.
    t.world.download = Download{ .id = "cleanup" };
    t.wait(5);
    CHECK_EQ(t.take(), "");
    t.world.download.reset();
    t.wait(5);
    CHECK_EQ(t.take(), "download cohere");
}

TEST("a download that fails or stops says so, and the user can help") {
    Tour t(false, true);
    t.flow.open(Page::waiting, false);
    t.fail_download();
    t.wait(5);
    CHECK(t.flow.model_failed() && t.asked.empty());  // The guide does not try again by itself.
    t.flow.retry();
    CHECK_EQ(t.take(), "download parakeet");

    // A download without new bytes stops after half a minute, and the next byte ends this.
    t.wait(29);
    CHECK(!t.flow.stalled());
    t.wait(2);
    CHECK(t.flow.stalled() && !t.flow.model_failed());
    t.world.download->done = 200;
    t.wait(.1);
    CHECK(!t.flow.stalled());
    for (int i = 0; i < 10; ++i) t.world.download->done += kModelBytes / 100, t.wait(1);
    CHECK(std::abs(t.flow.seconds_left() - 90) < 3);

    // The user chooses a file.
    t.fail_download();
    t.flow.choose_file();
    CHECK_EQ(t.take(), "file");
    t.flow.use_file("/m/my-own.gguf");
    t.wait(.5);
    CHECK(t.take() == "use /m/my-own.gguf" && t.flow.chosen().name == "my-own.gguf" && !t.flow.model_failed());
    t.wait(1);
    CHECK(t.on(Page::practice));

    // A model that does not load brings the page back.
    t.world.engine = World::Engine::failed;
    t.wait(.1);
    CHECK(t.on(Page::waiting) && t.flow.model_failed());
    t.wait(5);
    CHECK_EQ(t.take(), "");
    t.flow.retry();
    t.wait(.1);
    CHECK_EQ(t.take(), "use /m/my-own.gguf");
    t.flow.leave(true);
    CHECK_EQ(t.take(), "settings");
}

TEST("accessibility that stays off can have an older entry") {
    Tour t(true, false);
    t.world.microphone = Access::granted;
    t.flow.open(Page::accessibility, false);
    t.wait(20);
    CHECK(!t.flow.accessibility_stale());

    // The user is in the System Settings, and comes back.
    t.flow.allow(Permission::accessibility);
    t.world.in_front = false;
    t.wait(30);
    CHECK(t.flow.accessibility_asked() && !t.flow.accessibility_stale());
    t.world.in_front = true;
    t.wait(1.5);
    CHECK(!t.flow.accessibility_stale());
    t.wait(1);
    CHECK(t.flow.accessibility_stale());

    // The guide asks again. Beside the System Settings, it waits longer.
    t.flow.allow_again();
    CHECK_EQ(t.take(), "allow accessibility, allow again");
    t.wait(5);
    CHECK(!t.flow.accessibility_stale());
    t.wait(2);
    CHECK(t.flow.accessibility_stale());
    t.world.accessibility = Access::granted;
    t.wait(2);
    CHECK(t.on(Page::practice));
}

TEST("a scene plays during the download, and ends at its next pause") {
    Tour t(false, true);
    t.flow.open(Page::waiting, false);
    for (int i = 0; i < 3; ++i) {
        CHECK(t.flow.more_sketches());
        t.flow.watch_another();
        CHECK(t.on(Page::sketch));
        t.wait(60);
        CHECK(t.on(Page::waiting));
    }
    t.flow.watch_another();
    CHECK(!t.flow.more_sketches() && t.on(Page::waiting));

    Tour lands(false, true);
    lands.flow.open(Page::waiting, false);
    lands.flow.watch_another();
    lands.wait(3);
    lands.land();
    lands.wait(.05);
    CHECK(lands.on(Page::sketch));
    lands.wait(15);
    CHECK(lands.on(Page::practice));

    Tour fails(false, true);
    fails.flow.open(Page::waiting, false);
    fails.flow.watch_another();
    fails.fail_download();
    fails.wait(.05);
    CHECK(fails.on(Page::waiting) && fails.flow.model_failed());
}

TEST("the plays keep their times, and the hands type what the script says") {
    const auto near = [](float a, float b) { return std::abs(a - b) < .02f; };
    const Play demo;
    CHECK(near(demo.typing, 1.6f) && near(demo.voice, 24.46f) && near(demo.take, 25.96f) && near(demo.send, 28.3f) && near(demo.ends, 35.35f));

    const struct {
        const Script &   script;
        float            end;
        std::string_view drafts;  // Two of them miss a letter: the chat ends while the hands type.
    } kPlays[]{
        { launch_script(), 22.06f, "Yse, we're deady|Yse, we're dead|oh god *reayd|yes|wait no i mea" },
        { waiting_script(0), 17.86f, "runnign late, so srry|5 mins, love you|sorry that was for my mom|she worrie" },
        { waiting_script(1), 15.74f, "Yes!! Absolutley|me tooo, cant wiat|Yes, 9|NO WAI" },
        { waiting_script(2), 15.05f, "yes!! pecan|ILL BRING EVERYTHING|WHAT|SORRY GRANDMA" },
    };
    for (const auto & [script, end, drafts] : kPlays) {
        const Scene           scene(script, 1);
        std::set<std::string> typed;
        float                 weakest = 1, strongest = 0;
        for (float t = -scene.lead_in(); t < scene.end; t += .02f) {
            typed.insert(scene.draft(t));
            for (size_t i = 0; i < scene.shown(t); ++i) weakest = std::min(weakest, scene.light(t, i)), strongest = std::max(strongest, scene.light(t, i));
        }
        CHECK(near(scene.end, end) && weakest > .2f && weakest < .4f && strongest <= 1.001f);
        for (const auto draft : drafts | std::views::split('|')) CHECK(typed.contains(std::string(std::string_view(draft))));
    }
}

// --- The practice -----------------------------------------------------------------------------------------------

TEST("words fly while the user speaks, and the lightning follows the last one") {
    Practice g;
    CHECK(g.playing() && g.rounds().size() == 1 && !g.holding() && !g.works(0));
    g.observe(Hearing::started, "", 1);  // The message lights up at once, and the next one comes.
    CHECK(g.holding() && g.rounds()[0].lit == 1 && g.rounds().size() == 2);
    g.observe(Hearing::partial, "Sure, oat", 1.4f);
    g.observe(Hearing::partial, "Sure, oat or normal?", 1.8f);
    const Round spoken = g.rounds()[0];
    const auto  starts = [&](size_t i) { return spoken.words[i].flight.start; };
    CHECK(spoken.text == "Sure, oat or normal?" && spoken.words.size() == 4 && !spoken.answered);
    CHECK(starts(0) == 1.4f && starts(1) > 1.4f && starts(2) == 1.8f && starts(3) > 1.8f);

    // The pill works until the text is here, but not forever.
    g.observe(Hearing::transcribing, "", 2.4f);
    CHECK(!g.holding() && g.works(2.5f) && !g.works(9));
    g.observe(Hearing::heard, "Sure, oat or normal? Back in ten.", 2.8f);
    const Round done = g.rounds()[0], & next = g.rounds()[1];
    CHECK(!g.works(2.9f) && g.words() == 7 && g.answers().size() == 1 && done.answered && done.words.size() == 7);
    for (const Round::Word & w : done.words) CHECK(w.flight.lands() < done.strike);
    CHECK(g.burnt(done.strike) == 0 && g.burnt(done.burst()) == 1);
    CHECK(next.lit > done.burst() && next.lit < done.burst() + 1.5f);
}

TEST("the certificate brings up the score, and the user can play on") {
    Practice g(0, 2);
    float    now = 2;
    answer(g, "On my way.", now);
    answer(g, "Fine.", now);
    g.observe(Hearing::started, "", now);
    CHECK(g.rounds().size() == 3 && !g.rounds()[2].letter && !g.score());  // No other message comes before the score.
    answer(g, "Alex Morgan", now);
    CHECK(g.score() && g.score()->burnt == 3 && g.score()->best == 2 && g.best() == 3);
    CHECK(g.signature() == "Alex Morgan" && g.answers().size() == 2);

    // Nobody can answer while the score is up.
    g.observe(Hearing::started, "", now);
    g.observe(Hearing::partial, "Hello?", now + .2f);
    g.observe(Hearing::heard, "Hello?", now + .4f);
    CHECK(!g.playing() && g.rounds().size() == 3 && g.answers().size() == 2 && g.finish(now + .5f));

    g.keep_playing(++now);
    CHECK(g.playing() && g.rounds().size() == 4 && g.rounds()[3].lit == now + 1);
    for (int n = 4; n <= 12; ++n) {
        answer(g, "Sure.", now);
        CHECK(g.burnt(now) == n && std::ranges::count(g.rounds(), false, &Round::answered) == 1);
    }
    CHECK(g.rounds().size() <= 6);  // The burnt messages go away.
    CHECK(g.finish(now) && g.score()->burnt == 12 && g.score()->best == 3 && g.best() == 12);
    g.observe(Hearing::heard, "Hello?", now);
    CHECK(!g.next()->answered && g.next()->text.empty());

    // A worse game does not change the best score.
    Practice other(0, 20);
    answer(other, "On my way.", now = 2);
    CHECK(other.finish(now) && other.score()->burnt == 1 && other.score()->best == 20 && other.best() == 20);
}

TEST("an answer fills its field and no more") {
    constexpr std::string_view kLong = "This answer goes on and on, long past the point where anyone would still be reading it, and then it goes on some more until the field is full";
    Practice g;
    float    now = 2;
    g.observe(Hearing::heard, "   ", now);
    CHECK(!g.rounds()[0].answered && g.answers().empty());
    answer(g, kLong, now);
    const std::string first = g.rounds()[0].text;
    CHECK(g.rounds()[0].lines() == 3 && first.size() < kLong.size() && kLong.starts_with(first));
    answer(g, "Ok.", now);
    answer(g, kLong, now);
    CHECK(g.rounds()[2].lines() == 1 && !g.signature().empty() && kLong.starts_with(g.signature()));

    // The words stand side by side in the field, in each writing.
    for (const auto text : { "Sí, mañana.", "日本 ok 👍", "Très bien, à demain !" }) {
        Practice other;
        float    at = 0;
        other.observe(Hearing::heard, text, 2);
        const Round & r = other.rounds()[0];
        for (size_t i = 0; i < r.words.size(); ++i) {
            const float half = width(r.word(i), r.font()) / 2;
            CHECK(r.words[i].line == 0 && half > 0 && r.words[i].x - half >= at);
            at = r.words[i].x + half;
        }
        CHECK(r.text == text && at < 294);
    }
}

TEST("the keyboard answers too, and words without an end go away") {
    Practice   g;
    const auto text = [&] { return g.rounds()[0].text; };
    for (const auto key : { "O", "k", " ", "é" }) g.type_in(key, 2);
    CHECK(g.typing() && text() == "Ok é" && g.keys() == 4);
    g.rub_out(2.1f);
    CHECK_EQ(text(), "Ok");
    g.tidy(30);
    CHECK_EQ(text(), "Ok");
    for (int i = 0; i < 4; ++i) g.rub_out(30.1f);
    CHECK(!g.typing() && text().empty());

    // Words that nobody finished stay for a while. A key during a dictation is no answer.
    g.observe(Hearing::started, "", 40);
    g.observe(Hearing::partial, "never mind", 40.2f);
    g.type_in("x", 40.3f);
    CHECK(!g.typing());
    g.observe(Hearing::transcribing, "", 40.4f);
    g.tidy(40.5f), g.tidy(48);
    CHECK_EQ(text(), "never mind");
    g.tidy(49);
    CHECK_EQ(text(), "");
}

TEST("each story comes one time before the first one comes again") {
    const Letter * const all   = Practice().next()->letter;
    int                  moved = 0;
    for (const uint64_t seed : { 0, 1, 2, 3, 4, 5, 6 }) {
        Practice               g(seed);
        std::vector<ptrdiff_t> told;
        for (float now = 2; told.size() < 27; answer(g, "Ok.", now)) {
            if (!g.playing()) g.keep_playing(now);
            if (const Letter * const l = g.next()->letter) told.push_back(l - all);
        }
        for (size_t i = 0; i < 27; i += 3) {
            CHECK(told[i] % 3 == 0 && told[i + 1] == told[i] + 1 && told[i + 2] == told[i] + 2);
            moved += told[i] != static_cast<ptrdiff_t>(i);
        }
        CHECK(seed || moved == 0);
        CHECK(std::set(told.begin(), told.end()).size() == 27);
    }
    CHECK(moved > 20);

    // Each practice of the guide has other messages.
    Tour t(true, true);
    t.flow.seed = 1;
    t.flow.open(Page::practice, false);
    std::set<const Letter *> first;
    for (int i = 0; i < 6; ++i) first.insert(t.flow.practice->next()->letter), t.flow.next(), t.flow.try_again();
    CHECK(first.size() > 2);
}

TEST("the practice does not ask forever") {
    Practice g;
    CHECK(g.moves(30) && g.beckons(30) == 1);
    CHECK(!g.moves(46) && g.beckons(46) == 0);
    g.observe(Hearing::started, "", 60);
    CHECK(g.moves(60.1f) && g.beckons(60) == 0 && g.beckons(61) == 1);
}

TEST("each end of a dictation leaves a clean field") {
    using enum Hearing;
    using Phase = Practice::Phase;
    Practice g;
    float    now   = 2;
    const auto hear = [&](std::initializer_list<std::pair<Hearing, std::string_view>> all) {
        for (const auto & [what, text] : all) g.observe(what, text, now += .2f);
        for (const Round & r : g.rounds()) CHECK(r.answered || r.text.empty());
        return g.phase();
    };
    CHECK(hear({ { cancelled, "" } }) == Phase::waiting);
    CHECK(hear({ { started, "" }, { discarded, "" } }) == Phase::too_short && g.short_presses == 1);
    CHECK(hear({ { started, "" }, { transcribing, "" }, { discarded, "" } }) == Phase::nothing_heard && g.short_presses == 1);
    CHECK(hear({ { started, "" }, { heard, "  " } }) == Phase::nothing_heard);
    CHECK(hear({ { started, "" }, { partial, "Al" }, { failed, "" } }) == Phase::failed);
    CHECK(hear({ { started, "" }, { partial, "Al" }, { cancelled, "" } }) == Phase::waiting);
    CHECK(hear({ { started, "" }, { heard, "Yes" }, { discarded, "" } }) == Phase::heard && g.answers().size() == 1);
}

// --- The pages --------------------------------------------------------------------------------------------------

TEST("text breaks at its spaces, and its last word does not stand alone") {
    const auto lines = [](std::string_view text, std::string_view widest) { return join(wrap(text, type::body, width(widest, type::body)), "|"); };
    CHECK_EQ(lines("one two three four", "one two three four"), "one two three four");
    CHECK_EQ(lines("one two three four", "one two three"), "one two|three four");
    CHECK_EQ(lines("one two extraordinary", "one two"), "one two|extraordinary");  // The last two words do not fit together.
    CHECK_EQ(lines("extraordinary words", "one"), "extraordinary|words");
    CHECK_EQ(lines("one\ntwo three", "one two three"), "one|two three");
    CHECK_EQ(lines("", "one"), "");
}

TEST("a group draws what the window shows, and ends as it began") {
    Pictures  pictures;
    ui::Stage stage(
        [&](ui::Ui & u) {
            Pen p(u, pictures, look(true), false);
            {
                const auto half = p.pose({ .scale = .5f, .dx = 50 });
                p.fill({ 60, 120, 40, 40 }, ui::kWhite);  // From 80, 60 to 100, 80 in the window.
            }
            {
                const auto twice = p.pose({ .scale = 2 });
                p.fill({ 0, 45, 5, 5 }, ui::kWhite);  // From 0, 90 to 10, 100.
            }
            for (const float at : { 0.f, 90.f }) p.fill({ at, at, 10, 10 }, ui::kWhite);
        },
        { 100, 100 }, ui::make_theme(true), 1);
    const std::vector<uint32_t> pixels = stage.pixels();
    for (const size_t at : { 5 * 100 + 5, 70 * 100 + 90, 95 * 100 + 5, 95 * 100 + 95 }) CHECK_EQ(pixels[at], 0xffffffffu);
}

TEST("each page says what it is for") {
    const struct {
        Moment           moment;
        std::string_view lines;
    } kSays[]{
        { { Page::setup, {}, 1.5f }, "Setting up Cex|Downloading|English|speech model|31%|227 of 731 MB|Cex hears you on this computer. Your voice never leaves it." },
        { { Page::setup, Twist::failed, 1.5f }, "Couldn't reach huggingface.co|Use a model file…|Try again|Continue without a model|Dictation won't work until you add a model in Settings." },
        { { Page::models }, "Choose a speech model|Cex found speech models already on this computer.|Recommended|731 MB download|On this computer|On this computer · not tested by Cex|Continue" },
        { { Page::models, Twist::picked }, "Downloading… 31%" },
        { { Page::demo, {}, 26.6f }, "With Cex" },
        { { Page::microphone }, "Let Cex hear you|Cex listens only while you hold your shortcut.|Microphone|Allow|English|31%" },
        { { Page::microphone, Twist::denied }, "Switch on Cex in System Settings|Open System Settings" },
        { { Page::microphone, Twist::granted, .4f }, "Allowed" },
        { { Page::accessibility }, "Make it work everywhere|Let Cex notice your shortcut and type your words in any app.|Accessibility|Notices the shortcut and pastes your words|Allow" },
        { { Page::accessibility, Twist::asked }, "Switch on Cex in System Settings|Open" },
        { { Page::accessibility, Twist::stale }, "An older Cex entry can keep this off|Still grey? Fix it" },
        { { Page::waiting }, "Almost ready|Finishing the speech model so Cex can hear you.|227 of 731 MB|Watch another one" },
        { { Page::waiting, Twist::stalled }, "Continue without a model" },
        { { Page::sketch }, "Without Cex" },
        { { Page::practice, {}, .5f }, "With Cex|Hold|⌥|and answer the one that's lit.|Done|Skip|It only records while you hold ⌥." },
        { { Page::practice }, "Sam next door|are you near the store? could you grab some milk|Not recording" },
        { { Page::practice, Twist::tap }, "Rather not hold it? Tap to start, tap again to stop.|Use tap to start" },
        { { Page::ready }, "Cex is ready|Hold|⌥|anywhere, then talk.|Lives quietly in your menu bar|Open Cex when your Mac starts?|Launch at login|Try again|Start using Cex" },
        { { Page::ready, Twist::login }, "Cex opens when your Mac starts.|Launches at login|It'll be there before your coffee is." },
    };
    std::string missing;
    for (const auto & [moment, lines] : kSays)
        if (const std::string lacks = Visit(moment).lacks(lines); !lacks.empty()) missing += std::format("{} {}: {}\n", kPages[static_cast<size_t>(moment.page)], static_cast<int>(moment.twist), lacks);
    CHECK_EQ(missing, "");

    // The time that is left comes after some seconds of the download.
    Visit waits({ Page::waiting });
    for (int i = 0; i < 9; ++i) waits.world.download->done += 4'000'000, waits.go(1);
    CHECK_EQ(waits.lacks("263 of 731 MB · about 2 min left"), "");
    waits.world.download->done = 700'000'000, waits.go(1);
    CHECK_EQ(waits.lacks("700 of 731 MB · less than a minute left"), "");

    // From macOS 27.3 on, the user adds the app to a list with another name.
    Visit adds({ Page::accessibility, Twist::asked });
    adds.world.control = { "System & App Protection Override", true };
    adds.stage.advance(1 / 60.);
    CHECK_EQ(adds.lacks("System & App Protection Override|Click +, choose Cex, then Override System Protections|Open"), "");
    if (const auto folder = environment("CEX_PICTURES"); !folder.empty()) CHECK(adds.stage.save_png(folder + "/onboarding-plus.png"));

    Visit ready({ Page::ready });
    ready.world.shortcut = { .shift = Side::any, .cmd = Side::any, .press = Press::double_tap };
    ready.stage.advance(1 / 60.);
    CHECK_EQ(ready.lacks("Double-tap|⌘ ⇧"), "");
}

TEST("the last page shows the icon that the menu bar has") {
    Visit grail({ Page::ready }), hexagon({ Page::ready });
    hexagon.world.grail = false;
    for (Visit * const v : { &grail, &hexagon }) v->stage.advance(1 / 60.);
    const ui::Rect text = grail.stage.find("Lives quietly in your menu bar")->rect, icon{ text.x - 40, text.y - 6, 30, 24 };
    int            in = 0, out = 0;
    const auto     a = grail.stage.pixels(), b = hexagon.stage.pixels();
    for (size_t i = 0; i < a.size(); ++i)
        if (a[i] != b[i]) ++(icon.contains(Point{ static_cast<float>(i % static_cast<size_t>(kPageSize.w)), static_cast<float>(i / static_cast<size_t>(kPageSize.w)) }) ? in : out);
    CHECK(in > 50 && out == 0);
}

TEST("the practice from the first message to its score") {
    Visit v({ Page::practice, {}, .1f });
    v.play(4.2f);
    CHECK_EQ(v.lacks("1|destroyed"), "");
    v.play(7);
    CHECK_EQ(v.lacks("2|destroyed|Certificate of completion|I hereby certify that I have completed Cex onboarding."), "");
    v.play(14);
    CHECK_EQ(v.lacks("3|messages destroyed|New high score|You: Asking anyway.|Alex Morgan|Keep playing|Continue"), "");
    CHECK(!v.stage.find("Skip") && !v.stage.find("Done"));  // The score has its own buttons.
    CHECK_EQ(v.click("Keep playing"), "");
    v.go(2);
    CHECK(v.flow.practice->playing() && v.stage.find("Skip") && v.stage.find("Done"));
    v.play(v.flow.now() + 6);
    v.flow.practice->observe(Hearing::cancelled, "", v.flow.now());
    CHECK_EQ(v.click("Done"), "");
    v.go(3);
    CHECK_EQ(v.lacks("New high score · best was 3|Continue"), "");
    CHECK_EQ(v.click("Continue"), "to ready");

    for (const auto & [best, says] : { std::pair{ 1, "Ties your best" }, { 5, "Your best is 5" } }) {
        v.flow.progress.best = best;
        v.flow.try_again();
        v.say("On my way.");
        v.flow.finish_practice();
        v.go(4);
        CHECK_EQ(v.lacks(says), "");
        v.flow.next();
    }
}

TEST("each moment draws, in dark, in light, and in a small window") {
    const struct {
        Moment moment;
        float  until, every;
    } kMoments[]{
        { { Page::setup, {}, 0 }, 3, .3f },
        { { Page::waiting, Twist::stalled, 0 }, 1, .5f },
        { { Page::models, Twist::picked, 0 }, 1, .3f },
        { { Page::demo, {}, 0 }, 36, .7f },
        { { Page::microphone, Twist::granted, 0 }, 2, .1f },
        { { Page::accessibility, {}, 0 }, 1, .2f },
        { { Page::sketch, {}, 0 }, 16, .5f },
        { { Page::waiting, Twist::here, 0 }, 1, .1f },
        { { Page::practice, Twist::tap, 0 }, 3, .4f },
        { { Page::ready, Twist::login, 0 }, 1, .1f },
    };
    const auto draws = [](Visit & v) {
        const auto & nodes = v.stage.ui().nodes();
        return !nodes.empty() && std::ranges::all_of(nodes, [](const ui::AxNode & n) { return std::isfinite(n.rect.x + n.rect.y + n.rect.w + n.rect.h) && !n.label.empty(); });
    };
    for (int look = 0; const auto & [moment, until, every] : kMoments) {
        Visit v(moment, look % 3 ? 1 : .7f, look % 2);
        for (float t = 0; t < until; t += every) v.go(every), CHECK(draws(v));
        ++look;
    }
    for (const bool dark : { true, false }) {
        Visit v({ Page::practice, {}, 0 }, 1, dark);
        for (float t = 0; t < 22; t += .31f) v.play(t, true), CHECK(draws(v));
        CHECK(v.flow.practice->burnt(100) > 4);
    }
}

TEST("a page keeps its text inside the window at each size") {
    std::string outside;
    for (const Moment & m : { Moment{ Page::setup, {}, 1.5f }, { Page::setup, Twist::failed, 1.5f }, { Page::models }, { Page::demo, {}, 34 }, { Page::microphone, Twist::denied }, { Page::accessibility, Twist::stale }, { Page::waiting }, { Page::sketch }, { Page::practice }, { Page::ready } })
        for (const float size : { 1.f, .66f, 1.6f }) {
            Visit v(m, size);
            for (const ui::AxNode & n : v.stage.ui().nodes())
                if (!v.stage.ui().bounds().contains(n.rect.center())) outside += std::format("{} on {}\n", n.label, kPages[static_cast<size_t>(m.page)]);
        }
    CHECK_EQ(outside, "");

    // A folder with many models.
    Visit v({ Page::models }, .66f);
    for (int i = 0; i < 20; ++i) v.world.choices.push_back({ .name = std::format("model-{}-with-a-name-that-is-much-too-long-for-the-row-that-the-guide-has-for-it", i), .path = std::format("/m/{}.gguf", i) });
    v.stage.advance(1 / 60.);
    CHECK_EQ(v.click(v.world.choices.back().name), "use /m/19.gguf");
    CHECK_EQ(v.click("Continue"), "to demo");
}

TEST("a small window shows the whole page, smaller") {
    const auto picture = [](Visit v) {
        (void) v.stage.pixels();  // Starts the renderer for the lights.
        v.guide.painter.wait();
        v.stage.send({});
        return v.stage.pixels();
    };
    std::string differs;
    for (int look = 0; const Moment & m : { Moment{ Page::setup, Twist::failed, 1.5f }, { Page::models }, { Page::demo, {}, 20 }, { Page::demo, {}, 26.6f }, { Page::microphone }, { Page::accessibility, Twist::stale }, { Page::waiting }, { Page::sketch }, { Page::practice }, { Page::ready } }) {
        // Half of the size with twice the pixels gives nearly the same picture. No part of it gets lost.
        const bool dark = ++look % 2;
        const int  most = difference(picture(Visit(m, 1, dark)), picture(Visit(m, .5f, dark, false, 2)));
        if (most > 12) differs += std::format("{} {}\n", kPages[static_cast<size_t>(m.page)], most);
    }
    CHECK_EQ(differs, "");
}

TEST("the text of the guide is easy to read") {
    const auto light    = [](Color c) { return .2126f * light_of(c.r) + .7152f * light_of(c.g) + .0722f * light_of(c.b) + .05f; };
    const auto contrast = [&](Color a, Color b) { return std::max(light(a), light(b)) / std::min(light(a), light(b)); };
    for (const Skin skin : { Skin::holy, Skin::standard, Skin::blood })
        for (const bool dark : { true, false }) {
            const Look & c = look(dark, skin);
            for (const Color back : { c.page, c.base, c.raised }) CHECK(contrast(c.text, back) > 7 && contrast(c.muted, back) > 4.5f && contrast(c.faint, back) > 4.4f);
            CHECK(contrast(c.on_accent, c.accent) > 4.5f && contrast(c.on_contrast, c.contrast) > 4.5f);
        }
}
TEST("the guide is gold in the Holy theme") {
    const std::string folder = environment("CEX_PICTURES");
    for (const bool dark : { true, false })
        for (int n = 0; const Moment & m : { Moment{ Page::setup, {}, 1.5f }, { Page::models }, { Page::demo, {}, 20 }, { Page::demo, {}, 26.6f }, { Page::microphone }, { Page::accessibility }, { Page::practice }, { Page::ready } }) {
            Visit v(m, 1, dark, false, folder.empty() ? 1 : 2, Skin::holy);
            (void) v.stage.pixels();
            v.guide.painter.wait();
            v.stage.send({});
            if (!folder.empty()) CHECK(v.stage.save_png(std::format("{}/guide-{}-{}.png", folder, dark ? "dark" : "light", n++)));
            if (m.page != Page::ready) continue;
            // The loud button has the color of gold: much red, some green, and little blue.
            const ui::Rect button = v.stage.find("Start using Cex")->rect;
            const uint32_t pixel  = v.stage.pixels()[size_t(button.bottom() - 4) * size_t(kPageSize.w) * size_t(folder.empty() ? 1 : 0) + size_t(button.x + 6)];
            const int      r = pixel & 255, g = pixel >> 8 & 255, b = pixel >> 16 & 255;
            if (folder.empty()) CHECK(r > 180 && g > 120 && g < r - 30 && b < g - 60);
        }
}

TEST("a card that flew away does not come back while its page leaves") {
    Visit      v({ Page::microphone });
    const auto light = [&] { return v.stage.pixels()[396 * 980 + 500] & 255; };  // On the card, above its text.
    CHECK_EQ(light(), 0x16u);
    v.world.microphone = Access::granted;
    v.wait(2);
    v.go(0);
    CHECK(v.on(Page::accessibility) && v.flow.leaving() && light() == 0x08);
}

TEST("a second practice starts as the first one") {
    Visit first({ Page::practice, {}, 0 }), second({ Page::practice, {}, 3 });
    second.say("An answer at another time.");
    second.go(1);  // The lightning strikes, and the user leaves.
    second.flow.next();
    second.go(1);
    second.flow.try_again();
    for (const float at : { 1.02f, 2.42f, 4.02f }) {  // A message on its way, a dictation, and the fire.
        for (Visit * const v : { &first, &second }) v->play(at), v->guide.painter.wait(), v->stage.send({});
        CHECK(difference(first.stage.pixels(), second.stage.pixels()) <= 1);
    }
}

TEST("lightning adds light to a dark page, and takes light from a light one") {
    for (const bool dark : { true, false }) {
        Visit v({ Page::practice, {}, 2 }, 1, dark);
        v.say("On my way.");
        v.go(v.flow.practice->rounds()[0].burst() + .1f - v.flow.now());
        // This frame started the renderer and has no light. Then the same moment draws again.
        const std::vector<uint32_t> before = v.stage.pixels();
        v.guide.painter.wait();
        v.stage.send({});
        int lit = 0, wrong = 0;
        for (const auto & [a, b] : std::views::zip(before, v.stage.pixels()))
            for (const int part : { 0, 8, 16 }) {
                const int more = (static_cast<int>(b >> part & 255) - static_cast<int>(a >> part & 255)) * (dark ? 1 : -1);
                lit += more > 8, wrong += more < -1;
            }
        CHECK(lit > 20'000 && wrong == 0);
    }
}

TEST("light adds to bright things on a dark page, too") {
    for (const bool dark : { true, false }) {
        Pictures  pictures;
        Painter   painter;
        ui::Stage stage(
            [&](ui::Ui & u) {
                Pen    p(u, pictures, look(dark), false);
                Lights lights(p.c);
                p.fill({ 0, 0, 100, 100 }, ui::rgb(0xc0c0c0));
                lights.disc({ 50, 50 }, 40, hud::ink(ui::kWhite), dark ? 5e-4f : .02f);  // So weak that its alpha could make the page darker.
                lights.start(p, painter).draw(p);
            },
            { 100, 100 }, ui::make_theme(dark), 1);
        painter.wait();
        stage.send({});
        const auto level = [&](size_t x, size_t y) { return static_cast<int>(stage.pixels()[y * 100 + x] & 255); };
        CHECK(level(5, 5) == 0xc0 && (dark ? level(50, 50) > 0xc0 : level(50, 50) < 0xc0));
    }
}

TEST("each button does what it says") {
    const struct {
        Moment           moment;
        std::string_view label, wants;
    } kButtons[]{
        { { Page::setup, {}, 1 }, "English", "stop, download cohere" },
        { { Page::setup, Twist::failed, 1 }, "Use a model file…", "file" },
        { { Page::setup, Twist::failed, 1 }, "Try again", "download parakeet" },
        { { Page::setup, Twist::failed, 1 }, "Continue without a model", "settings" },
        { { Page::models }, "Continue", "download parakeet, to demo" },
        { { Page::models }, "Cohere Transcribe 2.0", "use /m/cohere.gguf" },
        { { Page::models, Twist::picked }, "Cohere Transcribe 2.0", "stop, use /m/cohere.gguf" },
        { { Page::demo }, "Skip", "to microphone" },
        { { Page::microphone }, "Allow", "allow microphone" },
        { { Page::microphone, Twist::denied }, "Open System Settings", "allow microphone" },
        { { Page::accessibility }, "Allow", "allow accessibility" },
        { { Page::accessibility, Twist::asked }, "Open", "allow accessibility" },
        { { Page::accessibility, Twist::stale }, "Still grey? Fix it", "allow again" },
        { { Page::waiting }, "Watch another one", "to sketch" },
        { { Page::practice }, "Done", "to ready" },
        { { Page::practice }, "Skip", "to ready" },
        { { Page::practice, Twist::tap }, "Use tap to start", "tap" },
        { { Page::ready }, "Try again", "to practice" },
        { { Page::ready }, "Start using Cex", "leave" },
        { { Page::ready }, "Launch at login", "login" },
    };
    std::string wrong;
    for (const auto & [moment, label, wants] : kButtons)
        for (const float size : { 1.f, .66f, 1.4f })
            if (const std::string got = Visit(moment, size).click(label); got != wants) wrong += std::format("{} on {} at {}: {}\n", label, kPages[static_cast<size_t>(moment.page)], size, got);
    CHECK_EQ(wrong, "");

    // A second press on the language brings the first model back.
    Visit setup({ Page::setup, {}, .5f });
    CHECK_EQ(setup.click("English"), "stop, download cohere");
    CHECK_EQ(setup.click("Multilingual"), "stop, download parakeet");

    // The demo shows its own "Skip" after some time, and "Back" only after a choice from the list.
    Visit demo({ Page::demo, {}, 10 });
    CHECK(!demo.stage.find("Back"));
    CHECK_EQ(demo.click("Skip"), "to microphone");
    Visit models({ Page::models });
    models.click("Continue");
    models.go(1);
    CHECK_EQ(models.click("Back"), "to models");
}

TEST("Return and Escape on each page") {
    const struct {
        Moment           moment;
        std::string_view enter, escape;
    } kKeys[]{
        { { Page::setup, {}, 1 }, "", "settings" },
        { { Page::models }, "download parakeet, to demo", "settings" },
        { { Page::demo }, "", "to microphone" },
        { { Page::microphone }, "", "settings" },
        { { Page::accessibility, Twist::stale }, "", "settings" },
        { { Page::waiting }, "", "settings" },
        { { Page::sketch }, "", "settings" },
        { { Page::practice }, "", "settings" },
        { { Page::ready }, "leave", "settings" },
    };
    for (const auto & [moment, enter, escape] : kKeys) {
        CHECK_EQ(Visit(moment).press(key::enter), enter);
        CHECK_EQ(Visit(moment).press(key::escape), escape);
    }
    // Escape cancels a dictation, and the guide stays. Return without an answer does nothing.
    Visit v({ Page::practice });
    CHECK(v.press(key::enter).empty() && v.flow.practice->phase() == Practice::Phase::waiting);
    v.flow.practice->observe(Hearing::started, "", 3);
    CHECK_EQ(v.press(key::escape), "");
}

TEST("the practice takes typed answers, and its score scrolls") {
    Visit      v({ Page::practice });
    Practice & g    = *v.flow.practice;
    const auto type = [&](std::string text, Mods mods = 0) { v.stage.key(key::k, mods, std::move(text)); };
    const auto text = [&] { return g.rounds()[0].text; };
    type("O"), type("k"), type(" "), type("👍");
    type("w", mod::left_cmd);  // No text.
    CHECK_EQ(text(), "Ok 👍");
    v.stage.key(key::backspace);
    CHECK_EQ(text(), "Ok");
    v.stage.key(key::enter);
    CHECK(g.answers().size() == 1 && !g.typing());

    float now = v.flow.now() + 4;
    for (int i = 0; i < 9; ++i) {
        if (!g.playing()) g.keep_playing(now);
        answer(g, "Sorry, I'm stuck in a canoe with the goose, your cousin and the boiler. Back by nine.", now);
    }
    CHECK(g.finish(now));
    const auto wheel = [&](float y) { return v.stage.send({ .kind = ui::Event::Kind::scroll, .at = { 490, 400 }, .scroll = { 0, y } }), g.scrolled(); };
    CHECK_EQ(wheel(-50), 50.f);
    const float all = wheel(-1e5f);
    CHECK(all > 150 && wheel(-1e5f) == all && wheel(1e5f) == 0);
}

TEST("with less motion, things fade in their place") {
    struct Seen {
        std::string text;
        ui::Point   at;
        bool        operator==(const Seen &) const = default;
    };
    const auto look = [](Visit & v) {
        std::vector<Seen> out;
        for (const ui::AxNode & n : v.stage.ui().nodes()) out.push_back({ n.label, { std::round(n.rect.center().x), std::round(n.rect.center().y) } });
        return out;
    };
    std::string moved;
    // From one page at rest to the next one: each text is where one of the two pages has it at rest.
    const auto turn = [&](const Moment & from, auto && leave) {
        Visit             v(from, 1, true, true), after(from, 1, true, true);
        std::vector<Seen> rest = look(v);
        leave(after), leave(v);
        after.go(2);
        rest.append_range(look(after));
        for (int i = 0; i < 8; ++i, v.go(.06))
            for (const Seen & s : look(v))
                if (!std::ranges::contains(rest, s)) moved += std::format("{} on the way from {} at {} {}\n", s.text, kPages[static_cast<size_t>(from.page)], s.at.x, s.at.y);
    };
    turn({ Page::microphone }, [](Visit & v) { v.world.microphone = Access::granted, v.wait(2); });
    turn({ Page::accessibility }, [](Visit & v) { v.world.accessibility = Access::granted, v.wait(2); });
    turn({ Page::waiting }, [](Visit & v) { v.land(), v.wait(2); });
    turn({ Page::practice }, [](Visit & v) { v.flow.finish_practice(); });
    CHECK_EQ(moved, "");

    Visit             v({ Page::practice, {}, 0 }, 1, true, true);
    std::vector<Seen> places;
    for (float t = 0; t < 12; t += .25f) {
        v.play(t);
        for (const Seen & s : look(v))
            if (!std::ranges::contains(places, s)) places.push_back(s);
    }
    CHECK(places.size() < 70 && v.stage.find("New high score"));
}

TEST("a page at rest needs no frames") {
    std::string moves, rests;
    for (const Moment & m : { Moment{ Page::models }, { Page::microphone }, { Page::microphone, Twist::denied }, { Page::accessibility }, { Page::accessibility, Twist::stale }, { Page::waiting, Twist::failed }, { Page::practice, {}, 50 }, { Page::ready }, { Page::ready, Twist::login } })
        if (Visit v(m); v.stage.ui().next_frame()) moves += std::format("{} {}\n", kPages[static_cast<size_t>(m.page)], static_cast<int>(m.twist));
    for (const Moment & m : { Moment{ Page::setup, {}, 1 }, { Page::demo, {}, 5 }, { Page::microphone, {}, .5f }, { Page::microphone, Twist::granted, .8f }, { Page::waiting }, { Page::sketch, {}, 2 }, { Page::practice }, { Page::ready, Twist::login, .1f } })
        if (Visit v(m); v.stage.ui().next_frame() != std::chrono::milliseconds(0)) rests += std::format("{} {}\n", kPages[static_cast<size_t>(m.page)], static_cast<int>(m.twist));
    CHECK_EQ(moves, "");
    CHECK_EQ(rests, "");
}

// --- The guide in the app ---------------------------------------------------------------------------------------

namespace {

// The class with its settings, models, and permissions. It has no window.
struct Desk {
    const TempFolder           dir;
    SettingsStore              settings{ dir / "settings.json" };
    Models                     models;
    Permissions                permissions;
    Speech::State              speech = Speech::State::ready;
    int                        loads  = 0;
    std::atomic<bool>          at_login = false, refuses = false;
    std::vector<std::string>   files;       // What the user selects in the file panel.
    int                        panels = 0;  // How many times it opened.
    std::string                events;  // What the guide tells the app.
    std::vector<std::string>   downloads;
    std::unique_ptr<Onboarding> guide;
    Subscription               a, b, c;

    static std::vector<ModelOffer> offers() {
        std::vector<ModelOffer> out;
        for (ModelOffer o : Models::offers().first(2)) o.url = "http://127.0.0.1:9/model.gguf", out.push_back(o);  // Nobody answers there.
        return out;
    }
    explicit Desk(bool model) : models(settings, { .own = dir / "models", .hex = dir / "hex", .offers = offers(), .loopback = true }) {
        CHECK(make_folders(dir / "models"));
        if (model) CHECK(write_file(dir / "models/parakeet-unified-en-0.6b-Q8_0.gguf", std::string(1'100'000, 'x')));
        models.refresh();
        a = models.changed.connect([this] {
            if (const auto & d = models.current(); d && (downloads.empty() || downloads.back() != d->id)) downloads.push_back(d->id);
        });
        restart();
    }
    void restart() {  // Of the app.
        guide = std::make_unique<Onboarding>(settings, models, permissions,
                                             Onboarding::Hooks{ .speech = [this] { return speech; }, .load_model = [this] { ++loads; }, .starts_at_login = [this] { return at_login.load(); },
                                                                .set_starts_at_login = [this](bool on) -> Result<> { return refuses ? Result<>(fail("macOS says no")) : (at_login = on, Result<>{}); },
                                                                .choose_files = [this](const FilePanel &) { return ++panels, files; }, .window = false },
                                             dir / "onboarding.json");
        b     = guide->opened.connect([this] { events += guide->is_open() ? "open twice " : "opened "; });
        c     = guide->closed.connect([this](bool to_settings) { events += to_settings ? "settings " : "closed "; });
    }
    void save(std::string_view progress) { CHECK(write_file(dir / "onboarding.json", progress)); }
    [[nodiscard]] Progress progress() const { return from_json<Progress>(read_file(dir / "onboarding.json").value_or("")).value_or(Progress{}); }
    // The view of the guide, for one test.
    [[nodiscard]] std::unique_ptr<ui::Stage> stage() {
        return std::make_unique<ui::Stage>([this](ui::Ui & u) { guide->view(u); }, kPageSize, ui::make_theme(true), 1);
    }
    bool ends(std::string_view last) { return run_until([&] { return events.ends_with(last); }); }
};

}  // namespace

TEST("a guide that the user closed goes on at the same page") {
    Desk d(true);
    CHECK(!d.guide->start(false) && d.events.empty());
    CHECK(d.guide->start(true) && d.guide->is_open() && d.events == "opened ");
    CHECK(d.progress().step == Page::demo && !d.progress().done);
    CHECK(d.guide->start(false) && d.events == "opened ");  // It is open.
    d.guide->close();
    CHECK(!d.guide->is_open() && d.ends("closed "));

    d.restart();
    CHECK(d.guide->start(false) && d.progress().step == Page::demo);
    d.guide->close();
    CHECK_EQ(d.guide->open(false), "demo");
    CHECK_EQ(d.guide->open(true), "demo");  // The model is here, so there is no setup.
    CHECK(!d.events.contains("open twice"));

    // The user finishes it. It opens again only if the user asks for it.
    d.save(R"({"step":"ready"})");
    CHECK_EQ(d.guide->open(false), "ready");
    CHECK(d.stage()->press("Start using Cex") && d.ends("closed ") && d.progress().done);
    d.restart();
    CHECK(!d.guide->start(true) && !d.guide->is_open());
    CHECK_EQ(d.guide->open(false), "demo");
    CHECK(!d.progress().done);
    d.stage()->key(key::escape);  // To the first permission that is missing, or to the practice.
    CHECK(d.progress().step != Page::demo);
}

TEST("the guide starts again at its first page and keeps the best score") {
    Desk d(false);
    d.save(R"({"step":"ready","best":7})");
    CHECK_EQ(d.guide->open(true), "welcome");
    CHECK(d.progress().step == Page::setup && d.progress().best == 7);
    d.save("no JSON");
    CHECK_EQ(d.guide->open(false), "welcome");
    CHECK_EQ(d.progress().best, 0);
}

TEST("only the practice takes a dictation") {
    Desk       d(true);
    const auto status = [](DictationStatus::Phase phase, std::string live = {}) { return DictationStatus{ .phase = phase, .live_text = std::move(live) }; };
    using Phase   = DictationStatus::Phase;
    using Outcome = DictationResult::Outcome;
    CHECK(!d.guide->take_text("Before the guide"));
    d.save(R"({"step":"ready"})");
    d.guide->open(false);
    CHECK(!d.guide->take_text("On the last page"));
    const auto stage = d.stage();
    CHECK(stage->press("Try again"));

    // A dictation goes through the practice.
    d.guide->show(status(Phase::listening));
    d.guide->level({ .rms = .1f });
    d.guide->show(status(Phase::listening, "On my"));
    stage->advance(.5);
    CHECK(!stage->find("Not recording"));
    d.guide->show(status(Phase::transcribing));
    CHECK(d.guide->take_text("On my way."));
    d.guide->end({ .outcome = Outcome::taken });
    stage->advance(2.5);
    CHECK(stage->find("destroyed") && stage->find("Not recording"));

    const auto fails = [&](Phase phase, DictationResult::Outcome outcome) {
        d.guide->show(status(Phase::listening));
        d.guide->show(status(phase));
        d.guide->end({ .outcome = outcome });
        stage->advance(.1);
    };
    fails(Phase::transcribing, Outcome::nothing);
    CHECK(stage->find("Cex didn't hear any words. Try again a little louder."));
    fails(Phase::error, Outcome::failed);
    CHECK(stage->find("That didn't work. Try again."));
    fails(Phase::listening, Outcome::cancelled);
    stage->advance(1);
    CHECK(!stage->find("That didn't work. Try again.") && stage->find("Not recording"));
    fails(Phase::listening, Outcome::nothing);
    CHECK(stage->find("Keep holding the shortcut while you talk, then let go."));

    // The second short press offers another shortcut.
    fails(Phase::listening, Outcome::nothing);
    CHECK(stage->press("Use tap to start") && d.settings->hotkey.press == Press::tap);

    d.guide->close();
    CHECK(!d.guide->take_text("After the guide") && d.ends("closed "));
    CHECK(!d.guide->take_text("After the guide"));
}

TEST("the guide downloads and loads one model at a time") {
    Desk d(false);
    CHECK(d.guide->start(true));
    const auto stage = d.stage();
    stage->advance(.2);
    CHECK(stage->press("English"));
    stage->advance(.2);
    CHECK(d.downloads == std::vector<std::string>{ "parakeet-unified-en-0.6b", "cohere-transcribe-2.0" });
    CHECK(d.models.current() && d.models.current()->id == "cohere-transcribe-2.0");
    CHECK(run_until([&] { return d.models.current()->phase == Download::Phase::failed; }));
    stage->advance(.1);
    CHECK(stage->find("Try again") && d.downloads.size() == 2);

    // Each model is on the list one time.
    Desk known(false);
    CHECK(write_file(known.dir / std::format("models/{}", Models::offers()[1].file), std::string(1'100'000, 'x')));
    CHECK(known.guide->start(true));
    CHECK(known.stage()->find("On this computer") && !known.stage()->find("On this computer · not tested by Cex"));

    // Another model on this Mac: the choice of the user is in the settings.
    Desk other(false);
    CHECK(write_file(other.dir / "models/my-own.gguf", std::string(1'100'000, 'x')));
    CHECK(other.guide->start(true));
    const auto list = other.stage();
    CHECK(list->find("Choose a speech model") && other.downloads.empty());
    CHECK(list->press(other.models.installed()[0].name));
    list->advance(.1);
    CHECK_EQ(other.settings->model_path, other.dir / "models/my-own.gguf");
    CHECK(other.loads == 0 && other.downloads.empty());
    other.speech = Speech::State::failed;
    other.guide->refresh();
    list->advance(.1);
    CHECK(list->find("Couldn't prepare this model"));
}

TEST("the user chooses a model file") {
    Desk d(false);
    CHECK(d.guide->start(true));
    const auto stage = d.stage();
    stage->advance(.05);
    CHECK(run_until([&] { return d.models.current() && d.models.current()->phase == Download::Phase::failed; }));
    stage->advance(.05);
    const std::string text = d.dir / "notes.gguf", model = d.dir / "my-own.gguf";
    CHECK(write_file(text, "Not a model.") && write_file(model, std::string(1'100'000, 'x')));
    const auto choose = [&](std::vector<std::string> files) {
        d.files = std::move(files), d.panels = 0;
        CHECK(stage->press("Use a model file…") && d.panels == 0);  // The panel opens after the click.
        CHECK(run_until([&] { return d.panels == 1; }));
        stage->advance(.05);
    };
    choose({});
    CHECK(d.settings->model_path.empty() && stage->find("Try again"));
    choose({ text });
    CHECK(d.settings->model_path == text && stage->find("Try again") && !stage->find("Ready"));
    CHECK(stage->press("Try again"));
    stage->advance(.05);
    CHECK_EQ(d.loads, 1);
    choose({ model });
    CHECK(d.settings->model_path == model && !stage->find("Try again") && stage->find("Ready") && d.loads == 1);

    // Escape shows the settings.
    stage->key(key::escape);
    CHECK(d.ends("settings ") && d.progress().done);
}

TEST("the login item goes back if macOS refuses") {
    Desk d(true);
    d.save(R"({"step":"ready"})");
    d.guide->open(false);
    const auto stage = d.stage();
    CHECK(stage->press("Launch at login") && stage->find("Launches at login"));
    CHECK(run_until([&] { return d.at_login.load(); }));
    d.refuses = true;
    CHECK(stage->press("Launches at login") && stage->find("Launch at login"));
    CHECK(run_until([&] { return stage->advance(.02), stage->find("Launches at login"); }) && d.at_login);
}

TEST("the files of the guide are here") {
    CHECK(ui::Image::load(resource_path("icons/onboarding/jay.png")));
    const ui::Font system{ .size = 20 }, inter{ .size = 20, .inter = 500 };
    CHECK(ui::text_width("Setting up Cex", system) != ui::text_width("Setting up Cex", inter));
}

}  // namespace cex
