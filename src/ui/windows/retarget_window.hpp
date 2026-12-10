#pragma once
// The Retarget window (retargeting slice R2; docs/plans/animation-layers-and-clips.md section 10.4):
// a non-modal window with Render Settings' title bar that plays one character's clip on another.
// Two defined characters edit their Retarget Map (chain pairs, Root, Unpaired) straight in the
// document, one undo step per edit; otherwise the clip's parts bind by name as Apply Clip did.
// Apply places the clip on the target at the playhead.
#include "vecto/core/document_value_types.hpp"

#include <QtCore/QString>
#include <QtWidgets/QDialog>

#include <cstdint>
#include <functional>

class QCheckBox;
class QHideEvent;
class QShowEvent;
class QComboBox;
class QLabel;
class QPushButton;
class QScrollArea;
class QToolButton;
namespace vecto::core {
class Document;
struct EditorServices;
}  // namespace vecto::core

namespace vecto::ui::windows {
class RetargetMapSection;
class RetargetNameBinding;

class RetargetWindow final : public QDialog {
 public:
  RetargetWindow(core::EditorServices& editor, QWidget* parent);

  // Shows `source`'s motion on `target` with the clip source `clip`; an empty ID keeps the current
  // choice or picks one (a clip's own character for the source, the first map for a target).
  void show_pair(const core::Uuid& source, const core::Uuid& target, const core::Uuid& clip);
  void set_callbacks(std::function<void()> changed, std::function<void(QString)> failed);
  // The document or the playhead changed; rebuilds only after a document edit.
  void refresh();
  [[nodiscard]] core::EditorServices& editor() const noexcept { return editor_; }

 private:
  void rebuild();
  void fill_pickers();
  void update_footer();
  void apply();
  void open_more_menu();
  void report(bool ok, const QString& message);
  // Preview: the target plays the clip as Apply would place it, without changing the document.
  void update_preview(bool allowed);
  void end_preview();
  void hideEvent(QHideEvent* event) override;
  void showEvent(QShowEvent* event) override;
  [[nodiscard]] bool map_mode() const;

  core::EditorServices& editor_;
  std::function<void()> changed_;
  std::function<void(QString)> failed_;
  core::Uuid source_;
  core::Uuid target_;
  core::Uuid clip_;
  std::uint64_t shown_revision_{};
  bool rebuild_pending_{};
  bool filling_{};
  QComboBox* source_picker_{};
  QComboBox* target_picker_{};
  QComboBox* clip_picker_{};
  QToolButton* more_{};
  QScrollArea* scroll_{};
  QLabel* note_{};
  RetargetMapSection* map_section_{};
  RetargetNameBinding* name_binding_{};
  QLabel* status_{};
  QPushButton* apply_{};
  QCheckBox* preview_{};
  std::uint64_t preview_token_{};
};

// Opens the window (one per application) for `target`, raising it when it is already open.
void open_retarget_window(core::EditorServices& editor, std::function<void()> changed,
                          std::function<void(QString)> failed, QWidget* anchor, const core::Uuid& source,
                          const core::Uuid& target, const core::Uuid& clip);
// Keeps an open Retarget window in step with the document; called after every desktop refresh.
void refresh_retarget_windows();

// The character a clip source was made on: the lane root of a clip placing it (the defined
// character holding it, when there is one), else the source character of a map it plays through.
[[nodiscard]] core::Uuid retarget_clip_character(const core::Document& document, const core::Uuid& clip);

}  // namespace vecto::ui::windows
