#pragma once
// Frame-level published object motion (docs/features/object-field.md "Published object
// motion"). Records are computed on demand and cached for the frame; every call gives the
// same result on any thread. Objects moved only by keys and parents are probed through
// their own and their ancestors' tracks; any other driver (graph writes, Layout,
// constraints, physics, Alembic) shows as a mismatch with the evaluated frame transform
// and switches that object to the full dynamic probe.
#include "vecto/core/object_motion.hpp"
#include "vecto/core/physics_evaluation.hpp"

#include <array>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <span>
#include <unordered_map>
#include <vector>

namespace vecto::core {
class Document;

class ObjectMotionResolver final {
 public:
  // A sampled document at `frame` with every transform driver applied; null when that
  // probe cannot be built exactly. Must not resolve motion itself.
  using DynamicProbe = std::function<std::shared_ptr<const Document>(double frame)>;

  // Borrows both documents; `evaluated` holds the frame's final world transforms.
  ObjectMotionResolver(const Document& authored, const Document& evaluated, double frame,
                       DynamicProbe dynamic = {});
  ObjectMotionResolver(const ObjectMotionResolver&) = delete;
  ObjectMotionResolver& operator=(const ObjectMotionResolver&) = delete;

  // Computes the records of `owners` together (one probe set for all of them).
  void prefetch(std::span<const Uuid> owners) const;
  [[nodiscard]] std::optional<ObjectMotion> operator()(const Uuid& owner) const;
  // The world transform of `owner` at another frame, through the same drivers as its
  // motion; nullopt when no exact pose exists there (a simulation far from this frame).
  [[nodiscard]] std::optional<AffineTransform> world_at(const Uuid& owner, double frame) const;

 private:
  void compute(std::span<const Uuid> owners) const;
  const Document& authored_;
  const Document& evaluated_;
  double frame_{};
  DynamicProbe dynamic_;
  mutable std::mutex mutex_;
  mutable std::unordered_map<Uuid, std::optional<ObjectMotion>> records_;
  mutable std::optional<std::array<std::shared_ptr<const Document>, 4>> dynamic_probes_;
  mutable std::unordered_map<double, std::shared_ptr<const Document>> dynamic_frames_;
};

// Motion of `owner` from its own and its ancestors' animation tracks only (the
// Animated stage node graphs read); nullopt when `owner` has no world transform.
[[nodiscard]] std::optional<ObjectMotion> animated_object_motion(const Document& authored, const Uuid& owner,
                                                                 double frame);

// `owner`'s world transform from its own and its ancestors' tracks at `frame`.
[[nodiscard]] std::optional<AffineTransform> keyed_world_at(const Document& authored, const Uuid& owner, double frame);

// `pose` moved on by `seconds` along its published velocity and acceleration.
[[nodiscard]] PhysicsPose extrapolate_physics_pose(const PhysicsPose& pose, double seconds) noexcept;

}  // namespace vecto::core
