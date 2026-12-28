// Transcribes many files with one loaded model. Reads paths from stdin and prints one JSON line for each.
// CEX_STOCK=1 selects the engine's own mel and decoder, which are the reference.
#include "asr/engine.hpp"
#include "audio/file.hpp"
#include "base/json.hpp"

#include <iostream>
#include <print>

using namespace cex;

int main(int argc, char ** argv) {
    if (argc != 2) return std::println(stderr, "usage: batch MODEL < paths"), 2;
    const auto model = cex_engine_library.open({ .path = argv[1] });
    if (!model) return std::println(stderr, "{}", model.error().message), 1;
    for (std::string path; std::getline(std::cin, path);) {
        const auto pcm = read_audio(path);
        const auto t   = pcm ? (*model)->run(*pcm, {}, {}) : std::unexpected(pcm.error());
        json::Writer w;
        w.open()("path", path)("ok", t.has_value())("text", t ? t->text : t.error().message);
        if (t) w("audio_ms", t->audio_ms)("run_ms", t->run_ms)("encode_ms", t->encode_ms)("decode_ms", t->decode_ms);
        std::println("{}", w.close().text());
    }
}
