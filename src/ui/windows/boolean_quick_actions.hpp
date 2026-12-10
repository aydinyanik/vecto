#pragma once

#include "vecto/core/editor_types.hpp"
#include "vecto/core/document_intents.hpp"
#include "ui_icons.hpp"

#include <QtCore/QEvent>
#include <QtCore/QPointer>
#include <QtGui/QFontMetrics>
#include <QtGui/QKeyEvent>
#include <QtWidgets/QFrame>
#include <QtWidgets/QHBoxLayout>
#include <QtWidgets/QPushButton>

#include <algorithm>
#include <array>
#include <functional>

namespace vecto::ui::windows {

// Selection-context Boolean operations. Hover owns a disposable Editor
// transaction; click commits that exact preview as one history entry.
class BooleanQuickActions final : public QFrame {
 public:
  BooleanQuickActions(core::EditorServices& editor, std::function<void()> scene_changed,
                      std::function<void()> committed,
                      std::function<void(QString)> failed,
                      QWidget* parent = nullptr, QWidget* anchor = nullptr);

  ~BooleanQuickActions() override;

  void refresh();

  [[nodiscard]] bool previewActive() const noexcept;

  void cancelPreview();

 protected:
  bool event(QEvent* event) override;

  bool eventFilter(QObject* watched, QEvent* event) override;

 private:
  void updateLayout();

  void beginPreview(core::BooleanMode mode, QPushButton* button);

  void confirm(core::BooleanMode mode, QPushButton* button);

  [[nodiscard]] std::size_t indexOf(const QPushButton* button) const;

  [[nodiscard]] static QString actionLabel(core::BooleanMode mode);

  void restore_icons();

  core::EditorServices& editor_;
  std::function<void()> scene_changed_;
  std::function<void()> committed_;
  std::function<void(QString)> failed_;
  QPointer<QWidget> anchor_;
  std::array<QPushButton*, 5> buttons_{};
  std::array<QString, 5> labels_{};
  std::array<QString, 5> icons_{};
  std::array<core::BooleanMode, 5> modes_{};
  QPushButton* preview_button_{};
  bool preview_active_{};
};

}  // namespace vecto::ui::windows
