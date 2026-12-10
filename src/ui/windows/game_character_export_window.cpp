#include "game_character_export_window.hpp"

#include "attribute_help.hpp"
#include "attribute_tabs.hpp"  // GAME-041
#include "attribute_tooltips.hpp"
#include "file_browser_dialog.hpp"
#include "game_character_preview_page.hpp"  // GAME-041
#include "lottie_rasterizer.hpp"
#include "vecto/application/game_character_preview.hpp"  // GAME-041
#include "vecto/application/game_character_corrections.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/group_intent.hpp"
#include "vecto/core/session_commands.hpp"

#include <QtCore/QCoreApplication>
#include <QtCore/QDir>
#include <QtCore/QEvent>
#include <QtCore/QStringList>
#include <QtCore/QTimer>
#include <QtWidgets/QComboBox>
#include <QtWidgets/QGridLayout>
#include <QtWidgets/QHBoxLayout>
#include <QtWidgets/QLabel>
#include <QtWidgets/QLineEdit>
#include <QtWidgets/QProgressBar>
#include <QtWidgets/QPushButton>
#include <QtWidgets/QTabBar>  // GAME-041
#include <QtWidgets/QTreeWidget>
#include <QtWidgets/QVBoxLayout>

#include <algorithm>

namespace vecto::ui::windows {
namespace {
QString text_of(std::string_view text) { return QString::fromUtf8(text.data(), qsizetype(text.size())); }
QString path_text(const std::filesystem::path& path) { return QString::fromStdU16String(path.u16string()); }

// Drops the dialog's own "close with this result" handler: these actions keep the window open.
QPushButton* keep_open(QPushButton* button, QObject* dialog) {
  QObject::disconnect(button, &QPushButton::clicked, dialog, nullptr);
  return button;
}

// GAME-040: the dialog's action row starts with a stretch that pushes every button right. Moving
// it after `button` keeps that button and the ones before it on the left.
void move_leading_stretch_after(QPushButton* button) {
  auto* row = button->parentWidget() ? button->parentWidget()->layout() : nullptr;
  QBoxLayout* actions = nullptr;
  if (row)
    for (auto* box : row->findChildren<QBoxLayout*>())
      if (box->indexOf(button) >= 0) actions = box;
  if (!actions || !actions->itemAt(0) || !actions->itemAt(0)->spacerItem()) return;
  delete actions->takeAt(0);
  actions->insertStretch(actions->indexOf(button) + 1);
}
}  // namespace

GameCharacterExportWindow::GameCharacterExportWindow(core::EditorServices& editor, QWidget* parent,
                                                     std::function<void(core::Uuid)> locate)
    : ProductDialog(parent, QStringLiteral("Export Game Character"),
                    QStringLiteral("Saves the character and its atlas images for game engines. "
                                   "The document is not changed.")),
      editor_(editor), locate_(std::move(locate)) {
  setObjectName(QStringLiteral("GameCharacterExportWindow"));
  setModal(false);
  set_compact_editor();
  // The strip spans this resizable window instead of the fixed width of short dialogs.
  message_label()->setMinimumWidth(0);
  message_label()->setMaximumWidth(QWIDGETSIZE_MAX);
  message_label()->setWordWrap(true);
  // Containers stay transparent over the dialog's own surface in every theme.
  auto* body = new QWidget(this);
  body->setObjectName(QStringLiteral("gameCharacterExportBody"));
  body->setStyleSheet(QStringLiteral("QWidget#gameCharacterExportBody,QWidget#gameCharacterExportSpacer,"
                                     "QWidget#gameCharacterExportCounts,QWidget#gameCharacterExportDetail,"
                                     "QWidget#gameCharacterExportReportPage{background:transparent;}"));
  auto* layout = new QVBoxLayout(body);
  layout->setContentsMargins(0, 0, 0, 0);
  layout->setSpacing(12);
  auto* fields = new QGridLayout;
  fields->setHorizontalSpacing(8);
  fields->setVerticalSpacing(12);
  fields->setColumnMinimumWidth(0, 68);
  fields->addWidget(new QLabel(QStringLiteral("Character"), body), 0, 0);
  character_ = new QComboBox(body);
  character_->setObjectName(QStringLiteral("game_character.export.character"));
  character_->setAccessibleName(QStringLiteral("Character"));
  bind_attribute_help(character_, QStringLiteral("game_character.export.character"));
  fields->addWidget(character_, 0, 1);
  fields->addWidget(new QLabel(QStringLiteral("Folder"), body), 1, 0);
  folder_ = new QLineEdit(body);
  folder_->setObjectName(QStringLiteral("game_character.export.folder"));
  folder_->setAccessibleName(QStringLiteral("Folder"));
  bind_attribute_help(folder_, QStringLiteral("game_character.export.folder"));
  fields->addWidget(folder_, 1, 1);
  auto* browse = new QPushButton(QStringLiteral("Browse…"), body);
  browse->setObjectName(QStringLiteral("game_character.export.browse"));
  bind_attribute_help(browse, QStringLiteral("game_character.export.browse"));
  fields->addWidget(browse, 1, 2);
  fields->setColumnStretch(1, 1);
  layout->addLayout(fields);

  // The report page (counts, list, detail). GAME-041/042 put it under a tab strip that sits
  // here, between the Character/Folder fields and the status line.
  report_page_ = new QWidget(body);
  report_page_->setObjectName(QStringLiteral("gameCharacterExportReportPage"));
  auto* page = new QVBoxLayout(report_page_);
  page->setContentsMargins(0, 0, 0, 0);
  page->setSpacing(12);
  // GAME-041: the report and the Game Preview under the shared tab strip (AttributeTabs).
  tabs_ = new AttributeTabs(body);
  bind_attribute_help(tabs_->tabBar(), QStringLiteral("game_character.preview.tabs"));
  tabs_->addTab(report_page_, QStringLiteral("Report"));
  page->setContentsMargins(0, 12, 0, 0);
  preview_ = new GameCharacterPreviewPage(editor_, tabs_);
  preview_->fit_requested = [this] { start_fit(); };
  tabs_->addTab(preview_, QStringLiteral("Game Preview"));
  layout->addWidget(tabs_, 1);

  counts_ = new QWidget(report_page_);
  counts_->setObjectName(QStringLiteral("gameCharacterExportCounts"));
  auto* counts = new QHBoxLayout(counts_);
  counts->setContentsMargins(0, 0, 0, 0);
  counts->setSpacing(14);
  static constexpr std::array<const char*, 5> kStatusIds{"live", "converted", "baked", "refused", "not_in_output"};
  for (std::size_t i = 0; i < count_labels_.size(); ++i) {
    count_labels_[i] = new QLabel(counts_);
    count_labels_[i]->setObjectName(QStringLiteral("game_character.export.status.") + QLatin1String(kStatusIds[i]));
    bind_attribute_help(count_labels_[i], count_labels_[i]->objectName());
    counts->addWidget(count_labels_[i]);
  }
  counts->addStretch(1);
  // GAME-040: the status filter of the Lottie export report, with its wording.
  filter_ = new QComboBox(counts_);
  filter_->setObjectName(QStringLiteral("game_character.export.filter"));
  filter_->setAccessibleName(QStringLiteral("Status filter"));
  filter_->addItem(QStringLiteral("All statuses"), -1);
  for (const auto status : {application::GameCharacterStatus::live, application::GameCharacterStatus::converted,
                            application::GameCharacterStatus::baked, application::GameCharacterStatus::refused,
                            application::GameCharacterStatus::not_in_output})
    filter_->addItem(game_character_status_label(status), static_cast<int>(status));
  filter_->setMinimumWidth(150);
  bind_attribute_help(filter_, QStringLiteral("game_character.export.filter"));
  counts->addWidget(filter_);
  page->addWidget(counts_);

  report_ = new QTreeWidget(report_page_);
  report_->setObjectName(QStringLiteral("game_character.export.report"));
  report_->setAccessibleName(QStringLiteral("Export report"));
  report_->setHeaderLabels({QString(), QStringLiteral("Object"), QStringLiteral("What"), QStringLiteral("Status"),
                            QStringLiteral("Drift"), QStringLiteral("Reason")});
  // GAME-040: the Drift column's description on its header (a column has no widget of its own).
  report_->headerItem()->setToolTip(4, attribute_tooltip(QStringLiteral("game_character.export.drift")));
  report_->headerItem()->setTextAlignment(4, Qt::AlignRight | Qt::AlignVCenter);
  report_->setAlternatingRowColors(true);
  report_->setRootIsDecorated(false);
  report_->setItemsExpandable(false);
  report_->setUniformRowHeights(true);
  report_->setMinimumHeight(220);
  bind_attribute_help(report_, QStringLiteral("game_character.export.report"));
  page->addWidget(report_, 1);

  detail_row_ = new QWidget(report_page_);
  detail_row_->setObjectName(QStringLiteral("gameCharacterExportDetail"));
  auto* detail = new QHBoxLayout(detail_row_);
  detail->setContentsMargins(0, 0, 0, 0);
  detail->setSpacing(8);
  detail_ = new QLabel(detail_row_);
  detail_->setObjectName(QStringLiteral("dialogDetail"));
  detail_->setWordWrap(true);
  detail_->setTextFormat(Qt::RichText);
  bind_attribute_help(detail_, QStringLiteral("game_character.export.detail"));
  detail->addWidget(detail_, 1);
  locate_button_ = new QPushButton(QStringLiteral("Locate"), detail_row_);
  locate_button_->setObjectName(QStringLiteral("game_character.export.locate"));
  bind_attribute_help(locate_button_, QStringLiteral("game_character.export.locate"));
  detail->addWidget(locate_button_, 0, Qt::AlignTop);
  page->addWidget(detail_row_);

  status_ = new QLabel(body);
  status_->setObjectName(QStringLiteral("game_character.export.state"));
  status_->setWordWrap(true);
  bind_attribute_help(status_, QStringLiteral("game_character.export.state"));
  layout->addWidget(status_);
  progress_ = new QProgressBar(body);
  progress_->setObjectName(QStringLiteral("game_character.export.progress"));
  progress_->setRange(0, 0);
  progress_->setTextVisible(false);
  bind_attribute_help(progress_, QStringLiteral("game_character.export.progress"));
  layout->addWidget(progress_);
  result_ = new QLabel(body);
  result_->setObjectName(QStringLiteral("dialogDetail"));
  result_->setTextFormat(Qt::RichText);
  result_->setTextInteractionFlags(Qt::TextSelectableByMouse);
  bind_attribute_help(result_, QStringLiteral("game_character.export.result"));
  result_->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Maximum);
  layout->addWidget(result_);
  // GAME-013: one line for the fitted corrections, above the runtime check line.
  corrections_ = new QLabel(body);
  corrections_->setObjectName(QStringLiteral("dialogDetail"));
  corrections_->setWordWrap(true);
  corrections_->setTextInteractionFlags(Qt::TextSelectableByMouse);
  bind_attribute_help(corrections_, QStringLiteral("game_character.export.corrections"));
  corrections_->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Maximum);
  layout->addWidget(corrections_);
  // GAME-007: one status line under the written files: the runtime's pose of the exported file
  // compared with Vecto's evaluation at every Action frame.
  conformance_ = new QLabel(body);
  conformance_->setObjectName(QStringLiteral("dialogDetail"));
  conformance_->setWordWrap(true);
  conformance_->setTextInteractionFlags(Qt::TextSelectableByMouse);
  bind_attribute_help(conformance_, QStringLiteral("game_character.export.conformance"));
  conformance_->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Maximum);
  layout->addWidget(conformance_);
  result_spacer_ = new QWidget(body);
  result_spacer_->setObjectName(QStringLiteral("gameCharacterExportSpacer"));
  layout->addWidget(result_spacer_, 1);
  add_body(body);

  check_ = keep_open(add_button(QStringLiteral("Check Again"), 2), this);
  check_->setObjectName(QStringLiteral("game_character.export.check"));
  bind_attribute_help(check_, QStringLiteral("game_character.export.check"));
  // GAME-040: Save Report… sits with Check Again on the left of the action row.
  save_report_ = keep_open(add_button(QStringLiteral("Save Report…"), 4), this);
  save_report_->setObjectName(QStringLiteral("game_character.export.save_report"));
  bind_attribute_help(save_report_, QStringLiteral("game_character.export.save_report"));
  move_leading_stretch_after(save_report_);
  close_action_ = keep_open(add_button(QStringLiteral("Close"), 3), this);
  close_action_->setObjectName(QStringLiteral("game_character.export.close"));
  bind_attribute_help(close_action_, QStringLiteral("game_character.export.close"));
  export_ = keep_open(add_button(QStringLiteral("Export"), QDialog::Accepted, ButtonRole::primary), this);
  export_->setObjectName(QStringLiteral("game_character.export.export"));
  bind_attribute_help(export_, QStringLiteral("game_character.export.export"));
  set_default_button(export_);

  connect(check_, &QPushButton::clicked, this, [this] { check(); });
  connect(save_report_, &QPushButton::clicked, this, [this] { save_report(); });
  // The filter only rebuilds the list from the plan already checked; it never re-plans.
  connect(filter_, qOverload<int>(&QComboBox::activated), this, [this] { fill_report(); });
  fit_timer_ = new QTimer(this);
  fit_timer_->setInterval(100);
  connect(fit_timer_, &QTimer::timeout, this, [this] { show_fit_progress(); });
  connect(close_action_, &QPushButton::clicked, this, [this] {
    if (state_ == State::running) worker_.request_stop();
    else reject();
  });
  connect(export_, &QPushButton::clicked, this, [this] { start_export(); });
  connect(browse, &QPushButton::clicked, this, [this] {
    FileBrowserRequest request;
    request.mode = FileBrowserMode::folder;
    request.title = QStringLiteral("Export Game Character to Folder");
    request.current_path = folder_->text();
    const auto chosen = run_file_browser(this, request);
    if (!chosen.isEmpty()) folder_->setText(QDir::toNativeSeparators(chosen));
    update_actions();
  });
  connect(folder_, &QLineEdit::textChanged, this, [this] { update_actions(); });
  connect(character_, qOverload<int>(&QComboBox::activated), this, [this] {
    excluded_.clear();
    check();
  });
  connect(report_, &QTreeWidget::currentItemChanged, this, [this] { show_detail(); });
  connect(report_, &QTreeWidget::itemChanged, this, [this](QTreeWidgetItem* item, int column) {
    if (filling_ || column != 0) return;
    const auto id = item->data(0, Qt::UserRole).toString().toStdString();
    if (item->checkState(0) == Qt::Checked) excluded_.erase(id);
    else excluded_.insert(id);
    // The tree is still handling the click that changed the box: rebuilding its rows now deletes
    // the item under the view's feet (a crash on unticking a row). Check again once it returns.
    QTimer::singleShot(0, this, [this] { check(); });
  });
  connect(locate_button_, &QPushButton::clicked, this, [this] {
    const auto* item = report_->currentItem();
    if (!item || !locate_) return;
    locate_(core::Uuid{item->data(1, Qt::UserRole).toString().toStdString()});
  });
  resize(860, 640);
  reopen();
}

