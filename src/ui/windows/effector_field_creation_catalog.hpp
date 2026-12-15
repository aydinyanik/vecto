#pragma once

#include "vecto/core/effector_field_intent.hpp"

#include <array>

namespace vecto::ui::windows {

struct EffectorCreationEntry final {
  vecto::core::EffectorKind kind;
  const char* name;
};

inline constexpr std::array kEffectorCreationCatalog{
    EffectorCreationEntry{vecto::core::EffectorKind::plain, "Plain"},
    EffectorCreationEntry{vecto::core::EffectorKind::random, "Random"},
    EffectorCreationEntry{vecto::core::EffectorKind::step, "Step"},
    EffectorCreationEntry{vecto::core::EffectorKind::shader, "Noise"},
    EffectorCreationEntry{vecto::core::EffectorKind::target, "Target"},
    EffectorCreationEntry{vecto::core::EffectorKind::spline, "Spline"},
    EffectorCreationEntry{vecto::core::EffectorKind::sampler, "Sampler"},
    EffectorCreationEntry{vecto::core::EffectorKind::sound, "Sound"},
    EffectorCreationEntry{vecto::core::EffectorKind::text, "Text"},
    EffectorCreationEntry{vecto::core::EffectorKind::delete_members, "Delete"}};

struct FieldCreationEntry final {
  vecto::core::FieldKind kind;
  const char* name;
  const char* category;
};

// Register new Field creation choices and their shared menu categories here.
// Category labels use Qt menu escaping (&& displays a literal ampersand).
// Menus and the Attributes Create & Assign dropdown group in first-appearance order.
inline constexpr std::array kFieldCreationCatalog{
    FieldCreationEntry{vecto::core::FieldKind::linear, "Linear", "Spatial"},
    FieldCreationEntry{vecto::core::FieldKind::radial, "Radial", "Spatial"},
    FieldCreationEntry{vecto::core::FieldKind::ellipse, "Ellipse", "Spatial"},
    FieldCreationEntry{vecto::core::FieldKind::rectangle, "Rectangle", "Spatial"},
    FieldCreationEntry{vecto::core::FieldKind::path, "Path", "Spatial"},
    FieldCreationEntry{vecto::core::FieldKind::point, "Point", "Spatial"},
    FieldCreationEntry{vecto::core::FieldKind::particle_property, "Particle Property", "Data && Hierarchies"},
    FieldCreationEntry{vecto::core::FieldKind::automata_data, "Automata Data", "Data && Hierarchies"},
    FieldCreationEntry{vecto::core::FieldKind::object, "Object", "Data && Hierarchies"},
    FieldCreationEntry{vecto::core::FieldKind::curvature, "Curvature", "Spatial"},
    FieldCreationEntry{vecto::core::FieldKind::growth, "Growth", "Spatial"},
    FieldCreationEntry{vecto::core::FieldKind::noise, "Noise", "Noise && Random"},
    FieldCreationEntry{vecto::core::FieldKind::random, "Random", "Noise && Random"},
    FieldCreationEntry{vecto::core::FieldKind::image, "Image", "Image && Paint"},
    FieldCreationEntry{vecto::core::FieldKind::color_range, "Color Range", "Image && Paint"},
    FieldCreationEntry{vecto::core::FieldKind::optical_flow, "Optical Flow", "Image && Paint"},
    FieldCreationEntry{vecto::core::FieldKind::depth_ai, "Depth (AI)", "Image && Paint"},
    FieldCreationEntry{vecto::core::FieldKind::selection_set, "Selection Set", "Data && Hierarchies"},
    FieldCreationEntry{vecto::core::FieldKind::index, "Index", "Data && Hierarchies"},
    FieldCreationEntry{vecto::core::FieldKind::data_source, "Data Source", "Data && Hierarchies"},
    FieldCreationEntry{vecto::core::FieldKind::time, "Time", "Time && Sound"},
    FieldCreationEntry{vecto::core::FieldKind::sound, "Sound", "Time && Sound"},
    FieldCreationEntry{vecto::core::FieldKind::paint, "Paint", "Image && Paint"}};

}  // namespace vecto::ui::windows
