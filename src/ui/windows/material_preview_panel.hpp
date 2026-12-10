#pragma once
// 3D Preview dock panel (docs/features/procedural-materials.md, section 10, MAT-007): the
// selected Material, or the last selected one, lit on a Plane, Cube, Sphere or
// Cylinder by Filament, or one of its channels shown unlit. Its channels are the evaluator's live
// captures, drawn on the GPU as the canvas draws them (MaterialPreviewTextures); orbiting, zooming
// and turning the environment only re-render the mesh. View state only: nothing here is authored;
// the view is saved with the file as view metadata (material_preview_panel_settings.cpp).

#include "material_preview_surface.hpp"
#include "material_preview_textures.hpp"
#include "material_preview_mesh.hpp"
#include "material_preview_model.hpp"

#include "vecto/core/gltf_source.hpp"

#include <QtCore/QTimer>
#include <QtWidgets/QWidget>

#include <array>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

class QComboBox;
class QLabel;

namespace vecto::core {
struct EditorServices;
struct EvaluatedScene;
}  // namespace vecto::core

namespace vecto::ui {
class NumericField;
}

namespace vecto::ui::windows {

class MaterialPreviewView;

class MaterialPreviewPanel final : public QWidget {
 public:
  explicit MaterialPreviewPanel(core::EditorServices& editor, QWidget* parent = nullptr);
  ~MaterialPreviewPanel() override;

  // The Mesh choice's default, and where a deleted model falls back to: the Sphere.
  static constexpr int kDefaultMesh = 2;
  // The Environment choice's default: the first bundled preset.
  static constexpr int kDefaultEnvironment = 1;

  [[nodiscard]] MaterialPreviewView* view() const noexcept { return view_; }
  [[nodiscard]] const std::optional<core::Uuid>& material() const noexcept { return material_; }
  // Channel textures not yet on the mesh (a capture the evaluator has not published), for tests.
  [[nodiscard]] bool rendering() const { return !textures_.ready(); }
  // Re-reads the selection and the document now instead of on the next timer tick.
  void refresh() { tick(); }

 protected:
  void showEvent(QShowEvent* event) override;
  void hideEvent(QHideEvent* event) override;
  bool eventFilter(QObject* watched, QEvent* event) override;

 private:
  void tick();
  void follow_selection();
  void refresh_display_choices();
  // The Display choice's output or Viewer; none for Lit.
  [[nodiscard]] std::optional<core::GraphChannelView> display_view() const;
  // Resolves the shown surface and asks the evaluator for the captures it reads.
  void resolve_surface();
  // Takes the published captures that draw something else than the shown ones.
  void adopt_channels();
  // Draws the shown captures into the mesh's textures.
  void update_textures();
  // Stops asking for captures and drops the textures.
  void clear_channels();
  void rebuild_frame();
  // Mesh choice (MAT-007b): the built-in meshes, the document's glTF objects and a GLB file.
  struct Shape final {
    std::shared_ptr<const core::GltfSource> source;  // null while the chosen model loads
    bool double_sided{};
  };
  [[nodiscard]] Shape preview_shape();
  void refresh_mesh_choices();
  void mesh_chosen();
  void show_message(const QString& text);
  // The saved view (material_preview_panel_settings.cpp): restored for each opened file or
  // shown project, stored after each change as file view metadata.
  void restore_settings();
  void store_settings();
  std::uint64_t restored_session_{};  // the document session last restored
  bool restoring_{};

  core::EditorServices& editor_;
  std::optional<core::Uuid> material_;
  MaterialPreviewSurface surface_;
  MaterialPreviewTextures textures_;
  // The captures the preview shows (only EvaluatedScene::material_channels is filled). The
  // canvas publishes captures again with every frame, from the live evaluator or from the
  // playback cache's: one that draws the same as the shown one is not taken, so the textures
  // and the traced image stay.
  std::shared_ptr<core::EvaluatedScene> channels_;
  // The captures published when the shown ones were last compared.
  std::vector<std::pair<std::string, std::shared_ptr<const core::EvaluatedScene>>> published_;
  // The rendered state (PublishedFrame::rendered_state) the shown captures were taken from.
  std::string rendered_state_;
  QString texture_error_;  // the shown texture error, so other messages are not cleared
  std::array<std::shared_ptr<const core::GltfSource>, 4> meshes_;
  MaterialPreviewModels models_;
  std::vector<MaterialPreviewDocumentModel> document_models_;  // listed in the Mesh choice
  QString mesh_choice_;  // the Mesh item's data before the newest change
  // The Display choices after Lit: each channel (by its view) of the shown Material.
  std::vector<std::pair<QString, core::GraphChannelView>> display_choices_;
  QComboBox* mesh_{};
  QComboBox* display_{};
  QComboBox* environment_{};
  QComboBox* renderer_{};
  NumericField* tiling_{};
  NumericField* dicing_rate_{};  // Screen pixels per micro-edge of displaced meshes (GltfFrame::dicing_rate)
  QLabel* message_{};
  QLabel* model_message_{};  // the chosen model's state, apart from the channel messages
  // Lays the view out over the visible part of its host: a native view is not clipped by the
  // dock, so a squeezed or partly hidden panel must never let it draw over other panels.
  void place_view();
  QWidget* view_host_{};
  MaterialPreviewView* view_{};
  QTimer timer_;
};

}  // namespace vecto::ui::windows
