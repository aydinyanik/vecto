#pragma once
#include "file_browser_dialog.hpp"
#include "brush_settings.hpp"
#include "menu_button.hpp"
#include <QtCore/QSettings>
#include <QtCore/QFile>
#include <QtCore/QSaveFile>
#include <QtGui/QMouseEvent>
#include <QtWidgets/QApplication>
#include <QtWidgets/QListWidget>
#include <QtWidgets/QComboBox>
#include <QtWidgets/QToolButton>
#include "product_dialog.hpp"
#include <QtWidgets/QMenu>
#include <QtWidgets/QScrollArea>

namespace vecto::ui::windows {
class BrushPanel final : public QWidget {
 public:
  struct Callbacks {
    std::function<std::vector<core::AppearanceEntrySelection>()> targets;
    std::function<void()> preview,changed;
    std::function<void(QString)> failed;
    std::function<double()> smoothing;
    std::function<void(double)> set_smoothing;
    std::function<void()> shelf_changed;
    // Empty UUID is the default brush; nullopt is an unsaved custom brush.
    std::function<void(std::optional<core::Uuid>)> brush_selected;
  };
  BrushPanel(core::EditorServices& editor,Callbacks callbacks,QWidget* parent);
  ~BrushPanel() override;
  void refresh();
  // Resolves open Brush Settings (Keep, Save or Discard); false when the user cancels.
  [[nodiscard]] bool closeSettings();
  [[nodiscard]] const core::BrushLibrary& library() const noexcept { return library_; }
  [[nodiscard]] const std::optional<core::AppearanceEntry>& drawingBrush() const;
  [[nodiscard]] std::optional<core::Uuid> drawingPreset() const;
  void selectBrush(const core::Uuid& id);
  [[nodiscard]] std::optional<core::Uuid> saveDrawingPreset();
 protected:
  void resizeEvent(QResizeEvent* e) override;
  void hideEvent(QHideEvent* e) override;
  bool eventFilter(QObject* watched,QEvent* event) override;
 private:
  void cancelPreview(bool notify=true);
  void previewPreset(QListWidgetItem* item);
  QToolButton* tool(QString text,QString label,QHBoxLayout* row);
  const core::BrushPreset* current() const;
  std::vector<core::AppearanceEntrySelection> targets() const;
  void error(QString message);
  void persist();
  void rebuild();
  void layoutItems();
  void filter();
  // Category selector: scrolls the list to a category's heading and follows
  // the category at the top of the scrolled list, like the Swatches libraries.
  void jumpToCategory(const QString& category);
  void followCategoryScroll();
  void selectPreset(QListWidgetItem* item);
  void applyBrush(core::AppearanceEntry brush);
  void keepTemporary(const core::AppearanceEntry& stroke);
  void showNoBrush();
  void updateButtons();
  void openSettings(bool library_only=false);
  BrushSettings& settings();
  bool savePreset(const QString& name,const core::AppearanceEntry& stroke,bool replace);
  QString askName(QString initial);
  void newPreset();
  void saveSelection();
  void captureArtwork(core::BrushFamily family);
  void importLibrary();
  void exportLibrary();
  core::EditorServices& editor_; Callbacks callbacks_; core::BrushLibrary library_;
  std::optional<core::Uuid> current_,hovered_;
  QCheckBox* keep_width_{};
  QLineEdit* search_{}; QComboBox* categories_{}; QListWidget* items_{};
  QToolButton *remove_{},*duplicate_{},*settings_button_{},*temporary_{}; BrushSettings* settings_{}; bool grid_mode_{true},settings_library_only_{},had_drawing_brush_{};
  std::uint64_t thumbnail_generation_{};
};
}  // namespace vecto::ui::windows
