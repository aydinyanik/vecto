#pragma once
#include "vecto/core/animation_value.hpp"
#include <string>
#include <utility>
#include <vector>

namespace help_demo {
enum class Kind { bend, wave, rounding, trim, twist, taper, envelope, perspective,
  grid_warp, spline, curl, bulge_pinch, circle_inversion, mobius, julia, spirograph,
  stroke_width, grid_snap, inflate, angle_snap, slice_extend };
struct Recipe {
  Kind kind;
  std::string property, label;
  std::vector<vecto::core::AnimationValue> values;
  bool discrete{}, time{}, network{};
  double display_scale{1};
  std::string suffix, note;
  std::vector<std::pair<std::string, vecto::core::AnimationValue>> settings;
};
std::vector<Recipe> recipes();
void append_deformer_recipes(std::vector<Recipe>&);
std::string name(Kind);
} // namespace help_demo
