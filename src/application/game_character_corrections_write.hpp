#pragma once
// GAME-013: the output records of the corrections fit (game_character_corrections.cpp) and how
// they are written into the character data: WGHT skins, CORR sets, and removing the SOLV data
// of bindings that are drawn with corrections only.
#include "vecto_runtime/corrections_format.hpp"
#include "vecto_runtime_tools/character_data.hpp"

#include "game_character_fit_weights.hpp"

#include <cstdint>
#include <vector>

namespace vecto::application::corrections {

struct ShapeOut final {
  float scale{};
  std::vector<vecto_runtime::CorrectionDeltaRecord> deltas;
};

// A correction set. One driver: `samples` holds its sample values and `shapes` one shape per
// sample. Two drivers: `samples` holds the values of `driver`, then `count_1` values of
// `driver_1`, and `shapes` one shape per grid point, `driver_1` fastest.
struct SetOut final {
  std::uint32_t driver{};  // index into the written drivers
  std::uint32_t driver_1{vecto_runtime::kNone};  // index into the written drivers, or kNone
  std::uint32_t count_1{};  // sample values of driver_1 at the end of `samples`; 0 for one driver
  std::vector<float> samples;
  std::vector<ShapeOut> shapes;
};

struct MeshOut final {
  std::uint32_t mesh{};
  float tolerance{}, drift_max{}, drift_p95{};
  std::vector<SetOut> sets;
};

struct SkinOut final {
  std::uint32_t mesh{};
  std::vector<vecto_runtime::SkinBoneRecord> bones;
  std::vector<vecto_runtime::VertexWeightRecord> weights;
};

// The offsets larger than `drop` as int16 deltas with one scale; empty when none is.
[[nodiscard]] ShapeOut quantize(const std::vector<Point2>& offsets, double drop);

// Rewrites WGHT with `added` skins, every skin in increasing mesh order.
void write_skins(vecto_runtime::tools::CharacterData& data, std::vector<SkinOut> added);

// Rewrites CORR from `meshes` (any order) and `drivers`.
void write_corrections(vecto_runtime::tools::CharacterData& data,
                       const std::vector<vecto_runtime::CorrectionDriverRecord>& drivers,
                       std::vector<MeshOut> meshes);

// Removes SOLV bindings whose `remove` flag is set, keeping the others' records in order.
void remove_solve_bindings(vecto_runtime::tools::CharacterData& data, const std::vector<bool>& remove);

}  // namespace vecto::application::corrections
