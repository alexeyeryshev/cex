// The recordings of the dictations: files with the name "rec-ID.wav" in one folder. ID is the id of the history entry.
//
//     save_recording(folder, id, pcm);
//     store.forget_recordings(trim_recordings(folder));   // After each 16th recording.
//
// These functions touch only files with such a name, directly in the folder. They read and write files, so call them on
// another thread than the main thread.
#pragma once
#include "file.hpp"

namespace cex {

inline constexpr uint64_t kMaxRecordings = 512ull << 20;  // Bytes, for all files.

std::string        recording_name(int64_t id);
constexpr uint64_t recording_bytes(size_t samples) { return 44 + samples * 2; }  // The size of the file: 16 bits for each sample.
// Returns the size of the file.
Result<uint64_t> save_recording(const std::string & folder, int64_t id, std::span<const float> samples, int rate = kSampleRate);
// Deletes the oldest recordings until the others fit. Returns the names of the deleted files.
std::vector<std::string> trim_recordings(const std::string & folder, uint64_t max_bytes = kMaxRecordings);

}  // namespace cex
