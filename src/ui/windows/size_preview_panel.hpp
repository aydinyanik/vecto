#pragma once

#include "output_preview_job.hpp"

#include <QtCore/QTimer>
#include <QtGui/QImage>
#include <QtWidgets/QWidget>

#include <functional>
#include <optional>
#include <utility>
#include <vector>

class QComboBox;
class QLabel;
class QPushButton;
class QScrollArea;

namespace vecto::ui::windows {

class SizePreviewTiles;

// Size Preview dock panel (OUTPUT-005): the active artboard once per raster render
// setting, each rendered by the export pipeline at its own size and shown with hard
// pixels at a whole-number zoom. View state only: nothing here is authored.
class SizePreviewPanel final : public QWidget {
 public:
  SizePreviewPanel(core::EditorServices& editor, std::function<void()> open_render_settings,
                   QWidget* parent = nullptr);
  ~SizePreviewPanel() override;

  // Combined rendered pixels above which tiles refresh after an edit, not during it.
  static constexpr std::uint64_t kLiveBudgetPixels = 2'000'000;

 protected:
  void showEvent(QShowEvent* event) override;
  void hideEvent(QHideEvent* event) override;

 private:
  struct Key final {
    std::uint64_t session{}, revision{}, authored_revision{}, scene{};
    std::int32_t frame{};
    core::Uuid artboard;
    // Render-setting edits that leave the artwork alone bump no document revision.
    core::ArtboardRenderValues values;
    std::vector<core::RenderSetting> settings;
    friend bool operator==(const Key&, const Key&) = default;
  };
  void tick();
  void request(const core::ArtboardIntent& board);
  void collect();
  void show_message(const QString& text, bool offer_render_settings);

  core::EditorServices& editor_;
  OutputPreviewJob job_;
  std::optional<Key> requested_;
  bool deferred_{};  // Over budget during an edit: refresh on release.
  std::shared_ptr<const std::vector<OutputPreviewJob::Frame>> shown_;
  // Settings whose capture failed, shown as tiles with the reason.
  std::vector<std::pair<QString, QString>> failures_;
  QComboBox* zoom_{};
  QLabel* message_{};
  QPushButton* open_settings_{};
  QScrollArea* scroll_{};
  SizePreviewTiles* tiles_{};
  QTimer timer_;
};

}  // namespace vecto::ui::windows
