#pragma once
#include "vecto/core/evaluator.hpp"
#include "vecto/core/population_members.hpp"

#include <memory>
#include <mutex>
#include <unordered_map>
#include <vector>

namespace vecto::core {
struct ParticleFrame;

// The published members of objects in one evaluation pass (LF-4a), resolved lazily per
// object from the pass's scene items and physics particle frames and memoised for the
// pass. Borrows the document, scene and frames; lives only while the pass binds FX.
class ScenePopulations final {
 public:
  ScenePopulations(const Document&, const EvaluatedScene&,
                   std::shared_ptr<const std::vector<ParticleFrame>> particles) noexcept;
  // The object's members; null for an object that publishes none.
  [[nodiscard]] std::shared_ptr<const PopulationMembers> find(const Uuid& object) const;

 private:
  [[nodiscard]] PopulationMembers resolve(const Uuid& object) const;
  const Document& document_;
  const EvaluatedScene& scene_;
  std::shared_ptr<const std::vector<ParticleFrame>> particles_;
  mutable std::mutex mutex_;
  mutable std::unordered_map<Uuid, std::shared_ptr<const PopulationMembers>> resolved_;
};

// Whether any Lens Flare FX of the document follows a Light Object (the only consumer).
[[nodiscard]] bool document_reads_populations(const Document&) noexcept;
} // namespace vecto::core
