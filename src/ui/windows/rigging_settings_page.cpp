#include "rigging_settings_page.hpp"

#include "attribute_help.hpp"
#include "file_browser_dialog.hpp"
#include "product_dialog.hpp"
#include "rig_synonym_settings.hpp"

#include <QtCore/QFile>
#include <QtCore/QSaveFile>
#include <QtCore/QTimer>
#include <QtWidgets/QHBoxLayout>
#include <QtWidgets/QHeaderView>
#include <QtWidgets/QLabel>
#include <QtWidgets/QLineEdit>
#include <QtWidgets/QPushButton>
#include <QtWidgets/QScrollArea>
#include <QtWidgets/QTreeWidget>
#include <QtWidgets/QVBoxLayout>

#include <string>
#include <vector>

namespace vecto::ui::windows {
namespace {

// The JSON decoder's label limit (rig_name_words.cpp).
constexpr qsizetype kMaximumLabelBytes = 64;
constexpr qint64 kMaximumListFileBytes = 8 * 1024 * 1024;

QString text_of(const std::string& text) { return QString::fromStdString(text); }

QString joined(const std::vector<std::string>& words) {
  QStringList parts;
  for (const auto& word : words) parts.push_back(text_of(word));
  return parts.join(QStringLiteral(", "));
}

std::vector<std::string> split_words(const QString& text) {
  std::vector<std::string> words;
  for (const auto& part : text.split(QLatin1Char(','))) {
    const auto word = part.trimmed();
    if (!word.isEmpty()) words.push_back(word.toStdString());
  }
  return words;
}

QTreeWidgetItem* editable_row(QTreeWidget* table, const QStringList& columns) {
  auto* row = new QTreeWidgetItem(table, columns);
  row->setFlags(row->flags() | Qt::ItemIsEditable);
  return row;
}

QTreeWidget* word_table(QWidget* parent, const QString& name, const QString& accessible, const QStringList& headers) {
  auto* table = new QTreeWidget(parent);
  table->setObjectName(name);
  table->setAccessibleName(accessible);
  table->setHeaderLabels(headers);
  table->setRootIsDecorated(false);
  table->setUniformRowHeights(true);
  table->setSelectionMode(QAbstractItemView::ExtendedSelection);
  table->setEditTriggers(QAbstractItemView::DoubleClicked | QAbstractItemView::EditKeyPressed |
                         QAbstractItemView::SelectedClicked);
  table->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
  const int last = int(headers.size()) - 1;
  for (int column = 0; column < last; ++column) {
    table->header()->setSectionResizeMode(column, QHeaderView::Interactive);
    table->setColumnWidth(column, 130);
  }
  table->header()->setSectionResizeMode(last, QHeaderView::Stretch);
  bind_attribute_help(table, name);
  return table;
}

QPushButton* page_button(QWidget* parent, const QString& label, const QString& help) {
  auto* button = new QPushButton(label, parent);
  button->setObjectName(help);
  button->setAutoDefault(false);
  bind_attribute_help(button, help);
  return button;
}

QLabel* subheading(QWidget* parent, const QString& text) {
  auto* label = new QLabel(text, parent);
  auto font = label->font();
  font.setBold(true);
  label->setFont(font);
  return label;
}

QLabel* help_label(QWidget* parent, const QString& text) {
  auto* label = new QLabel(text, parent);
  label->setObjectName(QStringLiteral("SettingsHelp"));
  label->setWordWrap(true);
  return label;
}

// A row's label column: trimmed, within the decoder's limit.
bool read_label(const QTreeWidgetItem* row, int column, std::string& out) {
  const auto text = row->text(column).trimmed();
  if (text.toUtf8().size() > kMaximumLabelBytes) return false;
  out = text.toStdString();
  return true;
}

}  // namespace

RiggingSettingsPage::RiggingSettingsPage(QWidget* parent) : QWidget(parent), saved_(installed_rig_synonyms()) {
  auto* layout = new QVBoxLayout(this);
  layout->setContentsMargins(0, 0, 8, 8);
  layout->setSpacing(12);
  auto* title = new QLabel(QStringLiteral("Rigging"), this);
  title->setObjectName(QStringLiteral("SettingsHeading"));
  layout->addWidget(title);
  layout->addWidget(subheading(this, QStringLiteral("Name Synonyms")));
  auto* description = new QLabel(QStringLiteral(
      "Suggest Chains reads part names with this list: words that mean the same part, and the chain a run "
      "of such parts makes. It is yours, not the document's: definitions you build with it play the same "
      "on every machine. Double-click a cell to edit it; separate synonyms with commas."), this);
  description->setWordWrap(true);
  layout->addWidget(description);

  groups_ = word_table(this, QStringLiteral("rigging.synonyms.groups"), QStringLiteral("Part words, chains and synonyms"),
                       {QStringLiteral("Word"), QStringLiteral("Chain"), QStringLiteral("Synonyms")});
  groups_->setMinimumHeight(220);
  layout->addWidget(groups_, 3);
  auto* group_buttons = new QHBoxLayout;
  auto* add_group = page_button(this, QStringLiteral("Add Word"), QStringLiteral("rigging.synonyms.add"));
  auto* remove_group = page_button(this, QStringLiteral("Remove"), QStringLiteral("rigging.synonyms.remove"));
  group_buttons->addWidget(add_group);
  group_buttons->addWidget(remove_group);
  group_buttons->addStretch();
  layout->addLayout(group_buttons);

  layout->addWidget(subheading(this, QStringLiteral("Qualifiers")));
  layout->addWidget(help_label(this, QStringLiteral(
      "Words that sort chains of one kind, such as front and hind legs.")));
  qualifiers_ = word_table(this, QStringLiteral("rigging.synonyms.qualifiers"), QStringLiteral("Qualifiers and synonyms"),
                           {QStringLiteral("Word"), QStringLiteral("Synonyms")});
  qualifiers_->setMinimumHeight(110);
  layout->addWidget(qualifiers_, 1);
  auto* qualifier_buttons = new QHBoxLayout;
  auto* add_qualifier = page_button(this, QStringLiteral("Add Qualifier"), QStringLiteral("rigging.synonyms.qualifier.add"));
  auto* remove_qualifier =
      page_button(this, QStringLiteral("Remove"), QStringLiteral("rigging.synonyms.qualifier.remove"));
  qualifier_buttons->addWidget(add_qualifier);
  qualifier_buttons->addWidget(remove_qualifier);
  qualifier_buttons->addStretch();
  layout->addLayout(qualifier_buttons);

  auto* ignored_row = new QHBoxLayout;
  auto* ignored_label = new QLabel(QStringLiteral("Ignored words"), this);
  ignored_ = new QLineEdit(this);
  ignored_->setObjectName(QStringLiteral("rigging.synonyms.ignored"));
  ignored_->setAccessibleName(ignored_label->text());
  ignored_->setPlaceholderText(QStringLiteral("jnt, ctrl, grp"));
  bind_attribute_help(ignored_, QStringLiteral("rigging.synonyms.ignored"));
  ignored_label->setBuddy(ignored_);
  ignored_row->addWidget(ignored_label);
  ignored_row->addWidget(ignored_, 1);
  layout->addLayout(ignored_row);

  auto* list_buttons = new QHBoxLayout;
  auto* import = page_button(this, QStringLiteral("Import…"), QStringLiteral("rigging.synonyms.import"));
  auto* export_button = page_button(this, QStringLiteral("Export…"), QStringLiteral("rigging.synonyms.export"));
  auto* restore = page_button(this, QStringLiteral("Restore Starter List"), QStringLiteral("rigging.synonyms.restore"));
  list_buttons->addWidget(import);
  list_buttons->addWidget(export_button);
  list_buttons->addStretch();
  list_buttons->addWidget(restore);
  layout->addLayout(list_buttons);
  feedback_ = help_label(this, {});
  feedback_->setObjectName(QStringLiteral("RiggingSynonymsStatus"));
  feedback_->hide();
  layout->addWidget(feedback_);

  show_list(saved_);

  const auto selection_buttons = [](QTreeWidget* table, QPushButton* remove) {
    remove->setEnabled(false);
    connect(table, &QTreeWidget::itemSelectionChanged, remove,
            [table, remove] { remove->setEnabled(!table->selectedItems().isEmpty()); });
  };
  selection_buttons(groups_, remove_group);
  selection_buttons(qualifiers_, remove_qualifier);
  connect(add_group, &QPushButton::clicked, this, [this] { add_row(groups_); });
  connect(remove_group, &QPushButton::clicked, this, [this] { remove_rows(groups_); });
  connect(add_qualifier, &QPushButton::clicked, this, [this] { add_row(qualifiers_); });
  connect(remove_qualifier, &QPushButton::clicked, this, [this] { remove_rows(qualifiers_); });
  connect(groups_, &QTreeWidget::itemChanged, this, [this] { notify(); });
  connect(qualifiers_, &QTreeWidget::itemChanged, this, [this] { notify(); });
  connect(ignored_, &QLineEdit::textChanged, this, [this] { notify(); });
  connect(import, &QPushButton::clicked, this, [this] { import_list(); });
  connect(export_button, &QPushButton::clicked, this, [this] { export_list(); });
  connect(restore, &QPushButton::clicked, this, [this] {
    show_list(core::starter_rig_synonyms());
    show_feedback(QStringLiteral("The starter list is shown. Apply or Save to use it."));
    notify();
  });
}

void RiggingSettingsPage::show_list(const core::RigSynonyms& synonyms) {
  loading_ = true;
  groups_->clear();
  for (const auto& group : synonyms.groups)
    editable_row(groups_, {text_of(group.word), text_of(group.chain), joined(group.synonyms)});
  qualifiers_->clear();
  for (const auto& qualifier : synonyms.qualifiers)
    editable_row(qualifiers_, {text_of(qualifier.word), joined(qualifier.synonyms)});
  ignored_->setText(joined(synonyms.ignored));
  ignored_->setCursorPosition(0);  // show the list from its start
  loading_ = false;
}

std::optional<core::RigSynonyms> RiggingSettingsPage::edited(QString& error) const {
  core::RigSynonyms result;
  std::size_t words = 0;
  for (int index = 0; index < groups_->topLevelItemCount(); ++index) {
    const auto* row = groups_->topLevelItem(index);
    core::RigSynonymGroup group;
    if (!read_label(row, 0, group.word) || !read_label(row, 1, group.chain)) {
      error = QStringLiteral("Word row %1: words and chains are limited to %2 characters.").arg(index + 1).arg(kMaximumLabelBytes);
      return std::nullopt;
    }
    group.synonyms = split_words(row->text(2));
    if (group.word.empty() && group.chain.empty() && group.synonyms.empty()) continue;  // a blank added row
    if (group.word.empty()) {
      error = QStringLiteral("Word row %1 has synonyms but no Word. Enter the word they mean, or remove the row.")
                  .arg(index + 1);
      return std::nullopt;
    }
    words += group.synonyms.size();
    result.groups.push_back(std::move(group));
  }
  for (int index = 0; index < qualifiers_->topLevelItemCount(); ++index) {
    const auto* row = qualifiers_->topLevelItem(index);
    core::RigQualifier qualifier;
    if (!read_label(row, 0, qualifier.word)) {
      error = QStringLiteral("Qualifier row %1: words are limited to %2 characters.").arg(index + 1).arg(kMaximumLabelBytes);
      return std::nullopt;
    }
    qualifier.synonyms = split_words(row->text(1));
    if (qualifier.word.empty() && qualifier.synonyms.empty()) continue;
    if (qualifier.word.empty()) {
      error = QStringLiteral("Qualifier row %1 has synonyms but no Word. Enter the word they mean, or remove the row.")
                  .arg(index + 1);
      return std::nullopt;
    }
    words += qualifier.synonyms.size();
    result.qualifiers.push_back(std::move(qualifier));
  }
  result.ignored = split_words(ignored_->text());
  words += result.ignored.size();
  if (result.groups.size() > core::kMaximumRigSynonymGroups || result.qualifiers.size() > core::kMaximumRigSynonymGroups) {
    error = QStringLiteral("The list holds more than %1 words or qualifiers.").arg(core::kMaximumRigSynonymGroups);
    return std::nullopt;
  }
  if (words > core::kMaximumRigSynonymWords) {
    error = QStringLiteral("The list holds more than %1 synonyms.").arg(core::kMaximumRigSynonymWords);
    return std::nullopt;
  }
  // Through the file format, so synonyms compare as Suggest Chains reads them (case and
  // separators dropped, duplicates removed).
  std::string decode_error;
  auto normalised = core::decode_rig_synonyms(core::encode_rig_synonyms(result), decode_error);
  if (!normalised) {
    error = QStringLiteral("The synonym list is not valid: ") + text_of(decode_error);
    return std::nullopt;
  }
  return normalised;
}

bool RiggingSettingsPage::dirty() const {
  QString error;
  const auto list = edited(error);
  return !list || *list != saved_;
}

QString RiggingSettingsPage::apply() {
  QString error;
  const auto list = edited(error);
  if (!list) return QStringLiteral("Rigging: ") + error + QStringLiteral(" Nothing was saved.");
  if (*list == saved_) return {};
  if (!install_rig_synonyms(*list))
    return QStringLiteral("Could not save the synonym list. Check that your settings folder is writable.");
  saved_ = *list;
  feedback_->hide();
  return {};
}

void RiggingSettingsPage::add_row(QTreeWidget* table) {
  loading_ = true;
  auto* row = editable_row(table, QStringList(table->columnCount()));
  loading_ = false;
  table->setCurrentItem(row);
  table->scrollToItem(row);
  table->editItem(row, 0);
  notify();
}

void RiggingSettingsPage::remove_rows(QTreeWidget* table) {
  const auto selected = table->selectedItems();
  if (selected.isEmpty()) return;
  for (auto* row : selected) delete row;
  notify();
}

void RiggingSettingsPage::import_list() {
  const auto path = run_file_browser(this, {FileBrowserMode::open, QStringLiteral("Import Name Synonyms"),
      QStringLiteral("Vecto Synonym Lists (*.vecto-synonyms.json);;JSON (*.json)"), {}, {}});
  if (path.isEmpty()) return;
  QFile file(path);
  QString error;
  std::optional<core::RigSynonyms> imported;
  if (!file.open(QIODevice::ReadOnly)) {
    error = QStringLiteral("Could not open this file: ") + file.errorString();
  } else if (file.size() > kMaximumListFileBytes) {
    error = QStringLiteral("This file is too large to be a synonym list.");
  } else {
    std::string decode_error;
    imported = core::decode_rig_synonyms(file.readAll().toStdString(), decode_error);
    if (!imported) error = text_of(decode_error) + QStringLiteral(". Export a list from Settings › Rigging to share it.");
  }
  if (!imported) {
    show_message(this, DialogTone::warning, QStringLiteral("Import Name Synonyms"),
                 QStringLiteral("Your list is unchanged. ") + error);
    return;
  }
  show_list(*imported);
  show_feedback(QStringLiteral("Imported %1 words. Apply or Save to use the list.").arg(imported->groups.size()));
  notify();
}

void RiggingSettingsPage::export_list() {
  QString error;
  const auto list = edited(error);
  if (!list) {
    show_feedback(QStringLiteral("Fix the list before exporting it. ") + error);
    return;
  }
  auto path = run_file_browser(this, {FileBrowserMode::save, QStringLiteral("Export Name Synonyms"),
      QStringLiteral("Vecto Synonym Lists (*.vecto-synonyms.json)"), {}, QStringLiteral("Name Synonyms.vecto-synonyms.json")});
  if (path.isEmpty()) return;
  if (!path.endsWith(QStringLiteral(".json"), Qt::CaseInsensitive)) path += QStringLiteral(".vecto-synonyms.json");
  const auto bytes = QByteArray::fromStdString(core::encode_rig_synonyms(*list));
  QSaveFile file(path);
  if (!file.open(QIODevice::WriteOnly) || file.write(bytes) != bytes.size() || !file.commit()) {
    show_feedback(QStringLiteral("Could not export the list: ") + file.errorString());
    return;
  }
  show_feedback(QStringLiteral("Exported the list as shown here."));
}

void RiggingSettingsPage::show_feedback(const QString& text) {
  feedback_->setText(text);
  feedback_->show();
  // The message sits below the buttons the user just pressed; once laid out, scroll it into view.
  QTimer::singleShot(0, feedback_, [label = feedback_] {
    for (auto* parent = label->parentWidget(); parent; parent = parent->parentWidget()) {
      if (auto* scroll = qobject_cast<QScrollArea*>(parent)) {
        scroll->ensureWidgetVisible(label);
        return;
      }
    }
  });
}

void RiggingSettingsPage::notify() {
  if (!loading_ && changed) changed();
}

}  // namespace vecto::ui::windows
