#pragma once

#include "vecto/core/physics_evaluation.hpp"
#include "fracture_cells.hpp"
#include <box2d/box2d.h>
#include <cstdint>
#include <cstddef>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace vecto::core {
class Box2dTaskScheduler;

// An immutable fragment, shared by every tick it lives in. Pieces and shapes use the
// source body's initial artboard-axis frame, which every fragment body keeps as its
// local frame, so a fragment pose maps them like the intact body's pose would.
struct FragmentRecord final {
  std::uint32_t id{}, source{}, generation{};
  std::optional<std::uint32_t> parent; // breaking fragment; nullopt for the intact body
  std::vector<fracture::Polygon> pieces;
  std::shared_ptr<const PhysicsFragmentShape> shape;
  Rect bounds;
  std::size_t bytes{};
};
struct FractureTopology final {
  std::vector<std::shared_ptr<const FragmentRecord>> fragments;
};
struct FragmentPose final {
  Point position;  // solver body origin, meters
  double angle{};  // unwrapped radians, counter-clockwise in solver space
};
// The fragments alive after one fixed tick; topology is shared until a break changes it.
struct FractureTick final {
  std::shared_ptr<const FractureTopology> topology;
  std::vector<FragmentPose> poses;
};

// Live fragments a FLIP Fluid or Granular domain may still take as colliders: its
// boundary bodies and vertices left after the world's own colliders.
struct FractureColliderBudget final {
  std::size_t bodies{SIZE_MAX}, vertices{SIZE_MAX};
};

// Breakable bodies (docs/features/rigid-body-physics.md, PHY-011). Hits are read after
// every solver step; bodies break between ticks: cells are seeded around the impact,
// colliders are clipped convex pieces and visuals are clipped once, off the UI thread.
class FractureSystem final {
 public:
  // `bodies` and `angles` are the world's solver handles and unwrapped solver angles,
  // indexed like the definition's bodies; both outlive this system's world.
  void reset(const PhysicsDefinition&, const std::vector<b2BodyId>& bodies, const std::vector<double>& angles, b2WorldId,
             FractureColliderBudget = {});
  [[nodiscard]] bool active() const noexcept { return active_; }
  [[nodiscard]] static bool breakable(const CollisionBody&) noexcept;
  // Samples the Breakable channels and records pre-step velocities for this tick.
  void begin_tick(double frame, std::int64_t tick);
  void collect();
  // Whether a break changed the live fragment bodies.
  bool apply(std::int64_t tick, Box2dTaskScheduler*);
  // Appends the live fragment bodies in topology order.
  void append_bodies(std::vector<b2BodyId>&) const;
  [[nodiscard]] bool broken(std::size_t body) const noexcept { return body < broken_.size() && broken_[body]; }
  // Live fragments of a broken source with their share of its fragment mass.
  void for_each_fragment(std::size_t source, const std::function<void(b2BodyId, double)>&) const;
  [[nodiscard]] FractureTick capture();
  [[nodiscard]] const std::string& warning() const noexcept { return warning_; }
  [[nodiscard]] std::size_t retained_bytes() const noexcept { return retained_bytes_; }

 private:
  struct Live final {
    b2BodyId body{};
    std::shared_ptr<const FragmentRecord> record;
    double angle{}, previous{};
    std::int64_t born{};
    b2Vec2 linear{};
    float angular{};
  };
  struct Hit final {
    std::uint64_t key{};  // source index, or kFragmentKey | fragment id
    b2Vec2 point{};
    float speed{};
    b2BodyId other{};
  };
  static constexpr std::uint64_t kFragmentKey = 1ULL << 63;
  [[nodiscard]] std::optional<std::uint64_t> identify(b2ShapeId) const noexcept;
  [[nodiscard]] bool can_break(std::uint64_t key, float speed) const noexcept;
  bool shatter(const Hit&, std::int64_t tick, Box2dTaskScheduler*, std::size_t& budget);
  void restore(b2BodyId) const;

  const PhysicsDefinition* definition_{};
  const std::vector<b2BodyId>* bodies_{};
  const std::vector<double>* angles_{};
  b2WorldId world_{};
  bool active_{};
  std::int64_t tick_{};
  std::vector<FractureSettings> settings_;
  std::vector<double> gravity_;
  std::vector<char> broken_;
  std::vector<b2Vec2> linear_;
  std::vector<float> angular_;
  std::vector<Live> live_;
  std::vector<std::int64_t> live_index_;  // by fragment id, -1 when gone
  std::vector<Hit> hits_;
  std::shared_ptr<const FractureTopology> topology_;
  std::uint32_t next_id_{};
  FractureColliderBudget colliders_;
  std::size_t live_vertices_{};
  std::size_t retained_bytes_{};
  std::string warning_;
};

// Fragments at `blend` between two ticks, grouped by broken source owner. A fragment
// born after `from` starts from its parent's pose there (source_pose for an intact body).
void publish_fractures(const PhysicsDefinition&, const FractureTick& from, const FractureTick& to, double blend,
                       const std::function<FragmentPose(std::uint32_t source)>& source_pose,
                       std::vector<PhysicsFracture>& output);

}  // namespace vecto::core
