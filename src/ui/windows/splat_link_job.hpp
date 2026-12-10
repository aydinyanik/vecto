#pragma once
#include "image_link_job.hpp"

namespace vecto::ui::windows {
// Decodes a Gaussian Splat capture (.ply, .spz, .splat) or glTF splat primitive reference on the link job's worker (gaussian-splats.md
// 4.3). The first decode fills the authored defaults that depend on the capture: crop
// box and the remembered robust bounds. Throws with a message naming the problem.
[[nodiscard]] PreparedImage prepare_splat_reference(core::ImageIntent, bool accept_changes, std::stop_token);
[[nodiscard]] bool is_splat_file(std::string_view lowercase_extension) noexcept;
}  // namespace vecto::ui::windows
