#pragma once
// Chunked keyframe reconstruction (motion-tracking.md 11.3). One incremental reconstruction stops
// where its next keyframe cannot be registered (the dune shot: the drone crossing a ridge, then the
// oasis flyover; frames 680-1170 alone stopped at 762). The keyframes it left are reconstructed as
// chunks of their own, each from its own initial pair with the main reconstruction's lens, and joined
// to it by the similarity transform its shared landmarks and cameras agree on (robust Sim(3)), then
// adjusted together. A chunk that shares too little to be joined is left out.
#include "camera_solve_incremental.hpp"
#include <cstddef>
#include <cstdint>
#include <stop_token>
#include <vector>

namespace vecto::motion_analysis {
struct ChunkReport final {
  std::size_t chunks{};     // chunks reconstructed
  std::size_t joined{};     // chunks joined to the main reconstruction
  std::size_t keyframes{};  // keyframes they added
};

// Extends `rec` (a solved keyframe reconstruction over `keyframes`) with chunks of the keyframes it did
// not register. The lens stays as `rec` has it; `options` releases intrinsics in the joint adjustment.
ChunkReport extend_with_chunks(Reconstruction& rec, const SolveData& data, const std::vector<std::uint32_t>& keyframes,
                               const GrowOptions& options, std::stop_token stop, bool trace);
}  // namespace vecto::motion_analysis
