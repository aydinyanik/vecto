#pragma once
#include <QtCore/QJsonObject>
#include <QtCore/QString>

namespace vecto::core { struct EditorServices; class Document; struct FieldAssignment; }
namespace vecto_desktop::automation {
// API-010: the Field/Effector describe (reads; the catalog is automation_catalog.hpp) and Field edits (`field_edit`) on the
// editor thread. `field_create` shares API-006's creation receipt (automation_hierarchy.cpp).
[[nodiscard]] QJsonObject describe_fields(vecto::core::EditorServices&, const QJsonObject& params);
[[nodiscard]] bool field_method(const QString& method);
[[nodiscard]] QJsonObject field_mutation(const QJsonObject& params, vecto::core::EditorServices&);
// One Field layer as `describe_fields` reports it (shared with API-030's audio effect layers).
[[nodiscard]] QJsonObject field_layer_json(const vecto::core::Document&, const vecto::core::FieldAssignment&);
}  // namespace vecto_desktop::automation
