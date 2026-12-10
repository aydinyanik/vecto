#pragma once
#include "film_mapping.hpp"
#include "vecto/core/layer_3d_scene.hpp"

namespace vecto::solid {
struct LayerRenderKey final {
  std::uint64_t session{};
  core::Layer3DKey layer;
  friend bool operator==(const LayerRenderKey&, const LayerRenderKey&) = default;
};
struct RenderSceneKey final {
  LayerRenderKey layer;
  std::uint64_t generation{}, retirement{};
  friend bool operator==(const RenderSceneKey&, const RenderSceneKey&) = default;
};
struct RenderFilmKey final {
  RenderSceneKey scene;
  core::Layer3DRegionKey region;
  std::uint64_t epoch{};
  friend bool operator==(const RenderFilmKey&, const RenderFilmKey&) = default;
};
struct LayerBodyDependency final {
  RenderSceneKey scene;
  std::uint64_t film_epoch{}, composition{}, presentation{};
  friend bool operator==(const LayerBodyDependency&, const LayerBodyDependency&) = default;
};
struct CompositionDependencies final {
  std::uint64_t program{}, artwork{}, prefix{};
  std::vector<LayerBodyDependency> children;
  friend bool operator==(const CompositionDependencies&, const CompositionDependencies&) = default;
};
struct LayerRenderIdentity final {
  RenderFilmKey film;
  FilmMapping mapping;
  CompositionDependencies composition;
  friend bool operator==(const LayerRenderIdentity&, const LayerRenderIdentity&) = default;
};
struct LayerRenderKeyHash final {
  [[nodiscard]] std::size_t operator()(const LayerRenderKey&) const noexcept;
};
struct RenderSceneKeyHash final {
  [[nodiscard]] std::size_t operator()(const RenderSceneKey&) const noexcept;
};
struct RenderFilmKeyHash final {
  [[nodiscard]] std::size_t operator()(const RenderFilmKey&) const noexcept;
};
}  // namespace vecto::solid
