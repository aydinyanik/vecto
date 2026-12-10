#include "editor_dock_chrome.hpp"
#include "window_header.hpp"
#include "workspace_toolbar_dock.hpp"
#include "attribute_help.hpp"
#include "../tablet_input.hpp"
#include "../system_cursor.hpp"
#include <QtGui/QPainter>
#include <QtWidgets/QDockWidget>
#include <QtWidgets/QHBoxLayout>
#include <QtWidgets/QPushButton>
#include <QtWidgets/QScrollArea>
#include <QtWidgets/QScrollBar>

namespace vecto::ui::windows {
namespace {
class EditorGrip final : public QPushButton {
 public:
  explicit EditorGrip(QWidget* parent) : QPushButton(parent) {
    setObjectName(QStringLiteral("editorDockGrip"));
    setAccessibleName(QStringLiteral("Dock editor"));
    setCursor(system_cursor(Qt::SizeAllCursor));
    setFixedSize(24, 28);
  }
 protected:
  void paintEvent(QPaintEvent*) override {
    QPainter painter(this);
    paint_toolbar_grip(painter, rect(), Qt::Horizontal);
  }
};
}

EditorDockChrome::EditorDockChrome(QDockWidget& dock, QWidget& editor, bool borrow_toolbar)
    : QObject(&dock), dock_(dock), editor_(&editor) {
  header_ = new WindowHeader(&dock);
  header_->setObjectName(QStringLiteral("editorWindowHeader"));
  header_->set_drag_threshold(10);
  ui::TabletInput::enable_mouse_capture(*header_);
  bind_attribute_help(header_, QStringLiteral("TimelineEditorWindowMove"));
  header_layout_ = new QHBoxLayout(header_);
  header_layout_->setContentsMargins(4, 0, 4, 0);
  header_layout_->setSpacing(4);
  grip_ = new EditorGrip(header_);
  header_layout_->addWidget(grip_);
  editor_layout_ = qobject_cast<QBoxLayout*>(editor.layout());
  if (borrow_toolbar && editor_layout_ && editor_layout_->count()) {
    auto* item = editor_layout_->takeAt(0);
    toolbar_ = item->widget();
    if (!toolbar_) {
      toolbar_ = new QWidget(&editor);
      auto* layout = item->layout();
      layout->setParent(nullptr);
      toolbar_->setLayout(layout);
    } else delete item;
    // Existing F-curve controls already scroll. Other editor toolbars gain the
    // same horizontal overflow behavior so window controls cannot cover fields.
    if (auto* scroll = qobject_cast<QScrollArea*>(toolbar_.data())) {
      toolbar_host_ = scroll;
      header_->add_drag_surface(scroll->widget());
      header_->add_drag_surface(scroll->viewport());
    } else {
      auto* scroll_host = new QScrollArea(header_);
      scroll_host->setFrameShape(QFrame::NoFrame);
      scroll_host->setWidgetResizable(true);
      scroll_host->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
      scroll_host->setHorizontalScrollBarPolicy(Qt::ScrollBarAsNeeded);
      scroll_host->setWidget(toolbar_);
      // Reserve the normal shared scrollbar height only when it is needed.
      const auto size_header = [this, scroll_host] {
        if (!toolbar_) return;
        const int height = std::max(28, toolbar_->sizeHint().height()) +
            (scroll_host->horizontalScrollBar()->maximum() > 0 ? 10 : 0);
        scroll_host->setFixedHeight(height);
      };
      connect(scroll_host->horizontalScrollBar(), &QScrollBar::rangeChanged, this,
              [size_header](int, int) { size_header(); });
      size_header();
      toolbar_host_ = scroll_host;
      header_->add_drag_surface(toolbar_);
      header_->add_drag_surface(scroll_host->viewport());
    }
    header_layout_->addWidget(toolbar_host_, 1);
    header_->setMinimumHeight(std::max(28, toolbar_host_->minimumHeight()));
  } else {
    // Dope Sheet and Xsheet start with table content rather than a toolbar.
    // They need only this compact horizontal handle, never a vertical column.
    header_layout_->addStretch();
    header_->setFixedHeight(28);
  }
  for (const auto& entry : {std::pair{"windowMinimize", "TimelineEditorMinimize"},
                            {"windowMaximize", "TimelineEditorMaximize"},
                            {"windowClose", "TimelineEditorClose"}})
    if (auto* button = header_->findChild<QAbstractButton*>(QString::fromLatin1(entry.first))) {
      bind_attribute_help(button, QString::fromLatin1(entry.second));
      ui::TabletInput::enable_mouse_capture(*button);
    }
  connect(&dock, &QDockWidget::topLevelChanged, this, [this](bool) { floatingChanged(); });
  header_->hide();
}

QPushButton* EditorDockChrome::grip() const { return grip_; }

void EditorDockChrome::floatingChanged() {
  if (!header_) return;
  const bool floating = dock_.isFloating();
  header_->set_controls_visible(floating);
  header_layout_->setContentsMargins(4, 0, floating ? WindowHeader::controls_width + 4 : 4, 0);
  header_->updateGeometry();
}

void EditorDockChrome::attach() {
  if (attached_) return;
  attached_ = true;
  if (toolbar_) {
    if (editor_layout_->indexOf(toolbar_) >= 0) editor_layout_->removeWidget(toolbar_);
    if (toolbar_host_ != toolbar_) {
      auto* scroll = static_cast<QScrollArea*>(toolbar_host_.data());
      if (scroll->widget() != toolbar_) scroll->setWidget(toolbar_);
    }
    else header_layout_->insertWidget(1, toolbar_, 1);
    toolbar_->show();
  }
  if (editor_layout_) editor_layout_->insertWidget(0, header_);
  else {
    // A QAbstractScrollArea cannot host another layout. Its dock's content owns
    // the compact header immediately above the full-width editor instead.
    static_cast<QBoxLayout*>(dock_.widget()->layout())->insertWidget(0, header_);
  }
  header_->show();
  floatingChanged();
}

void EditorDockChrome::restore() {
  if (!attached_) return;
  attached_ = false;
  header_->hide();
  if (editor_layout_) editor_layout_->removeWidget(header_);
  else dock_.widget()->layout()->removeWidget(header_);
  header_->setParent(&dock_);
  if (toolbar_) {
    if (toolbar_host_ != toolbar_) static_cast<QScrollArea*>(toolbar_host_.data())->takeWidget();
    else header_layout_->removeWidget(toolbar_);
    editor_layout_->insertWidget(0, toolbar_);
    toolbar_->show();
  }
}
} // namespace vecto::ui::windows
