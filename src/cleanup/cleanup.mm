#include "cleanup.hpp"

#include "../base/apple.h"
#include "../base/log.hpp"
#include "../base/paths.hpp"
#include "decoder.hpp"
#include "tokenizer.hpp"

#import <CoreML/CoreML.h>

namespace cex {

using namespace cleanup;

namespace {

// The model reads one row of tokens. The mask is for rows with a fill at the end, and this row has none.
id<MLFeatureProvider> predict(MLModel * net, std::span<const int32_t> tokens, NSError ** error) {
    std::vector<int32_t> ids(tokens.begin(), tokens.end()), mask(tokens.size(), 1);
    const auto           array = [&](std::vector<int32_t> & values) {
        NSArray * shape = @[ @1, @(values.size()) ], * strides = @[ @(values.size()), @1 ];
        return [[MLMultiArray alloc] initWithDataPointer:values.data() shape:shape dataType:MLMultiArrayDataTypeInt32 strides:strides deallocator:nil error:error];
    };
    MLMultiArray * first = array(ids), * second = array(mask);
    if (!first || !second) return nil;
    const auto inputs = [[MLDictionaryFeatureProvider alloc] initWithDictionary:@{ @"input_ids" : first, @"attention_mask" : second } error:error];
    return inputs ? [net predictionFromFeatures:inputs error:error] : nil;
}

// Copies one output of the model: `N` numbers for each word of the window.
template <size_t N> bool copy(id<MLFeatureProvider> output, NSString * name, std::array<float, N> Scores::* head, const Window & w, std::span<Scores> scores) {
    MLMultiArray * values = [output featureValueForName:name].multiArrayValue;
    if (values.shape.count != 3 || values.shape[1].unsignedIntegerValue < w.tokens.size() || values.shape[2].unsignedIntegerValue != N) return false;
    const auto row = values.strides[1].unsignedIntegerValue, column = values.strides[2].unsignedIntegerValue;
    const auto from = [&]<class T>(const T * numbers) {
        for (size_t i = w.skip; i < w.starts.size(); ++i)
            for (size_t c = 0; c < N; ++c) (scores[w.first_word + i].*head)[c] = static_cast<float>(numbers[w.starts[i] * row + c * column]);
    };
    const auto   type = values.dataType;
    __block bool ok   = true;
    [values getBytesWithHandler:^(const void * bytes, NSInteger) {
        if (type == MLMultiArrayDataTypeFloat32) from(static_cast<const float *>(bytes));
        else if (type == MLMultiArrayDataTypeFloat16) from(static_cast<const _Float16 *>(bytes));
        else ok = false;
    }];
    return ok;
}

Result<> read_scores(MLModel * net, const Window & w, std::span<Scores> scores) {
    @autoreleasepool {
        NSError *  error  = nil;
        const auto output = predict(net, w.tokens, &error);
        if (!output) return fail("{}", str(error));
        const bool ok = copy(output, @"action_logits", &Scores::edit, w, scores) && copy(output, @"left_punct_proj", &Scores::left, w, scores) &&
                        copy(output, @"right_punct_proj", &Scores::right, w, scores) && copy(output, @"case_logits", &Scores::letter_case, w, scores) &&
                        copy(output, @"span_logits", &Scores::spoken, w, scores);
        return ok ? Result<>() : fail("the model has an unknown output");
    }
}

// The folder has a compiled model, or a package that needs to be compiled one time.
Result<MLModel *> open_net(const std::string & folder) {
    NSError *  error   = nil;
    const auto options = [MLModelConfiguration new];
    options.computeUnits = MLComputeUnitsCPUOnly;  // The Neural Engine needs seconds to load, and it is slower for this small model.
    const auto open = [&](const std::string & path) { return [MLModel modelWithContentsOfURL:ns_url(path) configuration:options error:&error]; };
    for (const FileInfo & f : list_folder(folder))
        if (f.folder && f.name.starts_with("CleanupTaggerV3") && f.name.ends_with(".mlmodelc"))
            if (MLModel * net = open(folder + "/" + f.name)) return net;

    const auto package = folder + "/CleanupTaggerV3.mlpackage", cache = data_path("cache");
    const auto manifest = read_file(package + "/Manifest.json", 1 << 20);
    if (!manifest) return std::unexpected(manifest.error());
    const auto compiled = std::format("{}/CleanupTaggerV3-{}.mlmodelc", cache, sha256(*manifest).substr(0, 16));
    if (MLModel * net = file_exists(compiled) ? open(compiled) : nil) return net;
    NSURL * fresh = [MLModel compileModelAtURL:ns_url(package) error:&error];
    if (!fresh) return fail("{}", str(error));
    if (const auto ready = make_folders(cache); !ready) return std::unexpected(ready.error());
    for (const FileInfo & old : list_folder(cache))
        if (old.name.starts_with("CleanupTaggerV3-")) (void) remove_tree(cache + "/" + old.name);
    if (![NSFileManager.defaultManager moveItemAtURL:fresh toURL:ns_url(compiled) error:&error]) return fail("{}", str(error));
    MLModel * net = open(compiled);
    return net ? Result<MLModel *>(net) : fail("{}", str(error));
}

std::chrono::milliseconds time_limit(size_t windows) { return std::chrono::milliseconds(std::min<size_t>(100 + 250 * windows, 1000)); }

}  // namespace

struct Cleanup::Model {
    MLModel * net;
    Tokenizer tokenizer;
    Decoder   decoder;

