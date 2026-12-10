#pragma once
#include "modifier_demos.hpp"
#include "vecto/core/document.hpp"
#include <optional>

namespace help_demo {
std::optional<vecto::core::DeformerKind> deformer_kind(Kind);
bool stroke_only(Kind);
void style(vecto::core::Document&, vecto::core::Uuid, bool stroke, vecto::core::Color, double width = 1.8);
void prepare_deformer(vecto::core::Document&, vecto::core::Uuid board,
                      vecto::core::Uuid viewport, vecto::core::Uuid modifier);
std::string demo_property(const vecto::core::Document&, vecto::core::Uuid, const std::string&);
} // namespace help_demo
