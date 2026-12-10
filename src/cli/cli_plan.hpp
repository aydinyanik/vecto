#pragma once
#include "cli_options.hpp"
#include "vecto/core/document_view_settings.hpp"

namespace vecto::core { class Document; }
namespace vecto::cli {
struct RenderTarget final {
  core::Uuid artboard, setting;
  std::string artboard_name, setting_name;
  core::ArtboardRenderValues values;
  core::RenderRequestSettings request;
  std::int32_t start{}, end{}, step{1};
  unsigned samples{};
  std::uint32_t width{}, height{};
  bool numbered{};
  // A channel render of the artboard's Material (procedural-materials.md 11); empty otherwise.
  std::string channel;
  bool channel_data{};
  std::filesystem::path prefix;
  std::vector<std::filesystem::path> destinations;
};
struct RenderPlan final {
  std::filesystem::path document;
  // The file's canvas transparency background: video's matte for transparent artboards.
  core::TransparencyBackground transparency_background{core::TransparencyBackground::checkerboard_dark};
  std::vector<RenderTarget> targets;
  unsigned samples{};
};
// Metadata-only planning, including path/option validation. Never evaluates artwork.
[[nodiscard]] RenderPlan plan_render(const core::Document&,const Options&,
    const std::filesystem::path& working_directory=std::filesystem::current_path());
}
