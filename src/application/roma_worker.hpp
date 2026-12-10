#pragma once
// vecto-depth-worker's dense matching mode: RoMa v2 matches every cell of one frame to the
// other and back (protocol: depth_ai_protocol.hpp).
//
// usage: vecto-depth-worker --roma <model.onnx> --runtime <onnxruntime library>
//                           [--provider dml|webgpu|cpu] [--plugin <WebGPU provider library>]
//                           [--no-fusion]
//
// The model's external data file stays beside the .onnx under the name the model refers to.
// dml needs a DirectML build of ONNX Runtime (1.24 or newer) with DirectML.dll beside it;
// --no-fusion turns off DirectML's graph fusion, which halves its memory and doubles its time.
// A failed GPU run reopens the model on the CPU and repeats the pair.
#include <filesystem>
#include <vector>

namespace vecto::application::worker {
// The whole command line, program name first. Returns when Vecto ends the job; throws on failure.
void run_roma(const std::vector<std::filesystem::path>& arguments);
}  // namespace vecto::application::worker
