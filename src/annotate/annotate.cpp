#include "annotate.hpp"

#include "../base/files.hpp"
#include "folder.hpp"
#include "stills.hpp"
#include "summary.hpp"

namespace cex {

using namespace annotate;
using Show = Island::Show;

namespace {

constexpr auto   kBounce = 400ms, kHold = 250ms;                               // Between two captures, and before the shortcut draws.
constexpr size_t kLeastSound = kSampleRate / 10, kLeastSpeech = kSampleRate / 5;  // In samples.
constexpr size_t kMostApps = 8, kMostChars = 28;

void run(Task<> task) { start(std::move(task)); }

}  // namespace

struct Annotate::Capture {
    Annotation               a;
    std::string              dir;
    Clock::time_point        began;
    Pen                      pen;
    Narration                voice     = {};
    std::string              title     = {}, url = {};  // Of the app in front at the start. The app answers later.
    std::vector<std::string> apps      = {};
    int64_t                  lag       = 0;             // The recorder started so many milliseconds after the capture.
    std::shared_ptr<void>    model     = {}, microphone = {};
    std::stop_source         discarded = {};
    bool                     keep      = false;         // After an error, the user can still use the files.
};

Annotate::Annotate(Parts parts, AnnotateSystem system) : parts_(std::move(parts)), system_(std::move(system)) {
    links_ = { recorder_.finished.connect([this](const std::string &) {
                  finish();  // The recorder can end first, for example without its screen.
                  movie_.set({});
              }),
               recorder_.failed.connect([this](const std::string & why) { movie_.set(fail("{}", why)); }), delivery_.note.connect([this](const std::string & text) { note(text); }), {} };
    delivery_.copy   = [this](const std::string & text) { system_.copy(text); };
    delivery_.reveal = [this](const std::string & path) { system_.reveal(path); };
    island_.elapsed  = [this] { return elapsed(); };
    island_.stop     = [this] { finish(); };
    island_.discard  = [this] { cancel(); };
    island_.pen      = [this](bool on) { update_pen([on](Pen & p, int64_t now) { p.lock(on, now); }); };
}
Annotate::~Annotate() { cancel(), movie_.set(std::unexpected(kCancelled)); }

int64_t     Annotate::elapsed() const { return capture_ ? std::chrono::duration_cast<std::chrono::milliseconds>(system_.clock() - capture_->began).count() : 0; }
std::string Annotate::status() const { return std::format("phase={} id={} last={} err={}", name_of(phase_), capture_ ? capture_->a.id : "", last_, last_error_); }

void Annotate::set(Phase phase) {
    if (std::exchange(phase_, phase) != phase) changed();
}
void Annotate::show(std::string text, Phase phase) {
    island_.show({ .show = Show::processing, .text = std::move(text) });
    set(phase);
}
void Annotate::report(std::string text) {
    last_error_ = text;
    note(text);
    island_.show({ .show = Show::error, .text = std::move(text) });
}

// --- From the start to the end of the recording ----------------------------------------------------------------------

bool Annotate::start() {
    const Settings & s   = *parts_.settings;
    const auto       now = system_.clock();
    if (capture_ || recorder_.active() || !s.capture_enabled || now - toggled_ < kBounce || parts_.other_capture()) return false;
    const ui::Screen screen = system_.screen();
    delivery_.drop();
    island_.place(screen);
    if (!parts_.allowed()) return parts_.ask(), report("Grant Screen Recording in System Settings to annotate."), false;

    const int64_t     created = now_ms();
    const std::string name = new_folder_name(created), dir = std::format("{}/{}", parts_.folder(), name);
    if (!make_folders(dir)) return report("Could not create annotation bundle directory."), false;

    const AppInfo  app  = system_.app();
    const ui::Size size = screen.frame.w >= 100 && screen.frame.h >= 100 ? screen.frame.size() : ui::Size{ 1920, 1080 };
    capture_ = std::make_shared<Capture>(Capture{
        .a     = { .id = name.substr(0, name.rfind('.')), .created_at_ms = created,
                   .target = { .mode = "screen", .app = app.name.empty() ? app.bundle_id : app.name, .frame = { 0, 0, size.w, size.h, 1 }, .bundle_id = app.bundle_id },
                   .video = "recording.mp4" },
        .dir   = dir,
        .began = now,
        .pen   = Pen(size, system_.windows ? held_modifiers() : 0),
        .apps  = router::visible_apps(system_.others(), kMostApps),
    });
    Capture & c = *capture_;
    toggled_    = now;
    last_error_.clear();

    movie_ = {};
    c.lag  = elapsed();
    recorder_.start({ .display = screen.id }, { .frame_rate = s.capture_frame_rate, .max_height = s.capture_max_resolution, .codec = s.capture_record_codec, .scale_1x = s.capture_scale_1x,
                                                .microphone = s.capture_record_mic, .microphone_uid = s.mic_uid }, std::format("{}/{}", dir, c.a.video));
    run(follow(capture_));
    // These questions cannot wait, because the user can go to another app.
    run([](Task<ScreenText> question, std::shared_ptr<Capture> to) -> Task<> { to->title = (co_await std::move(question)).title; }(parts_.screen.text(), capture_));
    run([](Task<std::string> question, std::shared_ptr<Capture> to) -> Task<> { to->url = co_await std::move(question); }(parts_.screen.page_url(), capture_));
    c.model      = parts_.use_model();
    c.microphone = parts_.listen([this, &c](const AudioBlock & b) { c.voice.add(b.pcm, elapsed()), island_.hear(b.rms); });

    island_.show_pen(c.pen.mode());
    if (system_.windows) {
        ink_      = std::make_unique<InkWindow>(c.pen, InkWindow::Options{ .area = screen.frame }, [this] { return elapsed(); });
        links_[3] = ink_->changed.connect([this, &c] { island_.show_pen(c.pen.mode()); });
    }
    user_ = system_.user([this, area = screen.frame](ui::Event e) {
        using Kind = ui::Event::Kind;
        if (e.kind == Kind::down && island_.contains(e.at)) e.kind = Kind::modifiers;  // This is not a click in the app below.
        e.at       = e.at - ui::Point{ area.x, area.y };
        bool taken = false;
        update_pen([&](Pen & p, int64_t now) { taken = p.handle(e, now); });
        return taken;
    });
    island_.show({ .show = Show::recording });
    set(Phase::recording);
    return true;
}

void Annotate::update_pen(const Fn<void(Pen &, int64_t)> & change) {
    if (phase_ != Phase::recording) return;
    change(capture_->pen, elapsed());
    if (ink_) ink_->refresh();
    island_.show_pen(capture_->pen.mode());
}

// While a capture runs, a tap ends it, and the pointer draws while the user holds the keys.
void Annotate::key(bool down) {
    hold_.stop();
    if (phase_ != Phase::recording) return down ? (void)start() : void();
    const Key before = std::exchange(key_, down ? Key::down : Key::up);
    if (down) hold_ = Timer::once(kHold, [this] { key_ = Key::draws, update_pen([](Pen & p, int64_t now) { p.hold(true, now); }); });
    else if (before == Key::down) finish();
    else if (before == Key::draws) update_pen([](Pen & p, int64_t now) { p.hold(false, now); });
}

// No more ink and no more sound.
void Annotate::close() {
    hold_.stop(), key_ = Key::up;
    user_.stop(), ink_.reset();
    capture_->microphone.reset();
}

bool Annotate::finish() {
    if (phase_ != Phase::recording) return false;
    Capture &  c     = *capture_;
    const bool early = recorder_.state() == ScreenRecorder::State::starting;
    c.a.duration_ms  = elapsed();
    c.pen.lift(c.a.duration_ms);
    c.a.strokes = c.pen.strokes(), c.a.events = c.pen.clicks();
    close();
    toggled_ = system_.clock();
    show("Processing…", Phase::finalizing);
    recorder_.stop();
    if (early) movie_.set(fail("Annotation recording produced no video."));
    return true;
}

bool Annotate::cancel() {
    if (!capture_) return false;
    capture_->discarded.request_stop();
    capture_->pen.clear();
    close();
    capture_.reset(), ++deletes_;  // `follow` has it, and deletes the files.
    toggled_ = system_.clock();
    island_.show({});
    set(Phase::idle);
    if (recorder_.cancel()) movie_.set(std::unexpected(kCancelled));
    return true;
}

// --- From the end of the recording to the package --------------------------------------------------------------------

// The life of a capture. The user sees the end before the files go away.
Task<> Annotate::follow(std::shared_ptr<Capture> c) {
    const auto gone = alive_.weak();
    const Result<std::string> text = co_await make_package(c);
    const bool discarded = c->discarded.stop_requested(), lost = discarded || (!text && !c->keep);
    if (!gone.expired() && !discarded) deletes_ += lost, end(*c, text);
    if (!lost) co_return;
    for (const auto wait : { 0ms, 500ms }) {  // The recorder can still write, so the second look finds what came later.
        co_await sleep(wait);
        co_await background();
        (void)remove_tree(c->dir);
        co_await main_thread();
    }
    if (!gone.expired()) --deletes_, changed();
}

void Annotate::end(Capture & c, const Result<std::string> & text) {
    if (phase_ == Phase::recording) close();
    capture_.reset();
    set(Phase::idle);
    if (!text) return report(text.error().message);
    last_ = c.dir;
    system_.copy(*text);
    delivery_.offer({ .dir = c.dir, .text = c.a.transcript ? one_line(c.a.transcript->text, kMostChars) : "Saved",
                      .picture = c.a.contact_sheet.empty() ? "" : std::format("{}/{}", c.dir, c.a.contact_sheet),
                      .summary = *text, .context = context_of(c.a.target, parts_.router.home()), .apps = std::move(c.apps) });
    saved(c.dir);
}

// Returns the text for the agent. After an error, the files go away, except if `keep` is on.
Task<Result<std::string>> Annotate::make_package(std::shared_ptr<Capture> c) {
    const auto     gone = alive_.weak();
    const auto     stop = c->discarded.get_token();
    const auto     over = [&] { return gone.expired() || stop.stop_requested(); };
    const auto     end  = movie_;
    Annotation &   a    = c->a;
    const Result<> movie = co_await end;
    if (over()) co_return std::unexpected(kCancelled);
    if (!movie) co_return std::unexpected(movie.error());
    a.target.title = c->title, a.target.url = c->url;
    a.video_offset_ms     = c->lag + recorder_.first_frame_delay().count();
    a.audio_stopped_at_ms = c->voice.stopped_at(a.duration_ms);

    const auto & pcm = c->voice.audio();
    if (const auto model = parts_.speech.state(); pcm.size() >= kLeastSpeech && model != Speech::State::empty && model != Speech::State::failed) {
        show("Transcribing…", Phase::transcribing);
        a.transcript = co_await transcribe(parts_.speech, Pcm(c, &pcm), c->voice.start_ms(), parts_.options(), stop);
        if (over()) co_return std::unexpected(kCancelled);
        show("Saving…", Phase::saving);
    } else set(Phase::saving);
    c->model.reset();

    describe(a);
    StillJob job{ .video = std::format("{}/{}", c->dir, a.video), .folder = c->dir, .title = a.id, .video_offset_ms = a.video_offset_ms, .stills = stills_of(a) };
    co_await background();
    (void)make_folders(c->dir + "/frames");
    if (pcm.size() >= kLeastSound && c->voice.write(c->dir + "/audio.wav")) a.audio = "audio.wav";
    co_await main_thread();
    const Drawn drawn = co_await draw_stills(std::move(job), stop);
    drop_missing(a, [&](const Keyframe & k) { return std::ranges::contains(drawn.files, k.file); });
    if (drawn.sheet && !a.keyframes.empty()) a.contact_sheet = kContactSheet;
    if (over()) co_return std::unexpected(kCancelled);

    c->keep = true;
    co_await background();
    Result<std::string> text = summary(a, real_path(c->dir));
    if (!write_file(c->dir + "/summary.md", *text)) text = fail("Could not write summary.md; recording kept at {}", c->dir);
    else if (const auto done = publish(c->dir, { .annotation = a }); !done) text = fail("Manifest save failed ({}); recording kept at {}", done.error().message, c->dir);
    co_await main_thread();
    co_return text;
}

}  // namespace cex
