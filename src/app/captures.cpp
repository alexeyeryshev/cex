// Pictures and movies of the screen, and their way to an editor.
#include "app.hpp"

#include "../annotate/folder.hpp"

namespace cex {

// What the paste picker shows next to the dictations, and where a selected item goes.
PastePicker::Hooks App::picker_hooks() {
    return { .captures =
                 [this] {
                     std::vector<PickItem> out;
                     for (const Capture & c : captures_.store.list()) out.push_back(PickItem::file(c.path, c.detail, c.modified_ms));
                     for (const auto & f : annotate::find_annotations(annotate_folder())) out.push_back(PickItem::annotation(f.dir, f.summary, f.destination, f.duration_ms, f.created_ms));
                     return out;
                 },
             .paste_text = [this](std::string text, const AppInfo & to) { paster_.paste({ .text = std::move(text), .app = to.bundle_id }); },
             .paste_file = [this](std::string path, const AppInfo & to) { paster_.paste({ .file = std::move(path), .app = to.bundle_id }); } };
}

Annotate::Parts App::annotate_parts() {
    return { .settings      = settings_,
             .speech        = speech_,
             .router        = router_,
             .screen        = screen_,
             .folder        = [this] { return annotate_folder(); },
             .listen        = [this](auto f) { return listen(std::move(f)); },
             .use_model     = [this] { return keeper_.use(); },
             .options       = [this] { return keeper_.options(); },
             .allowed       = [this] { return captures_.allowed(); },
             .ask           = [this] { captures_.request_permission(); },
             .other_capture = [this] { return captures_.phase() != Captures::Phase::idle || recording_.state() != RecordingSession::State::idle; } };
}

// For the Captures page.
std::vector<Capture> App::annotations() const {
    std::vector<Capture> out;
    for (const auto & f : annotate::find_annotations(annotate_folder()))
        out.push_back({ .kind = CaptureKind::annotation, .path = f.dir, .title = !trim(f.summary).empty() ? f.summary : !f.id.empty() ? f.id : "Annotation",
                        .detail = f.duration_ms > 0 ? duration_label(f.duration_ms) : f.destination, .modified_ms = f.created_ms });
    return out;
}

// The user picks a session for an annotation in the list.
void App::pick_session(const std::string & annotation) {
    const auto package = annotate::read_folder(annotation);
    router_picker_.open(annotation, package ? annotate::context_of(package->annotation.target, router_.home()) : router::Context{});
}

void App::connect_captures() {
    auto & hooks            = captures_.hooks;
    hooks.recording         = [this] { return recording_.state() != RecordingSession::State::idle; };
    hooks.stop_recording    = [this] { return recording_.stop(); };
    hooks.record            = [this](const Selection & s) { recording_.start({ s.target.display, s.target.window, s.target.area }, s.mic, s.system_audio); };
    hooks.edit_video        = [this](const std::string & path) {
        if (!movie_editor_.open(path)) reveal_file(path);
    };
    hooks.annotating        = [this] { return annotate_.phase() != Annotate::Phase::idle; };
    hooks.annotate          = [this] { annotate_.toggle(); };
    hooks.annotations       = [this] { return annotations(); };
    hooks.deliver           = [this](const Capture & c) { pick_session(c.path); };
    hooks.auto_delivery     = [this] { return router_.automatic(); };
    hooks.set_auto_delivery = [this](bool on) { captures_.note(router_.set_automatic(on)); };
    hooks.failed_deliveries = [this] { return int(router_.state().retries().size()); };
    hooks.retry_deliveries  = [this] { start(retry_deliveries()); };

    when(captures_.note, [this](const std::string & text) { window_.say(text); });
    when(recording_.saved, [this](const RecordedMovie & m) { captures_.add({ m.path, CaptureKind::recording }); });
    when(recording_.failed, [this](const std::string & why) { captures_.toast.error(why); });
    when(recording_.changed, [this] { captures_.changed(), updater_.work_ended(); });
    when(annotate_.changed, [this] { captures_.changed(), updater_.work_ended(); });
    when(annotate_.saved, [this](const std::string &) { captures_.changed(); });
    when(annotate_.note, [this](const std::string & text) { captures_.note(text); });
    when(router_.changed, [this] { window_.refresh(); });
    when(router_picker_.changed, [this] { window_.refresh(); });
    when(router_picker_.note, [this](const std::string & text) { captures_.note(text); });
}

Task<> App::retry_deliveries() {
    const auto note = co_await router_.retry_all();
    captures_.note(note);
}

}  // namespace cex
