#pragma once
// vecto-depth-worker's feature matching mode: ALIKED keypoints and descriptors for one frame,
// LightGlue matches between two keypoint sets (protocol: depth_ai_protocol.hpp).
//
// usage: vecto-depth-worker --aliked <extractor.onnx> --lightglue <matcher.onnx>
//                           --runtime <onnxruntime library> [--provider dml|webgpu|cpu]
//                           [--plugin <WebGPU provider library>]
//
// ALIKED always runs on the CPU: DirectML rejects its graph (a Concat fails, and with the graph
// optimisations off the session crashes). The provider applies to LightGlue; a failed GPU run
// reopens LightGlue on the CPU and repeats the pair.
#include <filesystem>
#include <vector>

namespace vecto::application::worker {
// The whole command line, program name first. Returns when Vecto ends the job; throws on failure.
void run_aliked(const std::vector<std::filesystem::path>& arguments);
}  // namespace vecto::application::worker
