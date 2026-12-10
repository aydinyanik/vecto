#pragma once

#include "vecto/core/document_intents.hpp"

#include <span>

namespace vecto::core {

// One joined, clockwise outline in centered, unit-cell local coordinates.
// Shared by canonical geometry and parameter handles; no internal cell seams.
struct TetrominoOutline final {
  std::span<const Point> vertices;
  Point extent;
};

inline TetrominoOutline tetromino_outline(TetrominoShape shape) noexcept {
  static constexpr Point i[]{{-2, -.5}, {2, -.5}, {2, .5}, {-2, .5}};
  static constexpr Point o[]{{-1, -1}, {1, -1}, {1, 1}, {-1, 1}};
  static constexpr Point t[]{{-.5, -1}, {.5, -1}, {.5, 0}, {1.5, 0},
      {1.5, 1}, {-1.5, 1}, {-1.5, 0}, {-.5, 0}};
  static constexpr Point s[]{{-.5, -1}, {1.5, -1}, {1.5, 0}, {.5, 0},
      {.5, 1}, {-1.5, 1}, {-1.5, 0}, {-.5, 0}};
  static constexpr Point z[]{{-1.5, -1}, {.5, -1}, {.5, 0}, {1.5, 0},
      {1.5, 1}, {-.5, 1}, {-.5, 0}, {-1.5, 0}};
  static constexpr Point j[]{{-1.5, -1}, {-.5, -1}, {-.5, 0}, {1.5, 0},
      {1.5, 1}, {-1.5, 1}};
  static constexpr Point l[]{{.5, -1}, {1.5, -1}, {1.5, 1}, {-1.5, 1},
      {-1.5, 0}, {.5, 0}};
  switch (shape) {
    case TetrominoShape::i: return {i, {4, 1}};
    case TetrominoShape::o: return {o, {2, 2}};
    case TetrominoShape::t: return {t, {3, 2}};
    case TetrominoShape::s: return {s, {3, 2}};
    case TetrominoShape::z: return {z, {3, 2}};
    case TetrominoShape::j: return {j, {3, 2}};
    case TetrominoShape::l: return {l, {3, 2}};
  }
  return {t, {3, 2}};
}

}  // namespace vecto::core
