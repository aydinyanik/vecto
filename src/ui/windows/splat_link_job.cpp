#include "splat_link_job.hpp"

#include "vecto/core/gaussian_splat_source.hpp"
#include "vecto/core/references.hpp"

#include <cctype>
#include <stdexcept>
#include <string>

namespace vecto::ui::windows {

bool is_splat_file(std::string_view lowercase_extension) noexcept {
  return core::is_gaussian_splat_extension(lowercase_extension);
}

PreparedImage prepare_splat_reference(core::ImageIntent intent, bool accept_changes, std::stop_token stop) {
  // Shared by every splat link job and the revisions history retains. A 6M-splat SH
  // degree 3 capture decodes to about 0.8 GB; refusal leaves accepted data in use.
  static const core::ResourceBudget source_budget{4ULL << 30};
  // A glTF reference's splat object is created before its first decode (splat_count 0).
  const bool initial = !intent.splat || intent.splat->splat_count == 0;
  // The placeholder digest marks a glTF reference's splat object awaiting its reference's file.
  const bool pending = intent.digest == std::string(64, '0');
  const auto path = core::reference_file_path(intent.locator);
  auto extension = path.extension().string();
  for (auto& c : extension) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  if (intent.splat && intent.splat->gltf_mesh >= 0 && extension != ".gltf" && extension != ".glb") {
    throw std::runtime_error("This Gaussian Splat belongs to a glTF reference; relink the reference instead");
  }
  auto source = intent.splat && intent.splat->gltf_mesh >= 0
      ? core::load_gaussian_splat_gltf(path, static_cast<std::size_t>(intent.splat->gltf_mesh),
                                       static_cast<std::size_t>(intent.splat->gltf_primitive), source_budget, stop)
      : core::load_gaussian_splat(path, source_budget, stop);
  if (!initial && !pending && !accept_changes && !intent.digest.empty() && intent.digest != source->fingerprint) {
    throw std::runtime_error("Changed Gaussian Splat capture; use Update or Relink to accept it");
  }
  if (stop.stop_requested()) throw core::GaussianSplatCancelled{};

  // A glTF reference's splat object arrives with its binding; keep it.
  if (!intent.splat) intent.splat.emplace();
  auto& settings = *intent.splat;
  for (std::size_t axis = 0; axis < 3; ++axis) {
    settings.robust_minimum[axis] = source->robust.minimum[axis];
    settings.robust_maximum[axis] = source->robust.maximum[axis];
  }
  settings.splat_count = source->count;
  settings.sh_degree = source->sh_degree;
  settings.lobes = source->lobes;
  settings.antialiased = source->antialiased;
  if (initial) {
    // The crop box starts on the robust bounds (3.2), so turning Crop on removes
    // only floaters.
    for (std::size_t axis = 0; axis < 3; ++axis) {
      settings.crop_center[axis] = 0.5 * (settings.robust_minimum[axis] + settings.robust_maximum[axis]);
      settings.crop_size[axis] = settings.robust_maximum[axis] - settings.robust_minimum[axis];
    }
    intent.width = 1920;
    intent.height = 1080;
  }
  intent.video.reset();
  intent.video_source.reset();
  intent.original.reset();
  intent.gltf.reset();
  intent.gltf_source.reset();
  intent.streamed = false;
  intent.digest = source->fingerprint;
  // What Input Color Space: Automatic resolves to (5.4): only glTF records a colour space.
  intent.interpretation = source->color_space == core::GaussianSplatColorSpace::linear
      ? "Gaussian Splat: display-referred Linear sRGB (from the glTF file)"
      : source->color_space == core::GaussianSplatColorSpace::srgb
      ? "Gaussian Splat: display-referred sRGB (from the glTF file)"
      : "Gaussian Splat: Assumed sRGB (the file records no colour space)";
  intent.splat_source = std::move(source);
  if (intent.asset.empty()) intent.asset = core::make_uuid_v7();

  auto pixels = std::make_shared<core::ImagePixels>();
  pixels->interpretation = intent.interpretation;
  return {std::move(intent), std::move(pixels)};
}

}  // namespace vecto::ui::windows
