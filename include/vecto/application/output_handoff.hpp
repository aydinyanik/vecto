#pragma once
// Handoff output (docs/features/painting-and-animation.md Stage 12d): per-layer image
// sequences and per-cel images, rendered by the ordinary output queue.
#include "vecto/application/output_batch.hpp"

#include <filesystem>
#include <string>
#include <vector>

namespace vecto::application {

// Hides everything on the snapshot's board except `layer` (and its ancestors), dropping
// the visibility keys of what it hides, on a transparent background with PNG delivery.
void solo_output_layer(OutputSnapshot&, const core::Uuid& layer);
// One PNG sequence per layer over `range` into `folder`: <board>_<layer>_####.png.
[[nodiscard]] OutputBatch make_layer_sequences(const OutputSnapshot&, const std::vector<core::Uuid>& layers,
                                               OutputFrameRange range, const std::filesystem::path& folder);
// Each exposed drawing of each Drawing Layer once, alone, at its first exposure:
// <layer>_<drawing>.png (drawing labels as the exposure sheet writes them).
[[nodiscard]] OutputBatch make_cel_images(const OutputSnapshot&, const std::vector<core::Uuid>& layers,
                                          const std::filesystem::path& folder);
// A file name part without path separators or reserved characters.
[[nodiscard]] std::string output_name_part(std::string_view text);

}  // namespace vecto::application
