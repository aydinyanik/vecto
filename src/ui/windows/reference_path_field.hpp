#pragma once
#include "vecto/core/references.hpp"
#include <QtCore/QMimeData>
#include <QtCore/QUrl>
#include <QtGui/QDragEnterEvent>
#include <QtGui/QDropEvent>
#include <QtGui/QKeyEvent>
#include <QtWidgets/QHBoxLayout>
#include <QtWidgets/QLabel>
#include <QtWidgets/QLineEdit>
#include <QtWidgets/QToolButton>
#include <QtWidgets/QVBoxLayout>
#include <functional>

namespace vecto::ui::windows {
// Ordinary QLineEdit history/IME participates in the shared window history router.
class ReferencePathEdit final : public QLineEdit {
 public:
  explicit ReferencePathEdit(QWidget* parent = nullptr) : QLineEdit(parent) { setAcceptDrops(true); }
  std::function<void()> escaped;
 protected:
  void keyPressEvent(QKeyEvent* event) override {
    if (event->key() == Qt::Key_Escape && escaped) { escaped(); event->accept(); return; }
    QLineEdit::keyPressEvent(event);
  }
  void dragEnterEvent(QDragEnterEvent* event) override {
    if (event->mimeData()->hasUrls() && event->mimeData()->urls().size() == 1 && event->mimeData()->urls().first().isLocalFile())
      event->acceptProposedAction();
    else QLineEdit::dragEnterEvent(event);
  }
  void dropEvent(QDropEvent* event) override {
    if (event->mimeData()->hasUrls() && event->mimeData()->urls().size() == 1 && event->mimeData()->urls().first().isLocalFile()) {
      selectAll(); insert(event->mimeData()->urls().first().toLocalFile()); setFocus(); event->acceptProposedAction();
    } else QLineEdit::dropEvent(event);
  }
};
class ReferencePathField final : public QWidget {
 public:
  explicit ReferencePathField(QWidget* parent = nullptr) : QWidget(parent) {
    auto* layout = new QVBoxLayout(this); layout->setContentsMargins(0, 0, 0, 0); layout->setSpacing(3);
    auto* row = new QHBoxLayout; row->setContentsMargins(0, 0, 0, 0);
    auto* label = new QLabel("Path"); edit_ = new ReferencePathEdit; label->setBuddy(edit_);
    edit_->setObjectName("referencePath"); edit_->setAccessibleName("Reference path");
    browse_ = new QToolButton; browse_->setText("…"); browse_->setToolTip("Browse for source"); browse_->setAccessibleName("Browse for reference");
    row->addWidget(label); row->addWidget(edit_, 1); row->addWidget(browse_); layout->addLayout(row);
    message_ = new QLabel; message_->setTextFormat(Qt::PlainText); message_->setWordWrap(true); message_->hide(); layout->addWidget(message_);
    connect(browse_, &QToolButton::clicked, this, [this] { if (browse) browse(); });
    connect(edit_, &QLineEdit::returnPressed, this, [this] {
      if (commit && edit_->isModified()) { error({}); commit(edit_->text()); }
    });
    edit_->escaped = [this] { edit_->setText(accepted_); edit_->setModified(false); error({}); };
  }
  std::function<void(QString)> commit;
  std::function<void()> browse;
  void value(const QString& stored, const QString& resolved, bool mixed, const QString& binding) {
    if (binding_ != binding) { binding_ = binding; edit_->setModified(false); error({}); }
    accepted_ = mixed ? QString{} : stored;
    edit_->setPlaceholderText(mixed ? QStringLiteral("— Mixed paths —") : QStringLiteral("Type, paste or drop a path; Enter to apply"));
    if (edit_->text() == accepted_) edit_->setModified(false);
    if (!edit_->hasFocus() || !edit_->isModified()) { if (edit_->text() != accepted_) edit_->setText(accepted_); edit_->setModified(false); }
    edit_->setToolTip(resolved.isEmpty() ? QStringLiteral("Enter commits; Escape restores") : "Resolved: " + resolved + "\nEnter commits; Escape restores");
  }
  void error(const QString& message) { message_->setText(message); message_->setVisible(!message.isEmpty()); }
  void pending(bool value) { edit_->setReadOnly(value); browse_->setEnabled(!value); }
  static std::string resolve(const QString& input, const std::filesystem::path& document, QString& error, bool& relative) {
    const auto utf8 = input.trimmed().toUtf8().toStdString();
    relative = core::reference_file_path(utf8).is_relative();
    if (utf8.empty()) { error = "A source path is required."; return {}; }
    const auto path = core::resolve_reference_path(utf8, document);
    if (path.empty()) error = "Save the document before using a relative path.";
    return path;
  }
 private:
  ReferencePathEdit* edit_{};
  QToolButton* browse_{};
  QLabel* message_{};
  QString accepted_, binding_;
};
} // namespace vecto::ui::windows
