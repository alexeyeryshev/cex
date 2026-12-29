#include "onboarding.hpp"

#include "../base/files.hpp"
#include "../ui/window.hpp"
#include "guide.hpp"

namespace cex {
namespace {

// The first two offers, and then the other models on this Mac.
std::vector<guide::Choice> choices(const std::vector<Model> & installed) {
    const std::span            offers = Models::offers().first(2);
    std::vector<guide::Choice> all;
    for (const ModelOffer & o : offers) {
        const auto here = std::ranges::find(installed, o.file, &Model::file);
        all.push_back({ .id = std::string(o.id), .name = std::string(o.name), .path = here == installed.end() ? "" : here->path, .bytes = o.bytes, .multilingual = o.languages.size() != 1 });
    }
    for (const Model & m : installed)
        if (!std::ranges::contains(offers, m.file, &ModelOffer::file)) all.push_back({ .name = m.name, .path = m.path, .bytes = m.bytes });
    return all;
}

}  // namespace

struct Onboarding::Open {
    guide::Flow                 flow;
    guide::Guide                guide{ flow };
    std::unique_ptr<ui::Window> window;
    std::shared_ptr<void>       watch;  // Looks for a new permission.
    std::vector<Subscription>   links;

    explicit Open(guide::Requests requests) : flow(std::move(requests)) {}
    void redraw() {
        if (window) window->redraw();
    }
};

Onboarding::Onboarding(SettingsStore & settings, Models & models, Permissions & permissions, Hooks hooks, std::string file)
    : settings_(settings), models_(models), permissions_(permissions), hooks_(std::move(hooks)), file_(std::move(file)) {}
Onboarding::~Onboarding() = default;

guide::Progress Onboarding::saved() const { return from_json<guide::Progress>(read_file(file_, 4096).value_or("")).value_or(guide::Progress{}); }

bool Onboarding::start(bool first_launch) {
    if (open_) {
        if (open_->window) open_->window->show();
        return true;
    }
    const auto page = guide::opens_at(saved(), first_launch);
    if (page) begin(*page, false);
    return page.has_value();
}
std::string_view Onboarding::open(bool reset) {
    begin(reset ? guide::Page::setup : saved().step.value_or(guide::Page::setup), true);
    return name_of(open_->flow.page());
}

void Onboarding::begin(guide::Page page, bool again) {
    // Each start makes a new guide. An open guide gives its window to the new one.
    if (!open_) opened();
    auto window = open_ ? std::move(open_->window) : nullptr;
    models_.refresh();
    open_    = std::make_unique<Open>(requests());
    Open & o = *open_;
    if (hooks_.window) {
        if (!window) window = std::make_unique<ui::Window>(ui::WindowOptions{ .title = "Cex", .size = guide::kPageSize, .min_size = { 660, 512 } }, [this](ui::Ui & ui) { view(ui); });
        for (Subscription & s : ui::follow_theme(settings_, [w = window.get()](const ui::Theme & t) { w->set_theme(t); })) o.links.push_back(std::move(s));
        o.links.push_back(window->closed.connect([this] { close(); }));
        o.links.push_back(window->key_changed.connect([this] { refresh(); }));
        o.window = std::move(window);
    }
    o.links.push_back(settings_.changed.connect([this](const Settings &) { refresh(); }));
    o.links.push_back(models_.changed.connect([this] { refresh(); }));
    o.links.push_back(permissions_.changed.connect([this](Permission) { refresh(); }));
    o.guide.volume               = [this] { return level_; };
    o.guide.photo                = ui::Image::load(resource_path("icons/onboarding/jay.png"));
    o.flow.world.starts_at_login = hooks_.starts_at_login();
    o.flow.progress              = saved();
    o.flow.still                 = ui::reduce_motion();
    o.flow.seed                  = static_cast<uint64_t>(now_ms());
    refresh();
    o.flow.open(page, again);
    if (o.window) o.window->show();
}
void Onboarding::close(bool settings) {
    if (!open_) return;
    // The view can run now, so it ends after this event.
    on_main([this, old = std::move(open_), settings, alive = alive_.weak()] mutable {
        old.reset();
        ui::drop_drawing_caches();
        if (!alive.expired()) closed(settings);
    });
}
void Onboarding::view(ui::Ui & ui) {
    if (open_) open_->guide.view(ui);
}

void Onboarding::refresh() {
    if (!open_) return;
    const Model * const model = models_.selected();
    const std::string & file  = settings_->model_path;
    const Speech::State state = hooks_.speech();
    guide::World &      world = open_->flow.world;
    using Engine              = guide::World::Engine;
    world.choices       = choices(models_.installed());
    world.in_use        = model ? model->path : "";
    world.engine        = state == Speech::State::ready ? Engine::ready : state == Speech::State::failed ? Engine::failed : Engine::loading;
    world.download      = models_.current();
    world.shortcut      = settings_->hotkey;
    world.grail         = settings_->app_icon == AppIcon::grail;
    world.microphone    = permissions_[Permission::microphone];
    world.accessibility = permissions_[Permission::accessibility];
    world.control       = ControlList::of_macos();
    world.in_front      = !open_->window || open_->window->key();
    if (!file.empty() && file != world.in_use) world.engine = Engine::failed;  // The user chose a file that is no speech model.
    open_->watch = open_->flow.granted() ? nullptr : permissions_.watch();
    open_->redraw();
}

guide::Requests Onboarding::requests() {
    const auto change = [this](const std::function<void(Settings &)> & f) { (void) settings_.update(f); };
    return {
        .download      = [this](const std::string & id) { models_.download(id); },
        .stop_download = [this] { models_.cancel_download(); },
        .use_model     = [=, this](const std::string & path) { path == settings_->model_path ? hooks_.load_model() : change([&](Settings & s) { s.model_path = path; }); },
        // The panel has its own event loop, so it opens after this event.
        .choose_file   = [this] { on_main([this, alive = alive_.weak()] { alive.expired() ? void() : choose_file(); }); },
        .allow         = [this](Permission p) { permissions_.request(p); },
        .allow_again   = [this] { permissions_.request_again(Permission::accessibility); },
        .toggle_login  = [this] { toggle_login(); },
        .use_tap       = [=] { change([](Settings & s) { s.hotkey.press = Press::tap; }); },
        .save          = [this](const guide::Progress & p) { (void) write_file(file_, to_json(p)); },
        .leave         = [this](bool settings) { close(settings); },
    };
}
void Onboarding::choose_file() {
    const auto files = hooks_.choose_files({ .title = "Use a Model File", .types = { "gguf" } });
    if (files.empty() || !open_) return;
    open_->flow.use_file(files[0]);
    open_->redraw();
}
void Onboarding::toggle_login() {
    bool & now = open_->flow.world.starts_at_login;
    now        = !now;
    if (settings_->haptics && open_->window) open_->window->ui().haptic();
    in_background([this, on = now, set = hooks_.set_starts_at_login, alive = alive_.weak()] {
        if (set(on)) return;
        on_main([this, on, alive] {
            if (alive.expired() || !open_) return;
            open_->flow.world.starts_at_login = !on;
            open_->redraw();
        });
    });
}

// --- The practice -----------------------------------------------------------------------------------------------

bool Onboarding::observe(guide::Hearing what, std::string_view text) {
    if (!open_ || open_->flow.page() != guide::Page::practice) return false;
    open_->flow.practice->observe(what, text, open_->flow.now());
    open_->redraw();
    return true;
}
void Onboarding::show(const DictationStatus & s) {
    using Phase = DictationStatus::Phase;
    if (s.phase == Phase::transcribing) observe(guide::Hearing::transcribing);
    if (s.phase == Phase::error) observe(guide::Hearing::failed);
    if (s.phase == Phase::listening) observe(guide::Hearing::started), observe(guide::Hearing::partial, s.live_text);
}
void Onboarding::end(const DictationResult & r) {
    using Outcome = DictationResult::Outcome;
    level_ = 0;
    if (r.outcome == Outcome::nothing) observe(guide::Hearing::discarded);
    if (r.outcome == Outcome::cancelled) observe(guide::Hearing::cancelled);
    if (r.outcome == Outcome::failed) observe(guide::Hearing::failed);
}
bool Onboarding::take_text(const std::string & text) { return observe(guide::Hearing::heard, text); }

}  // namespace cex
