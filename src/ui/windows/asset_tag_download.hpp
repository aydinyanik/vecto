#pragma once

#include "asset_pack_service.hpp"

namespace vecto::ui::windows {
struct TagRuntimeRelease final {
  QString name;
  QString sha256;
  std::uint64_t bytes{};
};
TagRuntimeRelease tag_runtime_release();
bool tag_runtime_installed(const QString& storage);
void verify_tag_runtime(const QString& storage, std::stop_token = {});
// Both use staging and publish only complete, SHA-verified downloads.
void install_tag_components(const QString& storage, bool builtin_model, const std::atomic_bool& cancelled,
    std::stop_token = {}, PackTransferProgress = {});
void remove_builtin_tag_model(const QString& storage);
// Refine Matte's optional segmentation model (SAM 2.1 Small) and, when missing,
// the shared runtime, in the same optional AI storage.
QString matte_segmentation_model_directory(const QString& storage);
bool matte_segmentation_model_installed(const QString& storage);
void install_matte_segmentation_model(const QString& storage, const std::atomic_bool& cancelled,
    std::stop_token = {}, PackTransferProgress = {});
// Motion Tracker Auto Masks: D-FINE S (detector.onnx) and the sky model (sky.onnx), with SAM 2.1
// Small and the runtime when missing, in the same optional AI storage.
QString tracking_mask_model_directory(const QString& storage);
bool tracking_mask_models_installed(const QString& storage);
void install_tracking_mask_models(const QString& storage, const std::atomic_bool& cancelled,
    std::stop_token = {}, PackTransferProgress = {});
}  // namespace vecto::ui::windows