    static Result<std::shared_ptr<const Model>> load(const std::string & folder) {
        @autoreleasepool {
            const auto config = read_file(folder + "/runtime.json", 1 << 20);
            if (!config) return std::unexpected(config.error());
            auto decoder = Decoder::parse(*config);
            if (!decoder) return std::unexpected(decoder.error());
            auto tokenizer = Tokenizer::open(folder + "/tokenizer.json", data_path("cache/cleanup-tokenizer"));
            if (!tokenizer) return std::unexpected(tokenizer.error());
            const auto net = open_net(folder);
            if (!net) return std::unexpected(net.error());
            // The first run takes longer, and it shows if the model has all outputs.
            std::array<Scores, 1> scores;
            if (const auto works = read_scores(*net, { .first_word = 0, .skip = 0, .tokens = { 1, 1 }, .starts = { 1 } }, scores); !works) return std::unexpected(works.error());
            return std::make_shared<const Model>(*net, std::move(*tokenizer), std::move(*decoder));
        }
    }

    // Tells the model the style and the speech model. Null if the tokenizer does not have these tokens.
    [[nodiscard]] std::optional<std::vector<int32_t>> prefix(const Options & options) const {
        if (!decoder.has_prefix) return std::vector<int32_t>();
        const auto family = tokenizer.find(options.family == ModelFamily::qwen ? "<asr:qwen3>" : "<asr:parakeet>");
        const auto style  = tokenizer.find(options.style == Style::casual ? "<style:casual>" : "<style:prose>");
        return family && style ? std::optional(std::vector{ *family, *style }) : std::nullopt;
    }
};

Cleanup::Cleanup() : queue_("local.cex.cleanup", Qos::interactive) {}
Cleanup::~Cleanup() = default;

void Cleanup::load(const std::string & folder) {
    if (folder == folder_) return;
    folder_ = folder;
    if (std::exchange(model_, nullptr)) changed();
    if (folder.empty()) return;
    in_background([this, folder, alive = alive_.weak()] {
        auto loaded = Model::load(folder);
        if (!loaded) log("cannot load the clean-up model: {}", loaded.error().message);
        on_main([this, folder, alive, model = loaded.value_or(nullptr)] {
            if (alive.expired() || folder != folder_) return;
            model_ = model;
            if (!model) folder_.clear();
            changed();
        });
    }, Qos::utility);
}

void Cleanup::warm() {
    if (model_) queue_.run([model = model_] { @autoreleasepool { predict(model->net, std::array{ 1 }, nil); } });
}

Task<std::string> Cleanup::run(std::string text, Options options, std::stop_token stop) {
    if (!model_ || options.style == Style::verbatim) co_return text;
    // One text on its way through the model. The atoms point into the text, so everything stays in one place.
    struct Work {
        std::shared_ptr<const Model> model;
        std::string                  text;
        std::string_view             space;  // At the start of the text.
        std::vector<Atom>            atoms;
        std::vector<Window>          windows;
    };
    const auto work   = std::make_shared<Work>(model_, std::move(text));
    const auto body   = trim_start(work->text, is_space);
    const auto prefix = model_->prefix(options);
    work->space       = std::string_view(work->text).substr(0, work->text.size() - body.size());
    work->atoms       = split_atoms(body);
    if (work->atoms.empty() || !prefix) co_return work->text;
    work->windows = model_->tokenizer.windows(work->atoms, *prefix, model_->decoder.max_tokens);

    const Later<std::string> answer;
    const auto               limit   = time_limit(work->windows.size());
    const auto               timeout = Timer::once(limit, [answer, work] { answer.set(work->text); });
    const std::stop_callback on_stop(stop, [answer, work] { answer.send(work->text); });
    queue_.run([work, answer, stop, family = options.family, end = Clock::now() + limit] {
        std::vector<Scores> scores(work->atoms.size());
        for (const Window & w : work->windows) {
            if (stop.stop_requested() || Clock::now() > end) return;  // The caller has the text already.
            if (const auto done = read_scores(work->model->net, w, scores); !done) {
                log("the clean-up failed: {}", done.error().message);
                return answer.send(work->text);
            }
        }
        answer.send(std::string(work->space) + work->model->decoder.decode(work->atoms, scores, family));
    });
    co_return co_await answer;
}

}  // namespace cex
