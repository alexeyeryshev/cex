#include "model_keeper.hpp"

#include "../base/files.hpp"
#include "../text/vocabulary.hpp"

namespace cex {

void ModelKeeper::start() {
    on_settings_ = settings_.changed.connect([this](const Settings &) { update(); });
    on_models_   = models_.changed.connect([this] { update(); });
    update();
}

bool ModelKeeper::needs_words(bool hands_free) const {
    const Settings & s    = *settings_;
    const Model *    main = models_.selected();
    // The stop phrase is a live word too.
    return main && ((s.hud_visible && s.live_preview.value_or(main->streams)) || (s.stop_phrase_enabled && hands_free));
}
Speech * ModelKeeper::live(bool hands_free) {
    if (!needs_words(hands_free)) return nullptr;
    return models_.selected()->streams ? &speech_ : draft_wanted_.path.empty() ? nullptr : &draft_;
}
std::string ModelKeeper::file() const { return file_name(speech_.model().path.empty() ? speech_.next().path : speech_.model().path); }
SpeechOptions ModelKeeper::options(std::string_view language) const {
    const Settings & s = *settings_;
    return { .language = speech_language(file(), language.empty() ? s.model_lang : language), .vocabulary = speech_vocabulary(s) };
}

std::string ModelKeeper::draft_language(std::string_view language) const {
    return speech_language(file_name(draft_wanted_.path), shown_language(file(), language.empty() ? settings_->model_lang : language));
}

// Many changes are not about the models, and a model that did not start must not start again and again.
void ModelKeeper::update() {
    const Settings & s       = *settings_;
    const auto       options = [&](const Model * m) {
        return m ? LoadOptions{ .path = m->path, .gpu = s.compute_device != Device::cpu, .fallback = s.compute_device == Device::automatic } : LoadOptions{};
    };
    const Model * main       = models_.selected();
    const auto    main_model = options(main), draft_model = options(needs_words(true) ? models_.draft(shown_language(main->file, s.model_lang)) : nullptr);
    if (main_model != main_wanted_ || draft_model != draft_wanted_) {
        main_wanted_  = main_model;
        draft_wanted_ = draft_model;
        load();
    }
    cleanup_.load(s.cleanup_enabled ? models_.cleanup_folder() : "");
    if (use_.expired()) rest_later();
}
void ModelKeeper::load() {
    const auto put = [](Speech & speech, const LoadOptions & model) { model.path.empty() ? speech.unload() : speech.load(model); };
    resting_ = false;
    put(speech_, main_wanted_);
    put(draft_, draft_wanted_);
}

std::shared_ptr<void> ModelKeeper::use() {
    if (auto now = use_.lock()) return now;
    idle_.stop();
    if (resting_ || speech_.state() == Speech::State::failed) load();
    std::shared_ptr<void> use(this, [this, w = alive_.weak()](void *) {
        if (!w.expired()) rest_later();
    });
    use_ = use;
    return use;
}
void ModelKeeper::rest_later() {
    idle_.stop();
    if (!settings_->unload_idle || resting_ || main_wanted_.path.empty()) return;
    idle_ = Timer::once(std::chrono::minutes(settings_->unload_idle_minutes), [this] {
        resting_ = true;  // The signals of `unload` tell the app about it.
        speech_.unload();
        draft_.unload();
    }, 30s);
}

}  // namespace cex
