#include "selection_rule_list.hpp"
#include "attribute_help.hpp"
#include "component_animation_controls.hpp"
#include "property_reset.hpp"
#include <QtWidgets/QLineEdit>
#include <QtWidgets/QPushButton>
#include <QtWidgets/QVBoxLayout>
#include <QtGui/QKeyEvent>
#include <QtCore/QRegularExpression>
#include <algorithm>

namespace vecto::ui::windows {
SelectionRuleList::SelectionRuleList(core::EditorServices& editor, const char* property,
    std::function<void()> changed, std::function<void(QString)> failed, QWidget* parent)
    : QWidget(parent), editor_(editor), property_(property), changed_(std::move(changed)), failed_(std::move(failed)) {
  auto* layout = new QVBoxLayout(this); layout->setContentsMargins(0, 0, 0, 0);
  rows_layout_ = new QVBoxLayout; layout->addLayout(rows_layout_);
  add_ = new QPushButton(QStringLiteral("Add Rule"), this);
  add_->setObjectName(QString::fromLatin1(property_) + QStringLiteral(".add"));
  bind_attribute_help(add_, QStringLiteral("selection.add_rule"));
  layout->addWidget(add_, 0, Qt::AlignLeft);
  connect(add_, &QPushButton::clicked, this, [this] {
    if (committed) committed();
    if (rows_.size() >= 128) return;
    addRow({}); rows_.back()->setFocus();
  });
  addRow({});
}
QString SelectionRuleList::text() const {
  QStringList values;
  for (auto* row : rows_) if (!row->text().trimmed().isEmpty()) values.push_back(row->text());
  return values.join(';');
}
void SelectionRuleList::setModified(bool value) {
  modified_ = value;
  if (!value) for (auto* row : rows_) row->setModified(false);
}
void SelectionRuleList::setText(const QString& value, bool mixed) {
  if (modified_) return;
  const auto values = value.split(QRegularExpression(QStringLiteral("[;\\n]")), Qt::SkipEmptyParts);
  const auto count = std::max(qsizetype{1}, values.size());
  if (text() != value || rows_.empty()) {
    while (qsizetype(rows_.size()) > count) {
      auto* row = rows_.back(); rows_.pop_back();
      auto* container = row->parentWidget(); rows_layout_->removeWidget(container); container->hide(); container->deleteLater();
    }
    while (qsizetype(rows_.size()) < count) addRow({});
    for (qsizetype i = 0; i < qsizetype(rows_.size()); ++i) {
      const QSignalBlocker block(rows_[i]);
      rows_[i]->setText(i < values.size() ? values[i] : QString{});
    }
  }
  for (auto* row : rows_) row->setPlaceholderText(mixed ? QStringLiteral("—") : QStringLiteral("Group/*"));
  add_->setEnabled(rows_.size() < 128);
}
void SelectionRuleList::addRow(const QString& value) {
  auto* container = new QWidget(this);
  auto* layout = new QHBoxLayout(container); layout->setContentsMargins(0, 0, 0, 0);
  auto* row = new QLineEdit(container);
  row->setObjectName(QString::fromLatin1(property_));
  row->setAccessibleName(QString::fromLatin1(property_) + QStringLiteral(" rule"));
  initialize_property(row, QString{});
  row->setText(value);
  row->installEventFilter(this);
  bind_property_default(row, QString{}, [this, row](const QString& blank) {
    row->setText(blank); modified_ = true; if (edited) edited(); if (committed) committed();
  });
  (void)authored_property_key(editor_, property_, changed_, failed_, row, container, false);
  bind_attribute_help(row, QString::fromLatin1(property_));
  layout->addWidget(row, 1);
  auto* remove = new QPushButton(QStringLiteral("Remove"), container);
  remove->setObjectName(QString::fromLatin1(property_) + QStringLiteral(".remove"));
  bind_attribute_help(remove, QStringLiteral("selection.remove_rule"));
  layout->addWidget(remove);
  rows_.push_back(row); rows_layout_->addWidget(container);
  connect(row, &QLineEdit::textEdited, this, [this, row] {
    if (std::ranges::find(rows_, row) == rows_.end()) return;
    modified_ = true; if (edited) edited();
  });
  connect(row, &QLineEdit::editingFinished, this, [this, row] {
    if (std::ranges::find(rows_, row) != rows_.end() && modified_ && committed) committed();
  });
  connect(remove, &QPushButton::clicked, this, [this, row] { removeRow(row); });
  add_->setEnabled(rows_.size() < 128);
}
void SelectionRuleList::removeRow(QLineEdit* row) {
  if (committed) committed();
  const auto found = std::ranges::find(rows_, row);
  if (found == rows_.end()) return;
  rows_.erase(found);
  auto* container = row->parentWidget(); rows_layout_->removeWidget(container); container->hide(); container->deleteLater();
  if (rows_.empty()) addRow({});
  modified_ = true;
  if (edited) edited();
  if (committed) committed();
  add_->setEnabled(rows_.size() < 128);
}
bool SelectionRuleList::eventFilter(QObject* watched, QEvent* event) {
  if (event->type() == QEvent::KeyPress && static_cast<QKeyEvent*>(event)->key() == Qt::Key_Escape && modified_) {
    setModified(false); if (canceled) canceled(); return true;
  }
  return QWidget::eventFilter(watched, event);
}
}
