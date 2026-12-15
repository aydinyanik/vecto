#include "references_panel.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/published_frame.hpp"
#include "vecto/core/reference_commands.hpp"
#include "vecto/core/image_commands.hpp"
#include <QtGui/QHideEvent>
#include <QtGui/QShowEvent>
#include "data_source_panel.hpp"
#include "data_source_watcher.hpp"
#include "reference_preview.hpp"
#include "reference_thumbnail_delegate.hpp"
#include "file_thumbnails.hpp"
#include "../field_menu_command.hpp"
#include <QtCore/QSignalBlocker>
#include <QtGui/QFontDatabase>
#include <QtWidgets/QApplication>
#include <QtWidgets/QCheckBox>
#include <QtWidgets/QComboBox>
#include <QtWidgets/QHeaderView>
#include <QtWidgets/QStyledItemDelegate>
#include <QtWidgets/QToolButton>
#include <QtWidgets/QTreeWidget>
#include <QtWidgets/QTreeWidgetItemIterator>
#include <algorithm>
#include <array>

namespace vecto::ui::windows {
namespace {
constexpr int row_role = Qt::UserRole, use_role = Qt::UserRole + 1;
QString type_name(core::ReferenceKind kind) {
  switch (kind) {
    case core::ReferenceKind::alembic: return "3D / Alembic";
    case core::ReferenceKind::image: return "Images";
    case core::ReferenceKind::sequence: return "Image Sequences";
    case core::ReferenceKind::video: return "Video";
    case core::ReferenceKind::audio: return "Audio";
    case core::ReferenceKind::font: return "Fonts";
    case core::ReferenceKind::gltf: return "3D / glTF";
    case core::ReferenceKind::data: return "Data";
  }
  return {};
}
QString state_name(ReferenceState state) {
  switch (state) {
    case ReferenceState::available: return "Available";
    case ReferenceState::missing: return "Missing";
    case ReferenceState::changed: return "Changed";
    case ReferenceState::loading: return "Loading";
    case ReferenceState::error: return "Error";
    case ReferenceState::substituted: return "Substituted";
  }
  return {};
}
}
ReferencesPanel::ReferencesPanel(core::EditorServices& editor, std::function<void()> changed, std::function<void()> reveal, QWidget* parent)
    : QWidget(parent), editor_(editor), changed_(std::move(changed)), reveal_(std::move(reveal)) {
  setObjectName("ReferencesPanel");
  auto* layout = new QVBoxLayout(this); layout->setContentsMargins(6, 6, 6, 6); layout->setSpacing(5);
  auto* search_row = new QHBoxLayout;
  search_ = new QLineEdit; search_->setObjectName("referenceSearch"); search_->setPlaceholderText("Search name, path or owner…");
  search_->setAccessibleName("Search references"); search_->setClearButtonEnabled(true);
  types_ = new QComboBox; types_->addItem("All types", -1);
  for (int i = 0; i <= static_cast<int>(core::ReferenceKind::data); ++i)
    types_->addItem(type_name(static_cast<core::ReferenceKind>(i)), i);
  types_->setAccessibleName("Reference type filter");
  actions_ = new QToolButton; actions_->setText("Actions ▾"); actions_->setAccessibleName("Reference actions");
  search_row->addWidget(search_, 1); search_row->addWidget(types_); search_row->addWidget(actions_); layout->addLayout(search_row);
  auto* filters = new QHBoxLayout;
  states_ = new QComboBox; states_->addItem("All statuses", -1); states_->addItem("Problems only", -2);
  for (int i = 0; i < 6; ++i) states_->addItem(state_name(static_cast<ReferenceState>(i)), i);
  states_->setAccessibleName("Reference status filter");
  selection_only_ = new QCheckBox("Scene selection");
  view_ = new QComboBox; view_->setObjectName("referenceViewMode"); view_->setAccessibleName("Reference organization view");
  view_->addItems({"Folders", "By type"});
  auto* new_folder = new QToolButton; new_folder->setObjectName("referenceNewFolder");
  set_icon_button(new_folder, QStringLiteral("folder-plus"), "New folder (Ctrl+Shift+N)");
  filters->addWidget(states_); filters->addWidget(selection_only_); filters->addStretch(); filters->addWidget(view_); filters->addWidget(new_folder); layout->addLayout(filters);
  tree_ = new ReferenceTree; tree_->setObjectName("referencesTree"); tree_->setAccessibleName("Scene external references");
  tree_->move_rows = [this](const auto& items, auto* parent, int index) { return move_rows(items, parent, index); };
  tree_->create_folder = [this] { create_folder(); }; tree_->remove_folders = [this] { remove_folders(); };
  tree_->setHeaderLabels({"Source / usage", "Status", "Uses", "Path mode", "Path"});
  tree_->setSelectionMode(QAbstractItemView::ExtendedSelection); tree_->setUniformRowHeights(false);
  tree_->setEditTriggers(QAbstractItemView::DoubleClicked | QAbstractItemView::EditKeyPressed);
  auto* delegate = new ReferenceThumbnailDelegate(tree_);
  thumbnails_ = new FileThumbnails(this, 1); thumbnails_->updated = [this] { tree_->viewport()->update(); };
  delegate->thumbnail = [this](int row, int side) {
    if (row < 0 || std::size_t(row) >= rows_.size() || !thumbnail_document_) return QPixmap{};
    if (rows_[std::size_t(row)].kind == core::ReferenceKind::data) return data_thumbnail(side);
    const auto input = preview_input(std::size_t(row));
    auto key = QString::fromStdString(document_.text() + rows_[std::size_t(row)].key);
    if (!input.reference.uses.empty()) if (const auto* image = input.document->raster.find_image(input.reference.uses.front().owner))
      key += ':' + QString::fromStdString(core::image_decode_settings(*image));
    for (const auto& font : input.fonts.blobs) key += ':' + QString::number(font->fingerprint);
    return thumbnails_->thumbnail(key, side, [input](int size, std::stop_token stop) { return reference_preview_thumbnail(input, size, stop); });
  };
  delegate->preview = [this](int row, QPoint position) {
    if (row < 0 || std::size_t(row) >= rows_.size()) return;
    if (rows_[std::size_t(row)].kind == core::ReferenceKind::data) {
      open_data_preview(std::size_t(row), position + QPoint(12, 8));
      return;
    }
    if (!preview_) preview_ = new ReferencePreview(this);
    preview_->open(preview_input(std::size_t(row)), position + QPoint(12, 8));
  };
  tree_->setItemDelegate(delegate); tree_->setContextMenuPolicy(Qt::CustomContextMenu);
  tree_->header()->setStretchLastSection(false); tree_->header()->setSectionResizeMode(QHeaderView::Interactive);
  const std::array<int, 5> widths{224, 98, 45, 88, 320};
  for (int i = 0; i < 5; ++i) tree_->setColumnWidth(i, widths[static_cast<std::size_t>(i)]);
  layout->addWidget(tree_, 1);
  scope_ = new QComboBox; scope_->addItems({"All usages of selected sources", "Only selected usages"});
  scope_->setAccessibleName("Relink scope");
  scope_->setToolTip("Select a source to affect all its users. For selected usages, select usage rows or select owners in the scene.");
  layout->addWidget(scope_);
  path_ = new ReferencePathField; layout->addWidget(path_);
  path_->browse = [this] { browse(); };
  path_->commit = [this](const QString& path) { relink_uses(selected_uses(), path); };
  details_ = new QLabel; details_->setTextFormat(Qt::PlainText); details_->setWordWrap(true); details_->setTextInteractionFlags(Qt::TextSelectableByMouse); layout->addWidget(details_);
  auto* footer = new QHBoxLayout;
  status_ = new QLabel; status_->setWordWrap(true); status_->setTextFormat(Qt::PlainText); footer->addWidget(status_, 1);
  cancel_ = new QToolButton; cancel_->setText("Cancel"); cancel_->hide(); footer->addWidget(cancel_); layout->addLayout(footer);
  connect(search_, &QLineEdit::textChanged, this, [this] { filter(); });
  connect(types_, qOverload<int>(&QComboBox::currentIndexChanged), this, [this] { filter(); });
  connect(states_, qOverload<int>(&QComboBox::currentIndexChanged), this, [this] { filter(); });
  connect(selection_only_, &QCheckBox::toggled, this, [this] { filter(); });
  connect(view_, qOverload<int>(&QComboBox::currentIndexChanged), this, [this] { rebuild(); });
  connect(new_folder, &QToolButton::clicked, this, [this] { create_folder(); });
  connect(scope_, qOverload<int>(&QComboBox::currentIndexChanged), this, [this] { update_selection(); });
  connect(tree_, &QTreeWidget::itemSelectionChanged, this, [this] { if (!updating_) update_selection(); });
  connect(tree_, &QTreeWidget::itemClicked, this, [this](QTreeWidgetItem* item) { if (!updating_) select_reader(item); });
  connect(tree_, &QTreeWidget::customContextMenuRequested, this, [this](const QPoint& point) { menu(tree_->viewport()->mapToGlobal(point)); });
  connect(actions_, &QToolButton::clicked, this, [this] { menu(actions_->mapToGlobal(QPoint(0, actions_->height()))); });
  connect(cancel_, &QToolButton::clicked, this, [this] { pending_.reset(); job_.cancel(); });
  connect(tree_, &QTreeWidget::itemChanged, this, [this](QTreeWidgetItem* item, int column) {
    if (!updating_ && column == 0 && item->data(0, kReferenceFolderRole).isValid()) { rename_folder(item); return; }
    if (updating_ || column != 4 || !item->data(0, row_role).isValid()) return;
    const auto row = static_cast<std::size_t>(item->data(0, row_role).toInt()); if (row >= rows_.size()) return;
    auto uses = rows_[row].uses;
    const auto usage = item->data(0, use_role).toInt();
    if (scope_->currentIndex() == 1) {
      if (usage >= 0) uses = {uses[static_cast<std::size_t>(usage)]};
      else std::erase_if(uses, [&](const auto& use) { return std::ranges::find(editor_.session.selection().ordered, use.owner) == editor_.session.selection().ordered.end(); });
    }
    relink_uses(std::move(uses), item->text(4)); force_rebuild_ = true;
  });
  // The job poll runs only while a reference task is active; idle checks follow
  // document refreshes, so an idle panel causes no periodic wakeups.
  clock_.start(); timer_.setInterval(100); connect(&timer_, &QTimer::timeout, this, [this] { poll(); });
  scan_timer_.setSingleShot(true); connect(&scan_timer_, &QTimer::timeout, this, [this] { idle_work(); });
  // Data Source reloads (7): file watching, Always On reloads and Reload requests.
  data_watcher_ = new DataSourceWatcher(editor_, [this] {
    update_data_rows();
    if (changed_) changed_();
  }, this);
  data_watcher_->touched = [this] {
    scan_after_ = 0;
    idle_work();
  };
  data_watcher_->message = [this](const QString& text) { message(text); };
  refresh();
}
void ReferencesPanel::message(const QString& text) { status_->setText(text); }
ReferencePreviewInput ReferencesPanel::preview_input(std::size_t row) const {
  ReferencePreviewInput input; input.document = thumbnail_document_; input.reference = rows_[row];
  if (!input.reference.uses.empty()) {
    const auto& owner = input.reference.uses.front().owner;
    if (const auto* image = input.document->raster.find_image(owner); image && !image->video) input.pixels = editor_.frame.image_pixels(*image);
    if (const auto* sound = input.document->find_sound(owner)) input.audio = editor_.frame.sound_audio(sound->sound_audio.source);
    if (input.reference.kind == core::ReferenceKind::font) input.fonts = editor_.frame.accepted_text_fonts(owner);
  }
  return input;
}
ReferenceFontResources ReferencesPanel::fonts() const {
  ReferenceFontResources result;
  for (const auto& text : editor_.session.document().texts()) result[text.id.text()] = editor_.frame.accepted_text_fonts(text.id);
  return result;
}
void ReferencesPanel::refresh() {
  const bool changed_document = document_ != editor_.session.document().id() || session_ != editor_.session.document_session_generation();
  if (changed_document) {
    if (preview_) preview_->close();
    thumbnails_->cancel_pending();
    document_ = editor_.session.document().id(); session_ = editor_.session.document_session_generation();
    health_.clear(); attempted_fonts_.clear(); force_rebuild_ = true; scan_after_ = 0;
    if (task_ != Task::idle) { pending_.reset(); job_.cancel(); }
  }
  if (revision_ != editor_.session.document().mutation_revision() || document_path_ != editor_.references.document_path() ||
      saved_organization_ != editor_.session.document().reference_organization()) force_rebuild_ = true;
  if (force_rebuild_) {
    auto* focus = QApplication::focusWidget();
    if (!tree_->dragging() && !(focus && tree_->isAncestorOf(focus) && qobject_cast<QLineEdit*>(focus))) {
      revision_ = editor_.session.document().mutation_revision(); document_path_ = editor_.references.document_path();
      rows_ = core::external_references(editor_.session.document()); rebuild(); force_rebuild_ = false; scan_after_ = 0;
    }
  }
  if (selection_ != editor_.session.selection().ordered) { selection_ = editor_.session.selection().ordered; filter(); update_selection(); }
  data_watcher_->refresh();
  update_data_rows();
  idle_work();
}
void ReferencesPanel::update_health() {
  const QSignalBlocker blocker(tree_);
  for (QTreeWidgetItemIterator it(tree_); *it; ++it) {
    auto* item = *it;
    if (!item->data(0, row_role).isValid() || item->data(0, use_role).toInt() != -1) continue;
    const auto row = static_cast<std::size_t>(item->data(0, row_role).toInt());
    const auto found = health_.find(rows_[row].key);
    item->setText(1, state_name(found == health_.end() ? ReferenceState::loading : found->second.state));
    if (found != health_.end()) item->setToolTip(1, QString::fromStdString(found->second.message));
  }
  update_data_rows();
}
std::vector<core::ReferenceUse> ReferencesPanel::selected_uses() const {
  std::vector<core::ReferenceUse> result;
  const auto append = [&](const auto& self, QTreeWidgetItem* item) -> void {
    for (auto* ancestor = item; ancestor; ancestor = ancestor->parent()) if (ancestor->isHidden()) return;
    if (!item->data(0, row_role).isValid()) {
      for (int i = 0; i < item->childCount(); ++i) self(self, item->child(i));
      return;
    }
    const auto& row = rows_[static_cast<std::size_t>(item->data(0, row_role).toInt())]; const auto usage = item->data(0, use_role).toInt();
    for (std::size_t i = 0; i < row.uses.size(); ++i) {
      const auto& use = row.uses[i];
      if (scope_->currentIndex() == 1 && (usage >= 0 ? i != static_cast<std::size_t>(usage) : std::ranges::find(editor_.session.selection().ordered, use.owner) == editor_.session.selection().ordered.end())) continue;
      if (std::ranges::find(result, use) == result.end()) result.push_back(use);
    }
  };
  for (auto* item : tree_->selectedItems()) append(append, item);
  return result;
}
std::vector<core::ExternalReference> ReferencesPanel::selected_sources() const {
  std::vector<core::ExternalReference> result;
  for (const auto& use : selected_uses()) if (const auto* row = reference(use); row && std::ranges::none_of(result, [&](const auto& existing) { return existing.key == row->key; })) result.push_back(*row);
  return result;
}
const core::ExternalReference* ReferencesPanel::reference(const core::ReferenceUse& use) const {
  for (const auto& row : rows_) if (std::ranges::find(row.uses, use) != row.uses.end()) return &row;
  return nullptr;
}
void ReferencesPanel::update_selection() {
  const auto uses = selected_uses(); QString binding, resolved, stored; bool mixed{}, initialized{};
  for (const auto& use : uses) {
    const auto source = core::reference_path_edit(editor_.session.document(), use);
    binding += QString::fromStdString(use.owner.text() + use.slot + use.font_style) + '\n';
    const auto value = QString::fromStdString(core::stored_reference_path(source.locator, source.relative_path, editor_.references.document_path()));
    if (!initialized) { resolved = QString::fromStdString(source.locator); stored = value; initialized = true; }
    else mixed |= stored != value;
  }
  path_->value(stored, resolved, mixed, binding); path_->setEnabled(!uses.empty()); path_->pending(pending_.has_value() || (task_ != Task::idle && task_ != Task::scan));
  const auto rows = selected_sources();
  if (rows.size() == 1) {
    const auto found = health_.find(rows.front().key);
    details_->setText(QString::fromStdString(found == health_.end() ? rows.front().details : found->second.message));
  } else details_->setText(uses.empty() ? "Expand a source to inspect its users. Double-click a path to edit it." : QString("%1 sources · %2 usages will be edited").arg(rows.size()).arg(uses.size()));
}
void ReferencesPanel::start(Task task, ReferenceJob::Work work, QString label) {
  if (task_ == Task::scan && task != Task::scan && !pending_) {
    pending_ = Pending{task, std::move(work), label, editor_.session.document_session_generation(), editor_.session.document().mutation_revision()};
    job_.cancel(); cancel_->show(); message(label + "…"); update_selection(); return;
  }
  if (task_ != Task::idle) { message("Finish or cancel the current reference task first."); return; }
  task_ = task; job_label_ = label; job_session_ = editor_.session.document_session_generation(); job_revision_ = editor_.session.document().mutation_revision();
  job_.start(std::move(work)); timer_.start(); cancel_->setVisible(task != Task::scan); message(label + "…"); update_selection();
}
void ReferencesPanel::poll() {
  auto result = job_.take();
  if (!result) return;
  {
    const auto task = task_; task_ = Task::idle; cancel_->hide();
    if (pending_) {
      auto pending = std::move(*pending_); pending_.reset();
      if (pending.session == editor_.session.document_session_generation() && pending.revision == editor_.session.document().mutation_revision())
        start(pending.task, std::move(pending.work), std::move(pending.label));
      else { message("Document changed before the task started. Retry the reference task."); timer_.stop(); }
      return;
    }
    const bool stale = job_session_ != editor_.session.document_session_generation() || job_revision_ != editor_.session.document().mutation_revision();
    if (result->cancelled) message("Reference task cancelled.");
    else if (stale) {
      if (task == Task::restore) attempted_fonts_.clear();
      message("Document changed during preparation. Retry the reference task." +
          (result->collected_folder.empty() ? QString{} : " Copied assets remain in " + QString::fromStdString(result->collected_folder)));
    }
    else if (!result->error.empty()) { message(QString::fromStdString(result->error)); path_->error(QString::fromStdString(result->error)); }
    else if (task == Task::scan) {
      health_ = std::move(result->health);
      for (const auto& key : outdated_health_) health_.erase(key);
      update_health();
      filter();
      message(QString("%1 external sources · hidden and disabled objects included").arg(rows_.size()));
    }
    else if (task == Task::find) choose_matches(std::move(result->matches));
    else {
      for (auto& [key, pixels] : result->pixels) editor_.images.publish_image(key, std::move(pixels));
      auto applied = editor_.references.apply_reference_changes(std::move(result->changes), job_label_.toUtf8().toStdString(), task == Task::restore);
      if (applied.ok && !result->data_edits.empty() && !prepare_data(result->data_edits, job_label_)) applied = {false, "Data Sources were not relinked"};
      if (!applied.ok) { message(QString::fromStdString(applied.message) + (result->collected_folder.empty() ? QString{} : " Copied assets remain in " + QString::fromStdString(result->collected_folder))); path_->error(QString::fromStdString(applied.message)); }
      else { path_->error({}); health_.clear(); force_rebuild_ = true; changed_(); message(result->collected_folder.empty() ? job_label_ + " complete" : "Assets collected to " + QString::fromStdString(result->collected_folder) + ". Save the document to persist its links."); }
    }
    if (task == Task::scan) outdated_health_.clear();
    scan_after_ = clock_.elapsed() + 2500; update_selection();
  }
  if (task_ == Task::idle) timer_.stop();
  refresh();
}
void ReferencesPanel::showEvent(QShowEvent* event) { QWidget::showEvent(event); idle_work(); }
void ReferencesPanel::hideEvent(QHideEvent* event) { scan_timer_.stop(); QWidget::hideEvent(event); }
// Restores missing linked fonts (also while hidden) and, while visible,
// rescans reference health every 2.5 s.
void ReferencesPanel::idle_work() {
  if (task_ != Task::idle || editor_.session.transaction_active()) return;
  std::vector<core::ReferencePathEdit> restore;
  for (const auto& row : rows_) if (row.kind == core::ReferenceKind::font && !row.locator.empty()) {
    if (attempted_fonts_.contains(row.key)) continue;
    for (const auto& use : row.uses) if (const auto* text = editor_.session.document().find_text(use.owner))
      for (const auto& link : text->linked_fonts) if (link.family == use.slot && link.style == use.font_style && !link.resource)
        restore.push_back({use, link.locator, link.relative_path});
    attempted_fonts_.insert(row.key);
    if (!restore.empty()) break; // A missing font must not prevent other sources from loading.
  }
  if (!restore.empty()) {
    start(Task::restore, [document = editor_.session.document(), restore = std::move(restore)](auto stop) { return prepare_references(document, restore, false, stop); }, "Loading linked fonts"); return;
  }
  if (rows_.empty() || !isVisible()) return;
  if (const auto wait = scan_after_ - clock_.elapsed(); wait > 0) { scan_timer_.start(static_cast<int>(wait)); return; }
  scan_after_ = clock_.elapsed() + 2500;
  std::set<std::string> families;
  for (const auto& family : QFontDatabase::families()) families.insert(family.toUtf8().toStdString());
  start(Task::scan, [document = editor_.session.document(), rows = rows_, health = health_, families = std::move(families), resources = fonts()](auto stop) {
    return scan_references(document, rows, health, families, resources, stop);
  }, "Checking references");
}
} // namespace vecto::ui::windows
