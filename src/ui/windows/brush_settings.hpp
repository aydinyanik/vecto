#pragma once
#include "brush_image_picker.hpp"
#include "brush_preview.hpp"
#include "brush_test_pad.hpp"
#include "spline_profile_editor.hpp"
#include "noise_settings_control.hpp"
#include "component_animation_controls.hpp"
#include "compact_appearance_color_control.hpp"
#include "ui_theme.hpp"
#include "attribute_group_header.hpp"
#include "ui_icons.hpp"
#include "edit_gesture.hpp"
#include "vecto/core/brush_library.hpp"
#include "vecto/core/brush_properties.hpp"
#include "vecto/core/appearance_compositing_animation.hpp"
#include <QtWidgets/QDialog>
#include <QtWidgets/QScrollArea>
#include <QtWidgets/QComboBox>
#include <QtWidgets/QVBoxLayout>
#include <QtWidgets/QLineEdit>
#include <QtWidgets/QListWidget>
#include <QtWidgets/QStackedWidget>
#include <QtWidgets/QSlider>
#include "file_browser_dialog.hpp"
#include "product_dialog.hpp"
#include <QtGui/QWindow>
#include <QtGui/QCloseEvent>
#include <QtGui/QImageReader>
#include <QtGui/QScreen>
#include <QtCore/QTimer>
#include <QtCore/QFileInfo>
#include <deque>

namespace vecto::ui::windows {
const core::AppearanceEntry* selected_brush_entry(const core::Document& document,
    const core::AppearanceEntrySelection& target);
class BrushSettings final : public QDialog {
 public:
  struct Callbacks {
    std::function<std::vector<core::AppearanceEntrySelection>()> targets;
    std::function<void()> changed;
    std::function<void(QString)> failed;
    std::function<bool(const QString&,const core::AppearanceEntry&)> save;
    std::function<double()> smoothing;
    std::function<void(double)> set_smoothing;
    std::function<std::vector<core::BrushPreset>()> presets;
    std::function<void()> preview;
    // Edits were kept without saving them to the library.
    std::function<void(const core::AppearanceEntry&)> kept;
  };
  BrushSettings(core::EditorServices& editor, Callbacks callbacks, QWidget* parent);
  void openPreset(const core::BrushPreset& preset);
  void refresh();
 protected:
  void closeEvent(QCloseEvent* event) override;
  void reject() override;
  void keyPressEvent(QKeyEvent* event) override;
  bool eventFilter(QObject* object,QEvent* event) override;
 private:
  using Value = core::BrushComponentValue;
  std::vector<core::AppearanceEntrySelection> targets() const;
  std::string resolvedField(const core::AppearanceEntry& entry, const std::string& field) const;
  std::string targetBrushField(const core::AppearanceEntry& entry,const std::string& field) const;
  std::optional<Value> fieldValue(const core::AppearanceEntry& entry, const std::string& field) const;
  bool mixed(const std::string& field) const;
  std::vector<core::AnimationPropertyAddress> addresses(const std::string& field) const;
  void bind(QWidget* widget,const std::string& field,QString label);
  // Controls whose setting may have no effect on the edited brush (its type, or a
  // Control driving the row): they are disabled and their help says why.
  // `amount_mapping` names the row's mapping for an Amount control.
  void gate(QWidget* widget,const std::string& field,std::string amount_mapping={});
  void releaseGates();
  void applyGates();
  void setValue(const std::string& field, Value value, bool continuous);
#include "brush_settings_color.inc"
  void merge(const core::AppearanceProperties& patch);
  bool beginGesture();
  bool change(const core::AppearanceProperties& patch,bool continuous);
  bool applyPending();
  void finish();
  void cancel();
  void discardStaged();
  void captureSession();
  bool cancelSession();
  bool saveBrush();
  bool keepBrushEdits();
  bool confirmClose();
  void error(QString text);
  void queueUpdate(std::function<void()> update);
  void notify(bool preview = false);
#include "brush_settings_controls.inc"
#include "brush_settings_mapping.inc"
#include "brush_settings_pages.inc"
#include "brush_settings_textures.inc"
  // Pages after Shape are built one per idle unit, or all at once on first use.
  void buildPages();
  core::EditorServices& editor_; Callbacks callbacks_;
  core::AppearanceEntry draft_,factory_,before_;
  struct Session {core::AppearanceEntrySelection target;core::Document before,after;};
  std::vector<Session> sessions_;
  std::optional<core::AppearanceEntry> drawing_before_;
  core::AppearanceProperties pending_,pending_before_;
  std::vector<ColorEdit> color_edits_,color_edits_before_,exposure_color_edits_;
  application::ColorExposureSession color_exposure_;
  core::Color color_stage_start_,exposure_color_;
  bool exposure_pending_changes_{};
  bool loading_{},gesture_{},pending_changes_{},pending_changes_before_{};
  // The live document transaction of a UI gesture, and one-shot apply/cancel steps.
  EditGesture document_edit_{editor_,[this](QString text){error(std::move(text));},
      [this](const core::ActionResult& result){if(!result.ok)error(QString::fromStdString(result.message));}};
  EditGesture apply_edit_{editor_,[this](QString text){error(std::move(text));},
      [this](const core::ActionResult& result){if(!result.ok)error(QString::fromStdString(result.message));}};
  QPointer<ui::ScrubbableDoubleSpinBox> number_gesture_;
  std::vector<core::AppearanceEntrySelection> gesture_targets_;
  std::vector<std::function<void()>> updates_;
  struct Gate {
    QPointer<QWidget> widget;
    std::string field,amount_mapping;
    bool disabled{};
  };
  std::vector<Gate> gates_;
  std::vector<std::function<void()>> texture_updates_;bool building_texture_rows_{};
  AuthoredControlBindings bindings_;
  QFormLayout* form_{}; BrushTestPad* preview_{};BrushPreview* fitting_preview_{}; BrushPreview* original_preview_{}; BrushPreview* color_preview_{};
  QLineEdit* name_{}; QCheckBox* live_{}; ui::ScrubbableDoubleSpinBox* smoothing_{};
  QListWidget* navigation_{}; QStackedWidget* pages_{}; QListWidget* textures_{};
  QWidget* texture_details_{}; QLabel* texture_source_{}; QLabel* texture_title_{}; QLabel* texture_order_note_{};
  QComboBox* secondary_{}; CompactAppearanceColorControl* color_{}; CompactAppearanceColorControl* secondary_color_{};
  std::size_t selected_texture_{}; std::vector<core::Uuid> texture_ids_;
  QWidget* titlebar_{};QToolButton* close_button_{};std::optional<QPoint> title_drag_;bool closing_{};
  std::deque<std::function<void()>> pending_pages_;
};
}  // namespace vecto::ui::windows
