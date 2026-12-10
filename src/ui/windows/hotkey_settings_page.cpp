#include "hotkey_settings_page.hpp"
#include "hotkey_edit_controls.hpp"
#include "hotkey_recorder.hpp"
#include <QtCore/QSignalBlocker>
#include <QtCore/QTimer>
#include <QtGui/QResizeEvent>
#include <QtWidgets/QComboBox>
#include <QtWidgets/QHeaderView>
#include <QtWidgets/QLabel>
#include <QtWidgets/QLineEdit>
#include <QtWidgets/QTreeWidget>
#include <QtWidgets/QVBoxLayout>

namespace vecto::ui::windows {

HotkeySettingsPage::HotkeySettingsPage(QWidget* parent)
    : QWidget(parent), baseline_(hotkeys().presets()), presets_(baseline_), draft_(hotkeys().bindings()) {
  setObjectName(QStringLiteral("HotkeySettingsPage")); setProperty("hotkeyEditor", true);
  auto* layout = new QVBoxLayout(this);
  layout->setContentsMargins(0, 0, 0, 0); layout->setSpacing(6);
  auto* presets = new QHBoxLayout; presets->setSpacing(6);
  presets->addWidget(new QLabel(QStringLiteral("Preset"), this));
  preset_ = new QComboBox(this); preset_->setObjectName(QStringLiteral("HotkeyPreset"));
  preset_->setAccessibleName(QStringLiteral("Hotkey preset"));
  preset_->setMinimumContentsLength(8); preset_->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
  presets->addWidget(preset_, 1);
  const auto button = [this](const char* text, const char* name) {
    auto* result = new QPushButton(QString::fromUtf8(text), this);
    result->setObjectName(QString::fromLatin1(name)); result->setAutoDefault(false); return result;
  };
  auto* import = button("Import…", "ImportHotkeyPreset"); presets->addWidget(import);
  auto* export_button = button("Export…", "ExportHotkeyPreset"); presets->addWidget(export_button);
  auto* manage = button("…", "ManageHotkeyPresets"); manage->setFixedWidth(28);
  manage->setToolTip(QStringLiteral("Duplicate, rename or delete a user preset"));
  manage->setAccessibleName(QStringLiteral("Manage hotkey presets")); presets->addWidget(manage);
  layout->addLayout(presets);
  auto* search_row = new QHBoxLayout; search_row->setSpacing(6);
  search_ = new QLineEdit(this); search_->setObjectName(QStringLiteral("HotkeySearch"));
  // Match the command-search field: shell button padding must not enlarge Qt's
  // compact clear button below the editor's vertical center.
  search_->setStyleSheet(QStringLiteral("QLineEdit QToolButton{min-height:0;padding:0;border:0;background:transparent;}"));
  search_->setAccessibleName(QStringLiteral("Search actions or keyboard shortcuts"));
  search_->setPlaceholderText(QStringLiteral("Search actions or shortcuts, e.g. Ctrl+Z"));
  search_->setClearButtonEnabled(true); search_row->addWidget(search_, 1);
  search_recorder_ = new HotkeyRecorder(this); search_recorder_->setObjectName(QStringLiteral("HotkeySearchRecorder"));
  search_recorder_->setAccessibleName(QStringLiteral("Search by pressing a shortcut"));
  search_recorder_->set_prompt(QStringLiteral("Press shortcut…"), QStringLiteral("Click, then press a shortcut to find its assigned actions, including navigation hold keys."));
  search_row->addWidget(search_recorder_); layout->addLayout(search_row);
  auto* filters = new QHBoxLayout; filters->setSpacing(6);
  category_ = new QComboBox(this); category_->setObjectName(QStringLiteral("HotkeyCategory"));
  category_->setAccessibleName(QStringLiteral("Hotkey category"));
  category_->addItem(QStringLiteral("All categories"), QString{});
  QSet<QString> categories;
  for (const auto& command : hotkeys().commands()) categories.insert(command.category.section(QStringLiteral(" / "), 0, 0));
  auto sorted = categories.values(); sorted.sort();
  for (const auto& category : sorted) category_->addItem(category, category);
  category_->setMinimumContentsLength(8); category_->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
  filters->addWidget(category_);
  show_ = new QComboBox(this); show_->setObjectName(QStringLiteral("HotkeyShow"));
  show_->setAccessibleName(QStringLiteral("Filter shortcut assignments"));
  show_->addItems({QStringLiteral("All actions"), QStringLiteral("Assigned"), QStringLiteral("Unassigned"), QStringLiteral("Modified"), QStringLiteral("Conflicts")});
  filters->addWidget(show_);
  count_ = new QLabel(this); count_->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
  count_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred); filters->addWidget(count_, 1);
  layout->addLayout(filters);
  commands_ = new QTreeWidget(this); commands_->setObjectName(QStringLiteral("HotkeyCommands"));
  commands_->setAccessibleName(QStringLiteral("Actions, shortcuts and contexts"));
  commands_->setHeaderLabels({QStringLiteral("Action"), QStringLiteral("Shortcut"), QStringLiteral("Context")});
  commands_->setRootIsDecorated(false); commands_->setUniformRowHeights(true);
  commands_->setSelectionMode(QAbstractItemView::SingleSelection); commands_->setEditTriggers(QAbstractItemView::NoEditTriggers);
  commands_->setMinimumHeight(48); commands_->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
  commands_->header()->setSectionResizeMode(0, QHeaderView::Stretch);
  commands_->header()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
  commands_->header()->setSectionResizeMode(2, QHeaderView::Interactive); commands_->setColumnWidth(2, 170);
  for (const auto& command : hotkeys().commands()) {
    auto* row = new QTreeWidgetItem(commands_, {command.title, {}, hotkey_scope_name(command.scope)});
    row->setData(0, Qt::UserRole, command.id);
  }
  commands_->sortItems(0, Qt::AscendingOrder); layout->addWidget(commands_, 1);
  title_ = new QLabel(this); title_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
  auto title_font = title_->font(); title_font.setBold(true); title_->setFont(title_font);
  layout->addWidget(title_);
  editor_ = new HotkeyEditControls(this); layout->addWidget(editor_);
  feedback_ = new QLabel(this); feedback_->setObjectName(QStringLiteral("HotkeyConflict")); feedback_->setWordWrap(true);
  feedback_->hide(); layout->addWidget(feedback_);
  auto* resolution = new QHBoxLayout;
  reassign_ = button("Replace", "ReassignHotkey"); keep_ = button("Cancel", "KeepHotkey");
  resolution->addWidget(reassign_); resolution->addWidget(keep_); resolution->addStretch(); layout->addLayout(resolution);
  preset_help_ = new QLabel(this); preset_help_->setObjectName(QStringLiteral("HotkeyPresetStatus"));
  preset_help_->setWordWrap(true); layout->addWidget(preset_help_);
  connect(preset_, &QComboBox::currentIndexChanged, this, [this] { select_preset(); });
  connect(import, &QPushButton::clicked, this, [this] { import_preset(); });
  connect(export_button, &QPushButton::clicked, this, [this] { export_preset(); });
  connect(manage, &QPushButton::clicked, this, [this] { manage_presets(); });
  connect(search_, &QLineEdit::textChanged, this, [this] { shortcut_query_.reset(); filter(); });
  search_recorder_->recorded = [this](int key, Qt::KeyboardModifiers mods) {
    shortcut_query_ = HotkeyBinding{key, mods};
    const QSignalBlocker block(search_); search_->setText(shortcut_query_->text()); filter();
  };
  connect(category_, &QComboBox::currentIndexChanged, this, [this] { filter(); });
  connect(show_, &QComboBox::currentIndexChanged, this, [this] { filter(); });
  connect(commands_, &QTreeWidget::currentItemChanged, this, [this] { select_command(); });
  connect(commands_, &QTreeWidget::itemActivated, this, [this] { editor_->start_recording(); });
  connect(commands_, &QTreeWidget::itemClicked, this, [this](QTreeWidgetItem*, int column) { if (column == 1) editor_->start_recording(); });
  editor_->proposed = [this](HotkeyBinding value) { propose(value); };
  connect(reassign_, &QPushButton::clicked, this, [this] { if (pending_) assign(*pending_, true); });
  connect(keep_, &QPushButton::clicked, this, [this] { select_command(); });
  refresh_presets(); refresh_rows(); commands_->setCurrentItem(commands_->topLevelItem(0));
  hotkeys().observe(this, [this] {
    if (dirty()) return;
    baseline_ = presets_ = hotkeys().presets(); draft_ = hotkeys().bindings();
    refresh_presets(); refresh_rows(); select_command();
  });
  hotkeys().observe_catalog(this, [this] {
    if (property("hotkeyCatalogPending").toBool()) return;
    setProperty("hotkeyCatalogPending", true);
    QTimer::singleShot(0, this, [this] {
      setProperty("hotkeyCatalogPending", false);
      QSet<QString> listed;
      for (int i = 0; i < commands_->topLevelItemCount(); ++i)
        listed.insert(commands_->topLevelItem(i)->data(0, Qt::UserRole).toString());
      const auto resolved = hotkeys().preset_bindings(presets_, presets_.active);
      for (const auto& command : hotkeys().commands()) {
        if (listed.contains(command.id)) continue;
        auto* row = new QTreeWidgetItem(commands_, {command.title, {}, hotkey_scope_name(command.scope)});
        row->setData(0, Qt::UserRole, command.id); draft_.insert(command.id, resolved.value(command.id));
        const auto category = command.category.section(QStringLiteral(" / "), 0, 0);
        if (category_->findData(category) < 0) category_->addItem(category, category);
      }
      commands_->sortItems(0, Qt::AscendingOrder); refresh_rows();
    });
  });
}