GameCharacterExportWindow::~GameCharacterExportWindow() {
  worker_.request_stop();
}

void GameCharacterExportWindow::reopen() {
  if (state_ == State::running) return;
  fill_characters();
  check();
}

void GameCharacterExportWindow::changeEvent(QEvent* event) {
  ProductDialog::changeEvent(event);
  if (event->type() == QEvent::StyleChange || event->type() == QEvent::PaletteChange) refresh_status_marks();
}

core::Uuid GameCharacterExportWindow::character() const {
  return core::Uuid{character_->currentData().toString().toStdString()};
}

void GameCharacterExportWindow::fill_characters() {
  const auto& document = editor_.session.document();
  const auto current = character_->currentData().toString();
  // GAME-045: the document's defined characters. The selected object's character (the nearest
  // defined root above it) first, else the one shown before.
  QString preferred = current;
  if (const auto& primary = editor_.session.selection().primary)
    if (const auto* definition = document.characters.containing(*primary))
      preferred = QString::fromStdString(definition->owner.text());
  const QSignalBlocker block(character_);
  character_->clear();
  for (const auto& group : document.groups())
    if (document.characters.find(group.id))
      character_->addItem(text_of(group.name), QString::fromStdString(group.id.text()));
  const auto index = character_->findData(preferred);
  character_->setCurrentIndex(index >= 0 ? index : 0);
}

