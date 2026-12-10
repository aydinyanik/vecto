#pragma once
#include "vecto/core/document.hpp"
#include <functional>
#include <memory>
#include <stop_token>

namespace vecto::core {
struct PhysicsBakeOptions final {
  std::int32_t first{}, last{599};
  bool replace_existing{};
};
struct PhysicsBakePreview final {
  std::vector<Uuid> owners;
  std::vector<std::string> conflicts;
  std::size_t selected{}, keys{}, replaced_keys{}, disabled_tracks{};
  std::string error;
};
struct PhysicsBakeMetrics final {
  double sampling_ms{}, installation_ms{};
  double sampled_position_error{}, sampled_angle_error{};
  double midpoint_position_error{}, midpoint_angle_error{};
  std::uint64_t physics_bytes{}, key_bytes{};
};
struct PhysicsBakeResult final {
  std::shared_ptr<const Document> source;
  std::optional<Document> candidate;
  PhysicsBakeMetrics metrics;
  std::string error;
  bool cancelled{};
};
[[nodiscard]] PhysicsBakePreview preview_physics_bake(const Document&,
    const std::vector<Uuid>& selection, const PhysicsBakeOptions&);
// progress receives completed/total half-frame samples; never touches UI or intent.
[[nodiscard]] PhysicsBakeResult prepare_physics_bake(std::shared_ptr<const Document>,
    const std::vector<Uuid>& selection, const PhysicsBakeOptions&, std::stop_token = {},
    const std::function<void(std::size_t, std::size_t)>& progress = {});
} // namespace vecto::core
