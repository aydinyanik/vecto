#pragma once
#include "flip_fluid_internal.hpp"
#include <vector>

namespace vecto::physics::flip {
// Eulerian Coulomb stress of a granular domain, kept between substeps on the
// fixed tank grid so resting piles converge instead of creeping. Values are
// time-integrated stresses (kg/s), rescaled when the step length changes.
struct GranularState {
  int columns{}, rows{};
  double dt{};
  std::vector<double> normal, shear; // deviatoric normal per cell, shear per grid node
  // Cells the previous substep left separated (pressure-free); the next
  // pressure solve starts from that active set instead of all occupied cells.
  std::vector<unsigned char> separated;
  [[nodiscard]] std::size_t bytes() const {
    return (normal.capacity()+shear.capacity())*sizeof(double)+separated.capacity();
  }
};
// Starts the unilateral pressure solve from the previous substep's active set
// (a packing liquid's loose cells only).
void granular_warm_active_set(Grid&, const GranularState&);
void granular_keep_active_set(const Grid&, GranularState&);
// Particle area per open cell area, and the compression a loose cell may
// absorb (or the expansion an over-packed cell needs) within this step.
void granular_targets(Grid&, const std::vector<Particle>&, double dt);
// Projected Gauss-Seidel on the deviatoric stress, bounded by the Drucker-Prager
// yield tan(phi)*pressure + cohesion. `pressure` is the solver unknown, the
// negated physical pressure impulse per cell. Walls and colliders resist with
// the same friction; dynamic colliders receive the reaction in `impulses`.
// Jammed regions (every stress inside the yield surface) stop creeping.
void granular_friction(Grid&, const std::vector<double>& pressure, GranularState&, double dt,
                       std::vector<response::Motion>& impulses);
// Grains closer than 0.9 of their lattice spacing (the mean square root of
// their areas) move apart, so FLIP transport cannot clump them into chains
// and holes.
// Jacobi passes over a uniform hash keep results independent of the lane
// count; `constrain` keeps moved grains out of solids and inside the tank.
void granular_separate(const Settings&, std::vector<Particle>&, const std::function<Point(Point from, Point to)>& constrain);
// Half the grid vorticity at every node (rad/s), zero next to air or walls,
// sampled bilinearly as each particle's spin.
[[nodiscard]] std::vector<double> node_spin(const Grid&);
[[nodiscard]] double sample_spin(const Grid&, const std::vector<double>& spin, Point);
} // namespace vecto::physics::flip
