#include "alembic_controls.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/reference_commands.hpp"
#include "vecto/core/camera_commands.hpp"
#include "file_browser_dialog.hpp"
#include "reference_path_field.hpp"
#include "attribute_group_header.hpp"
#include "vecto/alembic/reader.hpp"
#include <QtCore/QFileInfo>
#include <QtCore/QTimer>
#include <QtWidgets/QLabel>
#include <QtWidgets/QPushButton>
#include <QtWidgets/QVBoxLayout>

namespace vecto::ui::windows {
namespace {
std::filesystem::path file_path(const std::string& utf8) {
  return std::filesystem::path(std::u8string(utf8.begin(), utf8.end()));
}
std::string locator(const QString& path) { return QFileInfo(path).absoluteFilePath().toUtf8().toStdString(); }
std::string request_key(const core::AlembicReferenceIntent& intent) { return intent.locator + '\n' + intent.fingerprint; }
} // namespace
AlembicControls::AlembicControls(core::EditorServices& editor, std::function<void(bool)> changed,
    std::function<void(QString)> error, QWidget* parent)
    : QScrollArea(parent), editor_(editor), changed_(std::move(changed)), error_(std::move(error)) {
  setObjectName(QStringLiteral("AlembicControls"));
  setFrameShape(QFrame::NoFrame); setWidgetResizable(true);
  auto* content = new QWidget;
  auto* layout = new QVBoxLayout(content); layout->setContentsMargins(8, 8, 8, 8);
  layout->addWidget(new AttributeGroupTitle(QStringLiteral("Source"), content));
  path_ = new ReferencePathField; layout->addWidget(path_);
  path_->browse = [this] { update_source(true); };
  path_->commit = [this](const QString& input) {
    const auto references = selected_references();
    if (references.size() > 1 && batch_relink && !busy_) {
      QString message; bool relative{};
      const auto path = ReferencePathField::resolve(input, editor_.references.document_path(), message, relative);
      if (path.empty()) { path_->error(message); return; }
      std::vector<core::ReferencePathEdit> edits;
      for (const auto& id : references) edits.push_back({{id, core::ReferenceKind::alembic, {}}, path, relative});
      batch_relink(std::move(edits), "Relink Alembic references"); return;
    }
    const auto reference = selected_reference(); if (!reference || busy_) return;
    QString message; bool relative{};
    const auto resolved = ReferencePathField::resolve(input, editor_.references.document_path(), message, relative);
    if (resolved.empty()) { path_->error(message); return; }
    Request request; request.reference = *reference; request.intent = *editor_.session.document().find_group(*reference)->alembic;
    request.intent.locator = resolved; request.intent.relative_path = relative;
    start(std::move(request));
  };
  status_ = new QLabel; details_ = new QLabel;
  for (auto* label : {status_, details_}) {
    label->setTextFormat(Qt::PlainText); label->setWordWrap(true); layout->addWidget(label);
  }
  activate_ = new QPushButton(QStringLiteral("Make Active Output Camera"));
  reload_ = new QPushButton(QStringLiteral("Reload"));
  relink_ = new QPushButton(QStringLiteral("Relink…"));
  cancel_ = new QPushButton(QStringLiteral("Cancel Import"));
  // Source commands share one left-packed row; the camera command has its own group.
  auto* commands = new QHBoxLayout; commands->setContentsMargins(0, 0, 0, 0);
  for (auto* button : {reload_, relink_, cancel_}) commands->addWidget(button);
  commands->addStretch(1); layout->addLayout(commands);
  camera_title_ = new AttributeGroupTitle(QStringLiteral("Camera"), content); layout->addWidget(camera_title_);
  layout->addWidget(activate_, 0, Qt::AlignLeft);
  layout->addStretch(); setWidget(content);
  connect(reload_, &QPushButton::clicked, this, [this] { update_source(false); });
  connect(relink_, &QPushButton::clicked, this, [this] { update_source(true); });
  connect(cancel_, &QPushButton::clicked, this, [this] { worker_.request_stop(); });
  connect(activate_, &QPushButton::clicked, this, [this] {
    const auto result = editor_.cameras.make_output_camera(editor_.session.inspected_selection().primary);
    if (!result.ok) error_(QString::fromStdString(result.message)); else changed_(true);
  });
  connect(&watcher_, &QFileSystemWatcher::fileChanged, this, &AlembicControls::source_changed);
  connect(&watcher_, &QFileSystemWatcher::directoryChanged, this, [this](const QString& directory) {
    for (const auto& group : editor_.session.document().groups()) if (group.alembic) {
      const auto path = QString::fromStdString(group.alembic->locator);
      if (QFileInfo(path).absolutePath() == directory && !watcher_.files().contains(path)) source_changed(path);
    }
  });
  auto* timer = new QTimer(this); timer->setInterval(50);
  connect(timer, &QTimer::timeout, this, [this] { poll(); }); timer->start();
  refresh();
}
AlembicControls::~AlembicControls() { worker_.request_stop(); }
std::vector<core::Uuid> AlembicControls::selected_references() const {
  std::vector<core::Uuid> result;
  for (const auto& id : editor_.session.inspected_selection().ordered) if (const auto* group = editor_.session.document().find_group(id)) {
    const auto root = group->alembic ? std::optional{id} : group->alembic_proxy ? std::optional{group->alembic_proxy->reference} : std::nullopt;
    if (root && std::ranges::find(result, *root) == result.end()) result.push_back(*root);
  }
  return result;
}
std::optional<core::Uuid> AlembicControls::selected_reference() const {
  if (editor_.session.inspected_selection().ordered.size() != 1 || !editor_.session.inspected_selection().primary) return {};
  const auto* group = editor_.session.document().find_group(*editor_.session.inspected_selection().primary);
  if (!group) return {};
  if (group->alembic) return group->id;
  return group->alembic_proxy ? std::optional{group->alembic_proxy->reference} : std::nullopt;
}
void AlembicControls::refresh() {
  const auto references = selected_references();
  if (references.size() > 1) {
    QString stored, resolved, binding; bool mixed{}, editable{true};
    for (const auto& id : references) {
      const auto* group = editor_.session.document().find_group(id); const auto& source = *group->alembic;
      const auto path = QString::fromStdString(core::stored_reference_path(source.locator, source.relative_path, editor_.references.document_path()));
      if (binding.isEmpty()) { stored = path; resolved = QString::fromStdString(source.locator); } else mixed |= stored != path;
      binding += QString::fromStdString(id.text()); editable &= !editor_.session.document().effective_lock(id, core::LockScope::full_branch);
    }
    path_->value(stored, resolved, mixed, binding); path_->setEnabled(editable); path_->pending(busy_);
    reload_->setEnabled(editable && !busy_); relink_->setEnabled(editable && !busy_); cancel_->setVisible(busy_); activate_->hide(); camera_title_->hide();
    status_->setText(QString("%1 Alembic references").arg(references.size())); details_->setText("Path edits and relinks apply to all selected references in one undo step."); return;
  }
  const auto reference = selected_reference();
  const auto* group = reference ? editor_.session.document().find_group(*reference) : nullptr;
  const auto* selected = editor_.session.inspected_selection().primary ? editor_.session.displayed_document().find_group(*editor_.session.inspected_selection().primary) : nullptr;
  activate_->setVisible(selected && selected->alembic_proxy && selected->camera);
  camera_title_->setVisible(!activate_->isHidden());
  const bool editable = group && !editor_.session.document().effective_lock(group->id, core::LockScope::full_branch);
  reload_->setEnabled(editable && !busy_); relink_->setEnabled(editable && !busy_); cancel_->setVisible(busy_);
  path_->setEnabled(editable); path_->pending(busy_);
  if (!group || !group->alembic) { path_->value({}, {}, false, {}); status_->clear(); details_->clear(); return; }
  path_->value(QString::fromStdString(core::stored_reference_path(group->alembic->locator, group->alembic->relative_path, editor_.references.document_path())),
      QString::fromStdString(group->alembic->locator), false, QString::fromStdString(group->id.text()));
  QString status = group->alembic->source ? QStringLiteral("Linked Alembic · Y up · Centimeters · Native rate")
                                         : QStringLiteral("Saved poses · source not loaded");
  if (busy_) status = QStringLiteral("Reading Alembic…");
  if (const auto message = messages_.find(group->id.text()); message != messages_.end()) status = QString::fromStdString(message->second);
  status_->setText(status);
  if (selected && selected->alembic_proxy) {
    auto text = QString::fromStdString(selected->alembic_proxy->path) +
        (selected->camera ? QStringLiteral("\nLocked external camera") : QStringLiteral("\nLocked external transform"));
    if (selected->camera) text += QStringLiteral("\nFocal length: %1 mm").arg(selected->camera->focal_length);
    if (const auto diagnostic = editor_.session.displayed_document().alembic_diagnostic(selected->id); !diagnostic.empty())
      text += '\n' + QString::fromUtf8(diagnostic.data(), static_cast<qsizetype>(diagnostic.size()));
    details_->setText(text);
  } else details_->setText(QStringLiteral("Select an imported camera to assign it to this artboard’s output."));
}
void AlembicControls::place(core::CreationMode mode) {
  if (busy_) { error_(QStringLiteral("An Alembic source is already being read")); return; }
  const auto path = run_file_browser(this, {FileBrowserMode::open, QStringLiteral("Import Alembic cameras"), QStringLiteral("Alembic (*.abc)")});
  if (path.isEmpty()) return;
  Request request; request.intent.locator = locator(path); request.mode = mode;
  start(std::move(request));
}
void AlembicControls::update_source(bool relink) {
  const auto references = selected_references();
  if (references.size() > 1 && batch_relink && !busy_) {
    const auto path = relink ? run_file_browser(this, {FileBrowserMode::open, "Relink Alembic references", "Alembic (*.abc)"}) : QString{};
    if (relink && path.isEmpty()) return;
    std::vector<core::ReferencePathEdit> edits;
    for (const auto& id : references) {
      const auto& source = *editor_.session.document().find_group(id)->alembic;
      edits.push_back({{id, core::ReferenceKind::alembic, {}}, relink ? locator(path) : source.locator, source.relative_path});
    }
    batch_relink(std::move(edits), relink ? "Relink Alembic references" : "Reload Alembic references"); return;
  }
  const auto reference = selected_reference();
  if (!reference || busy_) return;
  const auto* group = editor_.session.document().find_group(*reference);
  Request request; request.reference = *reference; request.intent = *group->alembic;
  if (relink) {
    const auto path = run_file_browser(this, {FileBrowserMode::open, QStringLiteral("Relink Alembic cameras"),
        QStringLiteral("Alembic (*.abc)"), QString::fromStdString(request.intent.locator)});
    if (path.isEmpty()) return;
    request.intent.locator = locator(path);
  }
  start(std::move(request));
}
void AlembicControls::start(Request request) {
  request.document = editor_.session.document().id(); request.revision = editor_.session.document().mutation_revision();
  request.selection = editor_.session.inspected_selection().ordered;
  request.intent.source.reset();
  busy_ = true;
  if (!request.reference.empty()) messages_.erase(request.reference.text());
  worker_ = std::jthread([this, request = std::move(request)](std::stop_token stop) mutable {
    Result result; result.request = std::move(request);
    try {
      const auto path = file_path(result.request.intent.locator);
      if (result.request.restore && alembic::fingerprint(path) != result.request.intent.fingerprint)
        throw std::runtime_error("Source changed since save: Reload to accept it; saved poses are retained");
      result.source = alembic::read_cameras(path, stop);
      if (stop.stop_requested()) throw std::runtime_error("Alembic import cancelled");
    } catch (const std::exception& error) { result.source.reset(); result.error = error.what(); }
    std::lock_guard lock(mutex_); result_ = std::move(result);
  });
  refresh();
}
void AlembicControls::poll() {
  std::optional<Result> result;
  { std::lock_guard lock(mutex_); result.swap(result_); }
  if (result) {
    worker_.join(); busy_ = false;
    const auto& request = result->request;
    const auto* reference = editor_.session.document().find_group(request.reference);
    const bool stale = request.document != editor_.session.document().id() ||
        request.revision != editor_.session.document().mutation_revision() ||
        (request.reference.empty() && request.selection != editor_.session.inspected_selection().ordered) ||
        (!request.reference.empty() && (!reference || !reference->alembic));
    if (!stale) {
      auto applied = core::ActionResult{false, result->error};
      if (result->source) {
        auto& cached = sources_[result->source->fingerprint];
        if (auto shared = cached.lock()) result->source = std::move(shared); else cached = result->source;
        auto intent = request.intent; intent.source = result->source; intent.fingerprint = result->source->fingerprint;
        applied = request.restore ? editor_.cameras.restore_alembic_source(request.reference, result->source)
            : request.reference.empty() ? editor_.cameras.place_alembic(std::move(intent), request.mode)
                                        : editor_.cameras.replace_alembic(request.reference, std::move(intent));
      }
      if (!applied.ok) {
        messages_[request.reference.text()] = applied.message;
        path_->error(QString::fromStdString(applied.message));
        error_(QString::fromStdString(applied.message));
      } else { messages_.erase(request.reference.text()); watch_revision_ = ~std::uint64_t{0}; changed_(false); }
    } else if (!request.restore) error_(QStringLiteral("Alembic result discarded because the document changed; retry import/reload"));
    else attempted_.erase(request.reference.text());
    std::erase_if(sources_, [](const auto& item) { return item.second.expired(); });
    refresh();
  }
  if (!busy_) reload_sources();
  watch_sources();
}
void AlembicControls::reload_sources() {
  if (busy_) return;
  if (document_id_ != editor_.session.document().id()) {
    document_id_ = editor_.session.document().id(); attempted_.clear(); messages_.clear(); watch_revision_ = ~std::uint64_t{0};
  }
  for (const auto& group : editor_.session.document().groups()) {
    if (!group.alembic || group.alembic->source) continue;
    const auto key = request_key(*group.alembic);
    if (attempted_[group.id.text()] == key) continue;
    attempted_[group.id.text()] = key;
    Request request; request.reference = group.id; request.intent = *group.alembic; request.restore = true;
    start(std::move(request)); return;
  }
}
void AlembicControls::watch_sources() {
  if (watch_revision_ == editor_.session.document().mutation_revision()) return;
  watch_revision_ = editor_.session.document().mutation_revision();
  if (!watcher_.files().isEmpty()) watcher_.removePaths(watcher_.files());
  if (!watcher_.directories().isEmpty()) watcher_.removePaths(watcher_.directories());
  for (const auto& group : editor_.session.document().groups()) if (group.alembic) {
    const auto path = QString::fromStdString(group.alembic->locator);
    const auto directory = QFileInfo(path).absolutePath();
    if (!watcher_.directories().contains(directory)) watcher_.addPath(directory);
    if (!watcher_.files().contains(path) && !watcher_.addPath(path))
      messages_[group.id.text()] = "Source unavailable; the accepted camera poses are retained. Reload or Relink";
  }
}
void AlembicControls::source_changed(const QString& path) {
  for (const auto& group : editor_.session.document().groups())
    if (group.alembic && QString::fromStdString(group.alembic->locator) == path)
      messages_[group.id.text()] = "Source file changed or is unavailable; using the accepted revision until Reload or Relink";
  if (!watcher_.files().contains(path) && QFileInfo::exists(path)) watcher_.addPath(path);
  refresh();
}
} // namespace vecto::ui::windows
