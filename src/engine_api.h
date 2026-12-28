// C interface of libcexengine.dylib. The main binary loads it only when it needs speech recognition,
// so `cex history` never pays for Metal or Accelerate.
#pragma once
#include <cstddef>
#include <cstdint>

#pragma GCC visibility push(default)
extern "C" {
struct CexEngine;

struct CexTimings {
    double audio_ms;   // audio duration
    double load_ms;    // model load
    double run_ms;     // mel + encoder + decoder
    double encode_ms;  // GPU encoder
    double decode_ms;  // CPU decoder
};

// Loads the model. Returns null and fills `error` on failure.
CexEngine * cex_engine_open(const char * model_path, char * error, size_t error_cap);
void        cex_engine_close(CexEngine * engine);

// Transcribes 16 kHz mono PCM. `text` stays valid until the next call. Returns 0 on success.
int cex_engine_run(CexEngine * engine, const float * pcm, size_t n_samples, const char ** text,
                   CexTimings * timings, char * error, size_t error_cap);

// Cold path: reads the file, prepares the decoder and loads the model at the same time.
// The process must exit after this call; the engine stays allocated on purpose.
int cex_engine_transcribe_file(const char * model_path, const char * audio_path, const char ** text,
                               CexTimings * timings, char * error, size_t error_cap);
}
#pragma GCC visibility pop
