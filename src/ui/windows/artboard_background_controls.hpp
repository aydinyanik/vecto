#pragma once

#include "compact_appearance_color_control.hpp"
#include "vecto/core/editor_types.hpp"
#include <QtCore/QSignalBlocker>
#include <QtGui/QHideEvent>
#include <QtWidgets/QComboBox>
#include <QtWidgets/QVBoxLayout>
#include <functional>
#include <utility>

namespace vecto::ui::windows {
// The existing active-artboard settings surface owns an explicit artboard target,
// not the object selection. Render Settings never owns a second background draft.
class ArtboardBackgroundControls final : public QWidget {
 public:
  ArtboardBackgroundControls(core::EditorServices& editor,std::function<void()> changed,
      std::function<void(QString)> failed,QWidget* parent=nullptr);
  ~ArtboardBackgroundControls() override;
  void refresh();
 private:
  bool owns_edit() const;
  bool begin();
  void finish(bool commit);
  void retire_edit();
  void hideEvent(QHideEvent* event) override;
  core::EditorServices& editor_;
  std::function<void()> changed_;
  std::function<void(QString)> failed_;
  QComboBox* mode_{};
  CompactAppearanceColorControl* color_{};
  core::Uuid target_,edit_target_;
  std::uint64_t session_{},edit_session_{};
  bool editing_{},retiring_{};
};
} // namespace vecto::ui::windows
