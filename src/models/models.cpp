#include "models.hpp"

#include "../base/files.hpp"
#include "../base/paths.hpp"
#include "../base/text.hpp"
#include "model_file.hpp"

#include <algorithm>
#include <ranges>

namespace cex {
namespace {

constexpr int64_t kSmallest = 1'000'000;

std::optional<Model> read_model(const std::string & path) {
    const auto info = file_info(real_path(path));
    if (!info || info->folder || info->size < kSmallest) return {};
    const auto  map    = MappedFile::open(path);
    const auto  header = map ? read_model_header(map->bytes()) : ModelHeader{};
    Model       m{ .path = path, .file = file_name(path), .bytes = static_cast<uint64_t>(info->size) };
    const auto  offer  = offer_of(m.file);
    m.name     = !header.name.empty() ? header.name : offer ? std::string(offer->name) : name_from_file(m.file);
    m.family   = family_of(header.architecture, m.file);
    m.streams  = header.streams.value_or(streams_by_name(m.file));
    m.verified = file_exists(receipt_path(path)) || file_exists(receipt_path(folder_of(path) + "/" + model_stem(m.file)));
    return m;
}

// Two versions of a model can have the same name in the header.
void rename_duplicates(std::vector<Model> & models, std::string (*name)(std::string_view file)) {
    std::vector<Model *> twice;
    for (Model & m : models)
        if (std::ranges::count_if(models, [&](const Model & x) { return lower(x.name) == lower(m.name); }) > 1) twice.push_back(&m);
    for (Model * m : twice) m->name = name(m->file);
}

}  // namespace

Models::Places Models::Places::standard() {
    Places p{ .own = data_path("models"), .hex = environment("HEX_APPLICATION_SUPPORT_DIR", support_path("hex")) + "/models" };
    p.offers.assign_range(speech_offers());
    p.offers.push_back(cleanup_offer());
    return p;
}

Models::Models(SettingsStore & settings, Places places) : settings_(settings), places_(std::move(places)), installed_(scan()) {
    on_settings_ = settings_.changed.connect([this](const Settings & before) {
        if (before.model_path == settings_->model_path) return;
        installed_ = scan();
        changed();
    });
}
Models::~Models() = default;

std::vector<Model> Models::scan() const {
    const std::string & chosen = settings_->model_path;
    std::vector<Model>  found;
    const auto          add = [&](const std::string & path) {
        if (std::ranges::contains(found, path, &Model::path)) return;
        if (auto model = read_model(path)) found.push_back(std::move(*model));
    };
    for (const std::string & folder : { places_.own, places_.hex, folder_of(chosen) })
        for (const FileInfo & f : list_folder(folder))
            if (is_speech_file(f.name)) add(folder + "/" + f.name);
    add(chosen);  // The user can select a file with any name.
    rename_duplicates(found, name_from_file);
    rename_duplicates(found, model_stem);
    for (Model & m : found) m.ours = is_ours(m.path);
    std::ranges::stable_sort(found, {}, [&](const Model & m) { return std::pair(m.path != chosen, m.bytes); });
    return found;
}
void Models::refresh() {
    auto now = scan();
    if (std::exchange(installed_, now) != now) changed();
}

const Model * Models::selected() const {
    if (!installed_.empty() && installed_[0].path == settings_->model_path) return &installed_[0];
    for (const auto family : { ModelFamily::parakeet, ModelFamily::cohere })
        if (const auto at = std::ranges::find(installed_, family, &Model::family); at != installed_.end()) return &*at;
    return nullptr;
}
const Model * Models::draft(std::string_view language) const {
    const Model * main = selected();
    if (!main || main->streams) return nullptr;
    const std::string code    = lower_ascii(trim(language));
    const bool        english = code.empty() || code == "auto" || code == "en" || code.starts_with("en-") || code.starts_with("en_");
    const auto        at      = std::ranges::find_if(installed_, [&](const Model & m) { return m.streams && m.family == ModelFamily::parakeet && (english || !only_english(m.file)); });
    return at == installed_.end() ? nullptr : &*at;
}
const Model * Models::find(std::string_view query) const {
    query = trim(query);
    if (query.empty()) return nullptr;
    const auto by = [&](auto test) -> const Model * {
        const auto at = std::ranges::find_if(installed_, test);
        return at == installed_.end() ? nullptr : &*at;
    };
    if (const auto m = by([&](const Model & x) { return equal_ascii(x.path, query) || equal_ascii(x.file, query); })) return m;
    const std::string part = lower(query);
    return by([&](const Model & x) { return lower(x.name).contains(part) || name_of(x.family) == part || lower(x.file).contains(part); });
}

void Models::select(const Model & model) {
    (void) settings_.update([path = model.path](Settings & s) { s.model_path = path; });
}

// The user can put other files into the folder of Cex, and a link can lead to a file of another app.
bool Models::is_ours(const std::string & path) const {
    const auto file = file_info(path), folder = file_info(places_.own);
    return folder_of(path) == places_.own && offer_of(file_name(path)) && file && !file->link && !file->folder && folder && !folder->link;
}
bool Models::can_remove(const Model & m) const {
    const Model * const now     = selected();
    const auto          arrives = [&](const ModelOffer & o) { return o.id == download_->id && equal_ascii(o.file, m.file); };
    return m.ours && !(now && now->path == m.path) && !(job_ && std::ranges::any_of(places_.offers, arrives));
}
Result<> Models::remove(const Model & m, const std::function<Result<>(const std::string &)> & trash) {
    if (!can_remove(m) || !is_ours(m.path)) return fail("Cex cannot delete {}", m.file);
    const auto done = trash(m.path);
    refresh();
    return done;
}

std::string Models::cleanup_folder() const {
    for (const std::string & folder : { places_.own, places_.hex })
        if (file_exists(folder + "/cleanup-v3/runtime.json")) return folder + "/cleanup-v3";
    return {};
}

void Models::download(std::string_view id) {
    if (job_) return;
    const auto offer = std::ranges::find(places_.offers, id, &ModelOffer::id);
    if (offer == places_.offers.end()) return;
    download_ = Download{ .id = std::string(id), .total = offer->bytes };
    job_      = std::make_unique<FileDownload>(
        DownloadRequest{ .url = download_url(*offer, environment("HF_ENDPOINT")), .file = std::string(offer->file), .folder = places_.own, .sha256 = std::string(offer->sha256), .bytes = offer->bytes,
                              .archive = offer->file.ends_with(".zip"), .loopback = places_.loopback },
        [this](Download::Phase phase, uint64_t done) {
            download_->phase = phase;
            download_->done  = done;
            changed();
        },
        [this](Result<> result) {
            job_.reset();
            if (!result) {
                download_->phase = Download::Phase::failed;
                download_->error = result.error().message;
                return changed();
            }
            const std::string ready = download_->id;
            download_.reset();
            installed_ = scan();
            changed();
            downloaded(ready);
        });
    changed();
}
void Models::cancel_download() {
    job_.reset();
    if (std::exchange(download_, {})) changed();
}

}  // namespace cex