QString HotkeySettingsPage::selected_id() const {
  const auto* item = commands_->currentItem();
  return item ? item->data(0, Qt::UserRole).toString() : QString{};
}

void HotkeySettingsPage::resizeEvent(QResizeEvent* event) {
  commands_->setColumnHidden(2, event->size().width() < 520);
  preset_help_->setVisible(event->size().height() >= 300);
  QWidget::resizeEvent(event);
}

void HotkeySettingsPage::refresh_rows() {
  for (int i = 0; i < commands_->topLevelItemCount(); ++i) {
    auto* row = commands_->topLevelItem(i);
    const auto id = row->data(0, Qt::UserRole).toString(); const auto value = draft_.value(id);
    const auto& command = hotkeys().commands()[id];
    const bool customized = value != command.defaults;
    row->setText(1, value.text());
    auto font = row->font(1); font.setBold(customized); row->setFont(1, font);
    const auto tooltip = command.category + '\n' + hotkey_scope_name(command.scope) + QStringLiteral("\nVecto: ") + command.defaults.text() +
        (customized ? QStringLiteral("\nModified in this preset") : QString{}) + '\n' + command.description;
    for (int column = 0; column < 3; ++column) row->setToolTip(column, tooltip);
  }
  filter();
}

void HotkeySettingsPage::filter() {
  const auto query = search_->text().trimmed();
  const auto words = query.simplified().split(u' ', Qt::SkipEmptyParts);
  auto shortcut = shortcut_query_;
  if (!shortcut && !query.isEmpty()) {
    auto key_text = query; key_text.remove(u' ');
    const auto sequence = QKeySequence::fromString(key_text, QKeySequence::PortableText);
    if (sequence.count() == 1 && sequence[0].key() != Qt::Key_unknown && sequence[0].key() != 0)
      shortcut = HotkeyBinding{sequence[0].key(), sequence[0].keyboardModifiers()};
  }
  const auto category = category_->currentData().toString();
  int visible{}, conflict_count{}; QTreeWidgetItem* first_visible{};
  for (int i = 0; i < commands_->topLevelItemCount(); ++i) {
    auto* row = commands_->topLevelItem(i); const auto id = row->data(0, Qt::UserRole).toString();
    const auto& command = hotkeys().commands()[id]; const auto value = draft_.value(id);
    const bool conflict = !hotkeys().conflicts(id, value, draft_).isEmpty(); conflict_count += conflict;
    bool show = category.isEmpty() || command.category.section(QStringLiteral(" / "), 0, 0) == category;
    if (shortcut) show = show && !value.empty() && value.key == shortcut->key && value.modifiers == shortcut->modifiers;
    else {
      const auto text = command.title + ' ' + command.category + ' ' + command.description + ' ' + value.text();
      for (const auto& word : words) show = show && text.contains(word, Qt::CaseInsensitive);
    }
    switch (show_->currentIndex()) {
      case 1: show = show && !value.empty(); break;
      case 2: show = show && value.empty(); break;
      case 3: show = show && value != command.defaults; break;
      case 4: show = show && conflict; break;
      default: break;
    }
    row->setHidden(!show); if (show) { ++visible; if (!first_visible) first_visible = row; }
  }
  if (!commands_->currentItem() || commands_->currentItem()->isHidden()) commands_->setCurrentItem(first_visible);
  count_->setText(QStringLiteral("%1 actions · %2").arg(visible).arg(conflict_count ? QStringLiteral("%1 conflicts").arg(conflict_count) : QStringLiteral("No conflicts")));
  count_->setToolTip(QStringLiteral("Duplicate assignments are blocked in overlapping contexts. Editing and 3D Fly shortcuts may share a key because those modes are mutually exclusive."));
}

