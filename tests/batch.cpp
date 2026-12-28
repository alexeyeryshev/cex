// Transcribes many files with one loaded model. Reads paths from stdin and prints one JSON line for each.
// CEX_STOCK=1 selects the engine's own mel and decoder, which are the reference.
#include "../src/engine/audio_file.hpp"
#include "../src/engine_api.h"
#include "../src/json.hpp"

#include <iostream>
#include <print>

int main(int argc, char ** argv) {
    if (argc != 2) return std::println(stderr, "usage: batch MODEL < paths"), 2;
    char        error[512] = "";
    CexEngine * engine     = cex_engine_open(argv[1], error, sizeof error);
    if (!engine) return std::println(stderr, "{}", error), 1;
    for (std::string path; std::getline(std::cin, path);) {
        const auto   pcm  = cex::read_audio(path.c_str());
        const char * text = "";
        CexTimings   t{};
        const bool   ok = pcm && cex_engine_run(engine, pcm->data(), pcm->size(), &text, &t, error, sizeof error) == 0;
        std::println(R"({{"path":{},"ok":{},"text":{},"audio_ms":{:.0f},"run_ms":{:.3f},"encode_ms":{:.3f},"decode_ms":{:.3f}}})",
                     cex::json::quote(path), ok, cex::json::quote(ok ? text : pcm ? error : pcm.error().c_str()), t.audio_ms, t.run_ms, t.encode_ms, t.decode_ms);
    }
    cex_engine_close(engine);
}
