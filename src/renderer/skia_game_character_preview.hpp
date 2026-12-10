#pragma once
// GAME-041: the renderer adapter of the Export Game Character window's Game Preview. It draws the
// runtime core's buffers (vertices, indices, draw items over the atlas pages) with Skia, as a game
// engine would, or Vecto's own evaluated picture of the same frame, and the drift heat over the game's
// picture. Its input is plain data: Skia stays inside this adapter (AGENTS.md constraint 2).
#include "skia_scene_draw.hpp"

#include <cstdint>
#include <memory>
#include <vector>

namespace vecto::renderer {

// The atlas pages as images, made once per exported character and kept across frames.
class GameCharacterAtlasImages final {
 public:
  struct Page final {
    std::uint32_t width{}, height{};
    std::shared_ptr<const std::vector<std::uint8_t>> rgba8;  // top-down
  };
  GameCharacterAtlasImages(const std::vector<Page>& pages, bool premultiplied);
  ~GameCharacterAtlasImages();
  GameCharacterAtlasImages(const GameCharacterAtlasImages&) = delete;
  GameCharacterAtlasImages& operator=(const GameCharacterAtlasImages&) = delete;

 private:
  friend class GameCharacterPreviewFrame;
  struct Impl;
  std::unique_ptr<Impl> impl_;
};

struct GameCharacterPreviewDrawItem final {
  std::uint32_t page{}, blend{}, first_index{}, index_count{};  // blend: the runtime's BlendMode value
};

struct GameCharacterPreviewInput final {
  // The game's picture: the runtime's output in character space.
  std::shared_ptr<const GameCharacterAtlasImages> atlas;
  std::vector<float> vertices;  // x, y, u, v, r, g, b, a per vertex (page UV, straight tint)
  std::vector<std::uint32_t> indices;
  std::vector<GameCharacterPreviewDrawItem> draws;
  // Vecto's picture of the same frame (world space), drawn instead when `show_vecto` is set.
  bool show_vecto{};
  std::shared_ptr<const core::EvaluatedScene> vecto_scene;
  core::AffineTransform world_to_character{};
  // The drift heat on the game's picture: per vertex (negative: not compared), up to `tolerance`;
  // above it a solid dot with a ring, and `worst_label` beside the vertex `worst`.
  bool show_drift{};
  std::vector<float> drift;
  double tolerance{1};
  std::int64_t worst{-1};
  std::shared_ptr<const OverlayLabelImage> worst_label;
  // The view's tag ("Game · frame 14 of walk"), drawn at the top-left corner.
  std::shared_ptr<const OverlayLabelImage> tag;
  // Interface colours (sRGB), from the theme: never artwork colours.
  core::Color workspace, accent, bright;
  // Character space to logical view pixels: view = scale * character + offset.
  double scale{1};
  core::Point offset{};
};

// Draws `input` on the CPU into `width` x `height` device pixels: the working (linear) picture, then
// converted to sRGB for display. Returns premultiplied BGRA (Qt's ARGB32_Premultiplied), top-down; empty
// when the size is empty. CPU raster: nothing is read back from the GPU. The Export Game Character window
// is a translucent frameless dialog, so a native GPU canvas cannot present inside it.
[[nodiscard]] std::vector<std::uint8_t> render_game_character_preview(const GameCharacterPreviewInput& input,
                                                                      std::uint32_t width, std::uint32_t height,
                                                                      double device_scale);

// PREVIEW-POLISH: the view's navigation buttons (the 3D views' Dolly and Pan buttons, drawn by the
// shared canvas chrome without the orientation axes), `active` lit, in the interface `palette`, on
// a transparent `width` x `height` device-pixel picture: premultiplied BGRA, top-down.
[[nodiscard]] std::vector<std::uint8_t> render_game_character_preview_buttons(const core::ViewOrientationGizmo& buttons,
                                                                              core::SpatialViewControl active,
                                                                              const CanvasBackgroundPalette& palette,
                                                                              std::uint32_t width, std::uint32_t height,
                                                                              double device_scale);

}  // namespace vecto::renderer