void GameCharacterExportWindow::check() {
  if (state_ == State::running) return;
  const auto root = character();
  const auto& document = editor_.session.document();
  // GAME-040/013: Check Again keeps the last export's drift and fit while nothing it ran on changed.
  if (exported_ && exported_->revision == document.mutation_revision() && exported_->root == root &&
      exported_->excluded == excluded_)
    plan_ = exported_->plan;
  else
    plan_ = root.empty() ? application::GameCharacterPlan{}
                         : application::plan_game_character(document, root, excluded_);
  fill_report();
  set_state(State::checked);
  preview_->set_target(plan_, root, excluded_);  // GAME-041
}

void GameCharacterExportWindow::update_actions() {
  const bool running = state_ == State::running;
  const auto folder = folder_->text().trimmed();
  export_->setEnabled(!running && plan_.exportable() && !folder.isEmpty() && QDir::isAbsolutePath(folder));
  check_->setEnabled(!running);
  save_report_->setEnabled(!running && !plan_.rows.empty());
  character_->setEnabled(!running);
  folder_->setEnabled(!running);
  close_action_->setText(running ? QStringLiteral("Cancel") : QStringLiteral("Close"));
}

void GameCharacterExportWindow::set_state(State state) {
  state_ = state;
  const bool checked = state == State::checked;
  // GAME-041: the tabs hold the report; during the Game Preview's fit they stay, and the preview
  // shows the fit's state line itself.
  const bool preview_fit = state == State::running && fitting_;
  tabs_->setVisible(checked || preview_fit);
  detail_row_->setVisible(checked && report_->currentItem());
  progress_->setVisible(state == State::running);
  result_->setVisible(state == State::exported);
  corrections_->setVisible(state == State::exported && !corrections_->text().isEmpty());
  conformance_->setVisible(state == State::exported && !conformance_->text().isEmpty());
  result_spacer_->setVisible(state != State::checked && !preview_fit);
  status_->setVisible(state != State::exported && !preview_fit);
  if (state == State::running) {
    status_->setText(QStringLiteral("Rendering the atlas …"));
    progress_->setRange(0, 0);
    fit_timer_->start();
  } else {
    fit_timer_->stop();
  }
  update_actions();
}

