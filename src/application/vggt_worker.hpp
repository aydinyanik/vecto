#pragma once
// vecto-depth-worker's multi-view depth mode: VGGT reads a window of frames together and
// returns each frame's depth, confidence and camera (protocol: depth_ai_protocol.hpp).
//
// usage: vecto-depth-worker --vggt <model.onnx> --runtime <onnxruntime library>
//                           [--provider dml|webgpu|cpu] [--plugin <WebGPU provider library>]
//
// dml needs a DirectML build of ONNX Runtime (1.24 or newer) with DirectML.dll beside it.
// A failed GPU run reopens the model on the CPU and repeats the window.
#include <filesystem>
#include <vector>

namespace vecto::application::worker {
// The whole command line, program name first. Returns when Vecto ends the job; throws on failure.
void run_vggt(const std::vector<std::filesystem::path>& arguments);
}  // namespace vecto::application::worker
