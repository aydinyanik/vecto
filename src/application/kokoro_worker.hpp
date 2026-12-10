#pragma once
// vecto-depth-worker's speech mode: Kokoro (82M) text-to-speech on the CPU, one phrase of
// phoneme ids at a time (protocol: depth_ai_protocol.hpp).
//
// usage: vecto-depth-worker --kokoro <model.onnx> --runtime <onnxruntime library>
#include <filesystem>
#include <vector>

namespace vecto::application::worker {
// The whole command line, program name first. Returns when Vecto ends the job; throws on failure.
void run_kokoro(const std::vector<std::filesystem::path>& arguments);
}  // namespace vecto::application::worker
