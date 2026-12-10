#pragma once
#include "serialization_json_value.hpp"
#include "vecto/core/semantic_selection.hpp"
#include "vecto/core/color.hpp"

namespace vecto::core { struct TextIntent; }
namespace vecto::core::semantic_detail {
Json signature(std::string);
bool near(double, double, double tolerance);
bool color_near(Color, Color, double tolerance);
bool equivalent(const Json&, const Json&, double tolerance);
Json entry_projection(const Json&, SimilarProperty);
bool text_formatting_near(const TextIntent&, const TextIntent&, double tolerance);
}
