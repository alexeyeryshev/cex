#pragma once

namespace cex {
// Starts the Metal device on another thread and lets the weights become resident in the background.
// Call it one time, before the engine loads a model, in a process that exits after one transcription.
void begin_cold_start();
}  // namespace cex
