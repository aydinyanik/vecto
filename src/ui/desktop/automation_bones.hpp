#pragma once
#include <QtCore/QJsonObject>

namespace vecto::core {
struct EditorServices;
struct BoneEditRequest;
struct BoneSessionFlags;
struct PoseEditRequest;
}  // namespace vecto::core
namespace vecto_desktop::automation {
// API-042 Bones, Setup Mode and poses (docs/slices/API-042-bones-setup-poses.md): `bone_describe`, `pose_describe`
// (reads) and the request parsing of `bone_edit` and `pose_edit` (rig_mutation in automation_constraints.cpp).
[[nodiscard]] QJsonObject describe_bones(vecto::core::EditorServices&, const QJsonObject& params);
[[nodiscard]] QJsonObject describe_poses(vecto::core::EditorServices&, const QJsonObject& params);
[[nodiscard]] vecto::core::BoneEditRequest bone_request(const QJsonObject& params, vecto::core::EditorServices&);
[[nodiscard]] vecto::core::PoseEditRequest pose_request(const QJsonObject& params, vecto::core::EditorServices&);
// The explicit rig session state of an edit: setup, mirror_bones, mirror_posing (default false) and mirror_settings
// (members default to the desktop's current settings).
[[nodiscard]] vecto::core::BoneSessionFlags bone_session_flags(const QJsonObject& params, vecto::core::EditorServices&);
}  // namespace vecto_desktop::automation
