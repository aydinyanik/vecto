#pragma once
// API-028 (docs/slices/API-028-tracking.md): JSON adapters shared by the tracking reads, edits and jobs.
#include "vecto/core/automation_commands.hpp"
#include <QtCore/QJsonObject>
#include <QtCore/QString>

#include <cstdint>
#include <string>
#include <memory>
#include <vector>

namespace vecto::core {
struct EditorServices;
class TrackingCalibrationRun;
struct TrackingCalibrationSnapshot;
}  // namespace vecto::core
namespace vecto_desktop::automation {
[[nodiscard]] QJsonObject with_tracking_refusal(QJsonObject result, const vecto::core::LifecycleRefusal& refusal,
                                                const std::vector<vecto::core::PropertyTargetRefusal>& targets);
[[nodiscard]] std::int32_t frame_of(const QJsonObject& o, const QString& key);
[[nodiscard]] std::vector<std::string> id_array(const QJsonObject& o, const QString& key, bool required);
[[nodiscard]] QJsonObject describe_tracking(vecto::core::EditorServices&, const QJsonObject& params);
[[nodiscard]] QJsonObject tracking_samples(vecto::core::EditorServices&, const QJsonObject& params);
[[nodiscard]] QJsonObject tracking_edit(const QJsonObject& params, vecto::core::EditorServices&);
// API-045 (automation_tracking_solve.cpp): the solve/surface/mask/lens/scene edit kinds and the `tracking_solve` read.
[[nodiscard]] bool tracking_solve_kind(const QString& kind);
[[nodiscard]] QJsonObject tracking_solve_edit(const QJsonObject& params, vecto::core::EditorServices&);
[[nodiscard]] QJsonObject describe_tracking_solve(vecto::core::EditorServices&, const QJsonObject& params);
// API-045 (automation_tracking_calibration.cpp): `tracking_calibrate` start (empty on success) and final record.
[[nodiscard]] QJsonObject submit_tracking_calibration(vecto::core::EditorServices&, const QJsonObject& params,
                                                      std::shared_ptr<vecto::core::TrackingCalibrationRun>& run);
[[nodiscard]] QJsonObject finish_tracking_calibration(vecto::core::EditorServices&, const vecto::core::TrackingCalibrationRun&,
                                                      const vecto::core::TrackingCalibrationSnapshot&, bool cancelled);
}  // namespace vecto_desktop::automation