void HotkeySettingsPage::select_command() {
  pending_.reset(); reassign_->hide(); keep_->hide(); feedback_->hide();
  const auto id = selected_id(); editor_->set_command(id, draft_.value(id));
  const auto command = hotkeys().commands().value(id);
  title_->setText(id.isEmpty() ? QStringLiteral("No matching actions") : command.title + QStringLiteral("  ·  Vecto: ") + command.defaults.text());
  title_->setToolTip(command.description);
}

void HotkeySettingsPage::propose(HotkeyBinding value) {
  const auto id = selected_id(); if (id.isEmpty()) return;
  const auto error = hotkeys().validate(id, value); const auto conflicts = hotkeys().conflicts(id, value, draft_);
  if (!error.isEmpty() || !conflicts.isEmpty()) {
    pending_ = value; editor_->set_command(id, value);
    QStringList names; for (const auto& conflict : conflicts) names.push_back(hotkeys().commands()[conflict].title);
    feedback_->setText(error.isEmpty() ? QStringLiteral("%1 is assigned to %2. Replace it? The previous assignment will be cleared.")
        .arg(value.text(), names.join(QStringLiteral(", "))) : error);
    feedback_->show(); reassign_->setVisible(error.isEmpty()); keep_->show(); return;
  }
  assign(value);
}

void HotkeySettingsPage::assign(HotkeyBinding value, bool reassign) {
  const auto id = selected_id(); if (id.isEmpty()) return;
  if (reassign) for (const auto& conflict : hotkeys().conflicts(id, value, draft_)) draft_[conflict] = {};
  draft_[id] = value; hotkeys().customize(presets_, draft_);
  refresh_presets(); refresh_rows(); select_command(); if (changed) changed();
}

bool HotkeySettingsPage::dirty() const { return presets_ != baseline_; }
QString HotkeySettingsPage::apply() {
  if (pending_) return QStringLiteral("Replace or cancel the pending shortcut assignment first.");
  if (!dirty()) return {};
  if (baseline_ != hotkeys().presets()) return QStringLiteral("Shortcuts were changed outside Settings. Reopen Settings before applying this draft.");
  const auto error = hotkeys().apply_presets(presets_);
  if (error.isEmpty()) baseline_ = presets_;
  return error;
}
}  // namespace vecto::ui::windows
