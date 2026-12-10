#pragma once

// GAME-013: records of the CORR chunk (runtime/spec/format.md, section "CORR" and section
// "Pose-driven corrections"). Like format.hpp, every record is a flat sequence of 4-byte
// little-endian fields except the delta record, whose two offsets are 16-bit integers;
// field order and sizes are normative.
//
// A corrected mesh has fitted weights (WGHT) and correction sets. Each set names one or two
// drivers (a bone's rotation relative to a reference node, or a bone's stretch), the sample
// positions along each driver, and per sample (per grid point for two drivers) a sparse
// shape: rest-space offsets of some vertices. Per pose the runtime reads every driver from
// the final pose, interpolates each set's shapes, adds the offsets to the rest vertices and
// skins them.

#include <cmath>
#include <cstdint>

namespace vecto_runtime {

// Largest sample count of one driver in a set, and largest set count of one mesh.
inline constexpr std::uint32_t kMaximumCorrectionSamples = 256;
inline constexpr std::uint32_t kMaximumCorrectionSets = 1024;

enum class CorrectionDriverKind : std::uint32_t {
  rotation = 0,  // degrees: the node's carried frame turned against the reference's
  stretch = 1,   // the node's stretch: the carried frame's X length over the joint frame's
};

// CORR table 0: one record per corrected mesh, in increasing mesh order.
struct CorrectedMeshRecord {
  std::uint32_t mesh;  // ref mesh (MESH table 0); the mesh has a skin
  std::uint32_t first_set;
  std::uint32_t set_count;
  std::uint32_t reserved;  // 0
  float tolerance;  // the drift the export aimed for, in px (document pixels)
  float drift_max;  // the largest drift the export measured, in px (document pixels)
  float drift_p95;  // 95 % of the measured vertex positions are within this distance, in px
  std::uint32_t reserved_2;  // 0
};

// CORR table 1: a correction set. One driver: `count_1` is 0, `driver_1` is kNone and the
// set holds `count_0` shapes. Two drivers: `count_0 * count_1` shapes, driver 1 fastest.
struct CorrectionSetRecord {
  std::uint32_t driver_0;  // into table 2
  std::uint32_t driver_1;  // into table 2, or kNone
  std::uint32_t first_sample;  // into table 3: count_0 values of driver 0, then count_1 of driver 1
  std::uint32_t count_0;
  std::uint32_t count_1;
  std::uint32_t first_shape;  // into table 4
};

// CORR table 2: a driver. `reference` is a node or kNone (character space).
struct CorrectionDriverRecord {
  std::uint32_t kind;  // CorrectionDriverKind
  std::uint32_t node;  // ref node
  std::uint32_t reference;  // ref node or kNone; rotation only
  float rest;  // the raw value at rest, subtracted so that the driver reads 0 at rest
};

// CORR table 4: one shape. Offset k of the shape is (dx, dy) * scale, in the mesh's
// binding space at rest.
struct CorrectionShapeRecord {
  std::uint32_t first_delta;  // into table 5
  std::uint32_t delta_count;
  float scale;
  std::uint32_t reserved;  // 0
};

// CORR table 5: one vertex offset of a shape; vertices increase within a shape.
struct CorrectionDeltaRecord {
  std::uint32_t vertex;  // relative to the mesh's first vertex
  std::int16_t dx;
  std::int16_t dy;
};

static_assert(sizeof(CorrectedMeshRecord) == 32);
static_assert(sizeof(CorrectionSetRecord) == 24);
static_assert(sizeof(CorrectionDriverRecord) == 16);
static_assert(sizeof(CorrectionShapeRecord) == 16);
static_assert(sizeof(CorrectionDeltaRecord) == 8);

// The raw value of a driver before its rest is subtracted. `node` and `reference` are carried
// frames (a, b, c, d, tx, ty); `joint` is the node's joint frame; `reference` may be null (the
// character space). A rotation is in degrees in [-180, 180).
inline double correction_driver_raw(CorrectionDriverKind kind, const double* node, const double* joint,
                                    const double* reference) noexcept {
  constexpr double kDegrees = 57.295779513082320876798154814105;
  if (kind == CorrectionDriverKind::stretch) {
    const double joint_length = std::sqrt(joint[0] * joint[0] + joint[1] * joint[1]);
    const double length = std::sqrt(node[0] * node[0] + node[1] * node[1]);
    return joint_length > 0 ? length / joint_length : 1.0;
  }
  double angle = std::atan2(node[1], node[0]);
  if (reference != nullptr) {
    angle -= std::atan2(reference[1], reference[0]);
  }
  return angle * kDegrees;
}

// The driver's value: raw minus rest; a rotation wrapped to [-180, 180).
inline double correction_driver_value(CorrectionDriverKind kind, double raw, float rest) noexcept {
  double value = raw - static_cast<double>(rest);
  if (kind == CorrectionDriverKind::rotation) {
    value = std::fmod(value + 180.0, 360.0);
    if (value < 0) {
      value += 360.0;
    }
    value -= 180.0;
  }
  return value;
}

}  // namespace vecto_runtime
