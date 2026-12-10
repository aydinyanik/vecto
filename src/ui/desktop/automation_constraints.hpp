#pragma once
#include <QtCore/QJsonObject>
#include <QtCore/QString>

#include <cstddef>
#include <optional>
#include <string>
#include <vector>

namespace vecto::core {
struct EditorServices;
struct RigEditRequest;
struct PointTagEditRequest;
}  // namespace vecto::core
namespace vecto_desktop::automation {
// API-026 rigs and constraints (docs/slices/API-026-rigs-constraints.md): `constraint_describe`, `rig_describe`,
// `point_tag_describe` (reads) and `constraint_edit`, `rig_edit`, `point_tag_edit` on the editor thread.
[[nodiscard]] QJsonObject describe_constraints(vecto::core::EditorServices&, const QJsonObject& params);
[[nodiscard]] QJsonObject describe_rigs(vecto::core::EditorServices&, const QJsonObject& params);
[[nodiscard]] QJsonObject describe_point_tags(vecto::core::EditorServices&, const QJsonObject& params);
[[nodiscard]] bool rig_method(const QString& method);
[[nodiscard]] QJsonObject rig_mutation(const QString& method, const QJsonObject& params, vecto::core::EditorServices&);

// Shared by automation_constraints.cpp and automation_rigs.cpp.
[[nodiscard]] std::vector<std::string> rig_ids(const QJsonObject& o, const QString& key, std::size_t limit);
[[nodiscard]] std::optional<std::string> rig_optional_id(const QJsonObject& o, const QString& key);
[[nodiscard]] vecto::core::RigEditRequest rig_request(const QJsonObject& params);
[[nodiscard]] vecto::core::PointTagEditRequest point_tag_request(const QJsonObject& params);
}  // namespace vecto_desktop::automation
