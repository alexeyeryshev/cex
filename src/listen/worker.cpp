#include "worker.hpp"

#include "../base/clock.hpp"
#include "../base/files.hpp"
#include "../base/json.hpp"

#include <algorithm>
#include <cerrno>
#include <unistd.h>

namespace cex::listen {
namespace {

constexpr size_t kMaxCatalog = 8'192, kShortTail = 2'880, kLongTail = 6'400, kEarly = 960;
constexpr size_t kFirstCaption = 5'120, kMovePreview = 5'120, kFollow = 19'200;

std::optional<Mode> surface(char tag) {
    switch (tag) {
        case 'b': return Mode::board;
        case 's': return Mode::opencode;
        case 'd': return Mode::dictation;
        case '-': return Mode::standby;
        case 'v': return Mode::captions;
        default: return {};
    }
}

// The model needs 1.5 seconds of audio and some silence after the last word.
void pad(std::vector<float> & pcm) { pcm.resize(std::max<size_t>(pcm.size(), 24'000) + 6'400); }

// Plays the audio 25% slower.
std::vector<float> slower(std::span<const float> pcm) {
    std::vector<float> out;
    for (double at = 0; at < static_cast<double>(pcm.size() - 1); at += 0.8) {
        const auto i = static_cast<size_t>(at);
        out.push_back(std::lerp(pcm[i], pcm[i + 1], static_cast<float>(at - static_cast<double>(i))));
    }
    return out;
}

// The silence that ends a phrase. A clear move ends soon. "Right" alone can also start a sentence, so it waits for a comma.
size_t release_after(const std::vector<Intent> & plan, std::string_view text) {
    if (plan.empty()) {
        const std::string key = phrase_key(text);
        return key.starts_with("in ") || key.starts_with("ask ") ? 8'000 : 5'440;
    }
    if (!plan[0].repeatable()) return kShortTail;
    if (plan.size() > 1) return 1'920;
    if (plan[0] == Action::right && !trim(text).contains(' ')) return 3'840;
    return plan[0] == Action::left || plan[0] == Action::up ? 2'400 : 2'080;
}

// Moves `value` to `to`. After `span` samples the distance is about one third.
void follow(float & value, float to, size_t samples, float span) {
    const auto n = static_cast<float>(samples);
    value += (to - value) * n / (span + n);
}

}  // namespace

void LevelGate::learn(float rms, size_t samples) {
    constexpr float kLoudestRoom = 0.012f;
    follow(room_, std::clamp(rms, 0.f, kLoudestRoom), samples, 2'560);
}
LevelGate::Flags LevelGate::add(float rms, size_t samples) {
    if (rms < 1e-6f) return {};  // Digital silence is not a room.
    Flags f;
    f.speech = rms > std::max({ 2.4f * room_, 0.007f, voice_ > 0.015f ? 0.2f * voice_ : 0.f });
    f.quiet  = !f.speech && rms <= std::max(1.55f * room_, 0.0045f);
    if (f.speech) follow(voice_, rms, samples, rms > voice_ ? 800 : 6'400);
    else if (f.quiet) learn(rms, samples);
    return f;
}

Gate::Edge Gate::push(std::span<const float> samples, Mode mode) {
    const float rms   = level_of(samples).rms;
    const bool  first = !active;
    const auto  level = level_.add(rms, samples.size());
    if (first) {
        // Between two phrases, all sounds are sounds of the room.
        if (!level.quiet && rms >= 1e-6f) level_.learn(rms, samples.size());
        level_.begin();
        if (!level.speech) {
            before_.append_range(samples);
            if (before_.size() > kLeadIn) before_.erase(before_.begin(), before_.end() - kLeadIn);
            return Edge::none;
        }
        take.assign(kLeadIn - before_.size(), 0);
        take.append_range(std::exchange(before_, {}));
        active   = true;
        overflow = false;
        voiced = quiet = 0;
    }
    // The start or the end of a sentence that is too long must not become a command.
    if (take.size() + samples.size() > kLongest) overflow = true;
    else if (!overflow) take.append_range(samples);
    if (level.speech) voiced += samples.size();
    quiet = level.quiet || rms < 1e-6f ? quiet + samples.size() : 0;
    if (!quiet) release = mode == Mode::standby || mode == Mode::dictation ? kLongTail : kShortTail;
    if (quiet < release) return first ? Edge::start : Edge::none;
    active = false;
    level_.begin();
    return overflow || voiced < kMinVoice ? Edge::discard : Edge::decode;
}

size_t caption_interval(int64_t decode_us) { return static_cast<size_t>(std::clamp<int64_t>(decode_us * 32 / 1000, 4'000, 7'680)); }

std::string join_caption(std::string_view before, std::string_view chunk) {
    before = trim(before), chunk = trim(chunk);
    const bool space = !before.empty() && !chunk.empty() && !std::string_view(",.!?;:").contains(chunk[0]);
    return std::format("{}{}{}", before, space ? " " : "", chunk);
}

Worker::Worker(std::optional<Mode> mode, Decode decode, Write write)
    : decode_(std::move(decode)), write_(std::move(write)), mode_(mode.value_or(Mode::standby)), focus_(!mode), want_tag_(focus_) {
    this->write("ready");
}

void Worker::write(std::string_view action, const Heard & heard, const std::vector<Intent> & steps) {
    json::Writer w;
    w.open()("seq", phrase_)("sample", sample_)("mode", cex::name_of(mode_))("action", action)("text", heard.text).open("steps", '[');
    for (const Intent & s : steps) w.item(lexicon_.name_of(s));
    write_(w.close()("asr_us", heard.us).close().text());
}

Result<> Worker::feed(std::span<const uint8_t> bytes) {
    for (const uint8_t b : bytes) {
        if (want_tag_) {
            if (auto ok = control(static_cast<char>(b)); !ok) return ok;
        } else if (!low_) {
            low_ = b;
        } else {
            frame_.push_back(static_cast<float>(static_cast<int16_t>(*low_ | b << 8)) / 32'768);
            low_.reset();
            if (frame_.size() < kFrame) continue;
            if (auto ok = frame(); !ok) return ok;
        }
    }
    return {};
}

Result<> Worker::control(char byte) {
    if (reading_) {
        if (byte != '\n' && catalog_.size() < kMaxCatalog) return catalog_ += byte, Result<>{};
        auto lexicon = byte == '\n' ? Lexicon::parse(std::exchange(catalog_, {})) : std::nullopt;
        if (!lexicon) return fail("invalid voice catalog");
        lexicon_      = std::move(*lexicon);
        follow_until_ = 0;
        early_.reset();
        stale_   = gate_.active;
        reading_ = false;
        caption_.clear();
        return {};
    }
    if (byte == '@') return reading_ = true, Result<>{};
    const auto now = surface(byte);
    if (!now) return fail("unknown voice surface");
    want_tag_ = false;
    if (gate_.active && *now == mode_) return {};
    stale_ = gate_.active;
    if (!stale_) mode_ = *now;
    caption_.clear();
    return {};
}

Result<Heard> Worker::decode(std::vector<float> pcm) {
    const auto start = Clock::now();
    pad(pcm);
    auto text = decode_(pcm, lexicon_.hints);
    if (!text) return fail("voice decode failed: {}", text.error().message);
    return Heard{ std::move(*text), static_cast<int64_t>(ms_since(start) * 1000) };
}

Result<> Worker::frame() {
    want_tag_ = focus_;
    sample_ += kFrame;
    const bool captions = mode_ == Mode::captions;
    if (captions && gate_.active && !stale_ && gate_.take.size() + kFrame > kLongest) preview_caption(true);
    const auto edge = gate_.push(frame_, mode_);
    frame_.clear();
    if (!gate_.quiet || stale_ || edge == Gate::Edge::discard) early_.reset();  // The user did not stop yet.

    const bool heard = gate_.voiced >= kMinVoice, live = gate_.active && !stale_;
    const bool early = live && heard && !gate_.overflow && gate_.quiet == kEarly && (mode_ == Mode::board || mode_ == Mode::opencode);
    if (edge == Gate::Edge::start) {
        ++phrase_;
        continuation_ = !captions && sample_ < follow_until_ && mode_ == follow_mode_;
        follow_until_ = 0;
        next_preview_ = captions ? sample_ + kFirstCaption : lexicon_.motions.empty() ? kLongest : kLeadIn + 7'680;
        caption_.clear();
        write("start");
    } else if (early || edge != Gate::Edge::none) {
        const bool decodes = !stale_ && edge != Gate::Edge::discard;
        return captions ? finish_caption(decodes) : finish_command(decodes, early);
    } else if (live && !gate_.quiet) {
        if (captions && heard && sample_ >= next_preview_) preview_caption(false);
        if (mode_ == Mode::board && gate_.take.size() >= next_preview_ && gate_.take.size() <= kLeadIn + 28'800) preview_moves();
    }
    return {};
}

// Shows moves during a long phrase. A preview never runs a command.
void Worker::preview_moves() {
    const auto heard = decode(gate_.take);
    next_preview_    = !heard || heard->us > 95'000 ? kLongest : gate_.take.size() + kMovePreview;
    if (!heard) return;
    const auto steps = lexicon_.plan(mode_, heard->text, continuation_);
    if (!steps.empty() && std::ranges::all_of(steps, &Intent::repeatable)) write("preview", *heard, steps);
}

// Shows the text so far. At the longest take, `cut` starts a new take, and the text before it stays.
void Worker::preview_caption(bool cut) {
    auto heard = decode(gate_.take);
    if (cut) gate_.take.clear();
    next_preview_ = sample_ + caption_interval(heard ? heard->us : 0);
    if (!heard) return;
    heard->text = join_caption(caption_, heard->text);
    if (heard->text.empty()) return;
    if (cut) caption_ = heard->text;
    if (!gate_.quiet) write("suggest", *heard);
}

Result<> Worker::finish_caption(bool heard) {
    const std::string before = std::exchange(caption_, {});
    if (!heard) return write("ignore"), Result<>{};
    auto last = decode(gate_.take);
    if (!last) return std::unexpected(last.error());
    last->text = join_caption(before, last->text);
    return write("final", *last), Result<>{};
}

Result<> Worker::finish_command(bool heard, bool early) {
    if (!heard) return write("ignore"), Result<>{};
    if (!early_) {
        auto first = decode(gate_.take);
        if (!first) return std::unexpected(first.error());
        // A very short word can give no text at all. One slower try helps, but only a direction counts.
        if (mode_ == Mode::board && trim(first->text).empty() && gate_.take.size() <= kLeadIn + 8'000) {
            const auto second = decode(slower(std::span(gate_.take).subspan(kLeadIn / 5)));
            if (!second) return std::unexpected(second.error());
            first->us += second->us;
            const auto direction = intent_of(mode_, second->text).action;
            if (direction >= Action::up && direction <= Action::right) first->text = second->text;
        }
        early_ = std::move(*first);
    }
    const auto        plan = lexicon_.plan(mode_, early_->text, continuation_);
    const std::string text(trim(early_->text));
    if (early) {
        gate_.release = release_after(plan, text);
        // A soft consonant can still follow, so an empty text means nothing here.
        if (text.empty()) return early_.reset(), Result<>{};
        if (focus_ && (plan.empty() || plan[0].repeatable())) write(plan.empty() ? "suggest" : "preview", { text, early_->us }, plan);
        return {};
    }
    std::string_view action = "ignore";
    if (!plan.empty()) {
        action = plan.size() == 1 ? cex::name_of(plan[0].action) : "sequence";
        for (const Intent & step : plan)
            if (step.action == Action::mode) mode_ = step.mode;
        const Intent last = plan.back();
        if (last.repeatable() || last == Mode::board || last == Mode::opencode) follow_mode_ = mode_, follow_until_ = sample_ + kFollow;
    }
    write(action, { mode_ == Mode::standby ? "" : text, early_->us }, action == "sequence" ? plan : std::vector<Intent>{});
    early_.reset();
    return {};
}

int run_voice_pcm(std::string_view name, const LoadOptions & options) {
    const auto say = [](int fd, std::string text) { text += '\n', void(::write(fd, text.data(), text.size())); };
    const auto error = [&](std::string_view text) { return say(2, std::format("error: {}", text)), 1; };
    const auto mode  = name == "focus" ? std::nullopt : parse_name<Mode>(name);
    if (name != "focus" && (!mode || *mode == Mode::captions)) return error("--voice-pcm expects standby, board, dictation, opencode or focus"), 2;

    const auto engine = EngineLibrary::load();
    if (!engine) return error(engine.error().message);
    auto model = (*engine)->open(options);
    if (!model) return error("voice model load failed: " + model.error().message);
    const auto decode = [&](std::span<const float> pcm, const std::vector<std::string> & hints) -> Result<std::string> {
        SpeechOptions o;
        for (const auto & hint : hints) o.vocabulary.push_back({ .text = hint });
        auto t = (*model)->run(pcm, o, {});
        if (!t) return std::unexpected(t.error());
        return std::move(t->text);
    };
    std::vector<float> silence;
    pad(silence);
    if (const auto warm = decode(silence, {}); !warm) return error("voice model warmup failed: " + warm.error().message);

    Worker               worker(mode, decode, [&](std::string_view line) { say(1, std::string(line)); });
    std::vector<uint8_t> buffer(1 << 16);
    for (;;) {
        const ssize_t n = ::read(0, buffer.data(), buffer.size());
        if (n < 0 && errno == EINTR) continue;
        if (n < 0) return error("voice input failed");
        if (n == 0) break;
        if (const auto ok = worker.feed(std::span(buffer).first(static_cast<size_t>(n))); !ok) return error(ok.error().message);
    }
    // The end of the input cancels the present phrase: the start of a sentence is not a command.
    return worker.complete() ? 0 : error("truncated voice input");
}

}  // namespace cex::listen