void GameCharacterExportWindow::start_export() {
  const auto folder = std::filesystem::path(folder_->text().trimmed().toStdU16String());
  std::error_code error;
  if (!folder.is_absolute() || !std::filesystem::is_directory(folder, error)) {
    status_->setText(QStringLiteral("Choose an existing folder for the files."));
    return;
  }
  check();
  if (!plan_.exportable()) return;
  const auto destinations = application::game_character_destinations(plan_, folder);
  std::vector<std::filesystem::path> replace;
  for (const auto& file : destinations.files())
    if (std::filesystem::exists(file, error)) replace.push_back(file);
  if (!replace.empty()) {
    QStringList names;
    for (const auto& file : replace) names << path_text(file.filename());
    if (!confirm_action(this, QStringLiteral("Replace Files?"),
                        QStringLiteral("%1 already exists in this folder.").arg(names.join(QStringLiteral(" and "))),
                        QStringLiteral("Replace"), ButtonRole::destructive))
      return;
  }
  application::GameCharacterSnapshot snapshot;
  try {
    snapshot = application::capture_game_character(editor_, character());
  } catch (const std::exception& failure) {
    status_->setText(QString::fromUtf8(failure.what()));
    return;
  }
  snapshot.excluded = excluded_;
  snapshot.rasterizer = lottie_rasterizer();
  // GAME-013/040: the fit reports where it is from the worker; a timer shows it (show_fit_progress).
  fit_state_ = std::make_shared<FitState>();
  snapshot.fit_progress = [state = fit_state_](const application::GameCharacterFitProgress& progress) {
    const std::scoped_lock lock(state->mutex);
    state->progress = progress;
  };
  ExportedPlan key{editor_.session.document().mutation_revision(), character(), excluded_, {}};
  // GAME-041: the export keeps Vecto's pictures for the Game Preview; a kept fit or export of the
  // unchanged document is published without exporting again.
  auto scenes = application::collect_game_character_preview_scenes(snapshot);
  auto kept = kept_export(key);
  set_state(State::running);
  if (worker_.joinable()) worker_.join();
  worker_ = std::jthread([self = QPointer<GameCharacterExportWindow>(this), snapshot = std::move(snapshot),
                          destinations, replace, key = std::move(key), scenes = std::move(scenes),
                          kept = std::move(kept)](std::stop_token stop) mutable {
    std::optional<application::GameCharacterExport> result;
    std::vector<std::filesystem::path> written;  // GAME-044: every page of every Size, partners' files
    QString failure;
    try {
      result = kept ? *kept : application::export_game_character(std::move(snapshot), stop);  // GAME-041
      if (stop.stop_requested()) failure = QStringLiteral("Export cancelled.");
      else if (result->files) written = application::publish_game_character(*result->files, destinations, replace, stop);
      if (failure.isEmpty() && result->files) hand_over_export(self, *result, scenes, key, kept != nullptr, stop);  // GAME-041
    } catch (const std::exception& error) {
      failure = stop.stop_requested() ? QStringLiteral("Export cancelled.") : QString::fromUtf8(error.what());
    }
    QMetaObject::invokeMethod(qApp, [self, result = std::move(result), failure, destinations,
                                     key = std::move(key), written = std::move(written)]() mutable {
      if (self) self->finish_export(std::move(result), failure, destinations, std::move(key), std::move(written));
    }, Qt::QueuedConnection);
  });
}

