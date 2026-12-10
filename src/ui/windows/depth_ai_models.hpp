#pragma once
// The downloadable Depth (AI) models. Vecto ships a small list of links and hosts nothing:
// files come from their publishers and are verified by size and SHA-256. Users can add or
// replace entries in depth_models.json in the optional AI folder.
#include "asset_pack_service.hpp"
#include <QtCore/QByteArray>
#include <QtCore/QString>
#include <atomic>
#include <cstdint>
#include <optional>
#include <stop_token>
#include <vector>

class QWidget;

namespace vecto::ui::windows {
struct DepthAiModelFile final {
  QString role;
  QString url;
  QString sha256;
  std::uint64_t bytes{};
};
struct DepthAiModel final {
  QString id;
  QString name;
  QString family;
  QString license;
  QString license_url;
  QString source_url;
  std::vector<DepthAiModelFile> files;
  bool from_user_list{};
  [[nodiscard]] std::uint64_t download_bytes() const noexcept;
};
struct DepthAiModelList final {
  std::vector<DepthAiModel> models;
  QString problem;  // Why the user's list or one of its entries was ignored; empty when fine.
};

// One list's text to entries. Entries that fail validation are skipped and named in `problem`.
[[nodiscard]] DepthAiModelList parse_depth_ai_models(const QByteArray& json, bool from_user_list);
// The shipped list, with entries from the user's file added or replacing by id.
[[nodiscard]] DepthAiModelList depth_ai_models();
// The user's list; created with an empty list and a worked example when missing.
[[nodiscard]] QString depth_ai_user_list_path();

[[nodiscard]] bool depth_ai_model_is_installed(const QString& id);
// Family "vggt": multi-view depth for camera tracking, never a Depth (AI) Field model.
[[nodiscard]] bool depth_ai_model_is_multi_view(const DepthAiModel&);
// Family "roma": the dense matcher behind Dense Point Cloud, never a Depth (AI) Field model.
[[nodiscard]] bool depth_ai_model_is_dense_matcher(const DepthAiModel&);
// Family "aliked-lightglue": Camera Track's keypoint matcher, never a Depth (AI) Field model.
[[nodiscard]] bool depth_ai_model_is_feature_matcher(const DepthAiModel&);
// Family "kokoro": text-to-speech for storyboard voice-over, never a Depth (AI) Field model.
[[nodiscard]] bool depth_ai_model_is_voice(const DepthAiModel&);
// Any of the three: used by camera tracking only.
[[nodiscard]] bool depth_ai_model_is_camera_tracking(const DepthAiModel&);
// The bytes a camera tracking model's runtime still needs (DirectML on Windows); 0 once installed.
[[nodiscard]] std::uint64_t depth_ai_multi_view_runtime_download_bytes();
[[nodiscard]] bool depth_ai_runtime_is_installed();
// The bytes the runtime still needs to download on this platform; 0 once installed.
[[nodiscard]] std::uint64_t depth_ai_runtime_download_bytes();
// An installed voice model and the runtime that runs it. Nothing when either is missing.
struct VoiceModelLocation final {
  QString runtime_library;
  QString plugin_library;  // empty when the runtime needs none
  QString folder;          // model.onnx, <voice>.bin and the misaki dictionaries
};
[[nodiscard]] std::optional<VoiceModelLocation> installed_voice_model();
// Throws with a message the user can read. Staged, verified and published complete.
void install_depth_ai_model(const DepthAiModel&, const std::atomic_bool& cancelled, std::stop_token, PackTransferProgress);
void remove_depth_ai_model(const QString& id);
// Publishes what is installed to the Depth (AI) analysis.
void configure_depth_ai_from_storage();

// The model manager, in the style of the icon library manager.
// `select`: the model shown first, by id (empty: the first listed).
void show_depth_ai_models_dialog(QWidget* parent, const QString& select = {});
// The voice model's id in the shipped list.
inline constexpr auto kVoiceModelId = "kokoro-82m";
} // namespace vecto::ui::windows