namespace {

// GAME-044: the result box after an export (mock-up GAME-044 section 3): with a Shared Atlas the
// line naming the partners exported together, then every written file, the JSON then the binary first,
// each atlas page with its size (every page of every Size), then the partners' files.
QString written_files_text(const application::GameCharacterExport& result,
                           const application::GameCharacterDestinations& destinations,
                           std::vector<std::filesystem::path> written) {
  // publish_game_character writes the pages first, in page order: the main Size's first page,
  // its further pages, then every page of the other Sizes.
  std::vector<std::pair<std::uint32_t, std::uint32_t>> page_sizes{{result.atlas.width, result.atlas.height}};
  for (const auto& page : result.atlas.more_pages) page_sizes.emplace_back(page.width, page.height);
  for (std::size_t i = 1; i < result.atlas.sizes.size(); ++i)
    for (const auto& page : result.atlas.sizes[i].pages) page_sizes.emplace_back(page.width, page.height);
  std::map<std::filesystem::path, std::pair<std::uint32_t, std::uint32_t>> sized;
  for (std::size_t i = 0; i < written.size() && i < page_sizes.size(); ++i) sized[written[i]] = page_sizes[i];
  std::ranges::stable_partition(written, [&](const std::filesystem::path& file) { return file == destinations.binary; });
  std::ranges::stable_partition(written, [&](const std::filesystem::path& file) { return file == destinations.json; });
  QString text;
  const auto& partners = result.plan.partner_names;
  if (!partners.empty()) {
    QStringList names;
    for (const auto& name : partners) names << QString::fromStdString(name).toHtmlEscaped();
    const auto last = names.takeLast();
    const auto together = partners.size() == 1 ? QStringLiteral("both")
                                               : QStringLiteral("all %1").arg(partners.size() + 1);
    text = QStringLiteral("Shares the atlas \"%1\" with %2; %3 are exported together.<br>")
               .arg(QString::fromStdString(result.plan.settings.shared_atlas).toHtmlEscaped(),
                    names.isEmpty() ? last : names.join(QStringLiteral(", ")) + QStringLiteral(" and ") + last,
                    together);
  }
  text += QStringLiteral("<b>Exported.</b>");
  for (const auto& file : written) {
    text += QStringLiteral("<br>") + path_text(file.filename()).toHtmlEscaped();
    if (const auto size = sized.find(file); size != sized.end())
      text += QStringLiteral(" (%1 × %2)").arg(size->second.first).arg(size->second.second);
  }
  return text;
}

}  // namespace

void GameCharacterExportWindow::finish_export(std::optional<application::GameCharacterExport> result, QString failure,
                                              application::GameCharacterDestinations destinations, ExportedPlan key,
                                              std::vector<std::filesystem::path> written) {
  // A finished run's plan (drift, fit) becomes the report for the same document; a cancelled or
  // failed run changes nothing, so an earlier export's plan stays.
  if (result && failure.isEmpty()) {
    key.plan = result->plan;
    exported_ = std::move(key);
  }
  if (!failure.isEmpty() || !result || !result->files) {
    // Rows found while rendering (effects across cutouts, empty cutouts, atlas size) join the report.
    if (result) plan_ = std::move(result->plan);
    fill_report();
    set_state(State::checked);
    if (!failure.isEmpty()) status_->setText(failure);
    return;
  }
  plan_ = result->plan;  // Save Report after an export saves the export's rows with their drift
  // GAME-013: the fitted corrections, above the runtime check line; empty without corrections.
  corrections_->setText(QString::fromStdString(application::game_character_corrections_line(result->atlas)));
  result_->setText(written_files_text(*result, destinations, std::move(written)));  // GAME-044
  conformance_->setText(result->conformance
                            ? QString::fromStdString(application::game_character_conformance_line(*result->conformance))
                            : QString());
  set_state(State::exported);
}

}  // namespace vecto::ui::windows
