#include "particle_cache_strip.hpp"
#include "attribute_help.hpp"
#include "file_browser_dialog.hpp"
#include "particle_cache_jobs.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/session_commands.hpp"
#include <QtCore/QLocale>
#include <QtCore/QTimer>
#include <QtWidgets/QHBoxLayout>
#include <QtWidgets/QLabel>
#include <QtWidgets/QProgressBar>
#include <QtWidgets/QPushButton>
#include <QtWidgets/QVBoxLayout>
#include <algorithm>
#include <filesystem>
#include <vector>

namespace vecto::ui::windows {
namespace {
QPushButton* command(QWidget* parent, QHBoxLayout* layout, const QString& text, const char* name) {
  auto* button = new QPushButton(text, parent);
  button->setObjectName(QString::fromLatin1(name));
  bind_attribute_help(button, QString::fromLatin1(name));
  layout->addWidget(button);
  return button;
}
// The selected 3D Particle Systems, in selection order.
std::vector<core::Uuid> selected_systems(const core::EditorServices& editor) {
  std::vector<core::Uuid> result;
  if (!editor.session.document_open()) return result;
  const auto& document = editor.session.document();
  for (const auto& id : editor.session.selection().ordered)
    if (const auto* group = document.find_group(id);
        group && group->particles_3d && group->particles_3d->role == core::Particle3DRole::system)
      result.push_back(id);
  return result;
}
}  // namespace

ParticleCacheStrip::ParticleCacheStrip(core::EditorServices& editor, std::function<void()> changed,
                                       std::function<void(QString)> failed, QWidget* parent)
    : QWidget(parent), editor_(editor), changed_(std::move(changed)), failed_(std::move(failed)) {
  setObjectName(QStringLiteral("ParticleCacheStrip"));
  auto* layout = new QVBoxLayout(this);
  layout->setContentsMargins(0, 2, 0, 2);
  layout->setSpacing(4);
  status_ = new QLabel(this);
  status_->setObjectName(QStringLiteral("ParticleCacheStatus"));
  status_->setAccessibleName(QStringLiteral("3D particle cache status"));
  status_->setWordWrap(true);
  bind_attribute_help(status_, QStringLiteral("ParticleCacheStatus"));
  layout->addWidget(status_);
  progress_ = new QProgressBar(this);
  progress_->setObjectName(QStringLiteral("ParticleCacheProgress"));
  progress_->setAccessibleName(QStringLiteral("3D particle cache progress"));
  progress_->setTextVisible(true);
  bind_attribute_help(progress_, QStringLiteral("ParticleCacheProgress"));
  layout->addWidget(progress_);
  auto* first = new QHBoxLayout;
  first->setSpacing(4);
  bake_ = command(this, first, QStringLiteral("Bake Cache"), "ParticleCacheBake");
  clear_ = command(this, first, QStringLiteral("Clear Cache"), "ParticleCacheClear");
  layout->addLayout(first);
  auto* second = new QHBoxLayout;
  second->setSpacing(4);
  export_ = command(this, second, QStringLiteral("Export Alembic…"), "ParticleCacheExport");
  cancel_ = command(this, second, QStringLiteral("Cancel"), "ParticleCacheCancel");
  layout->addLayout(second);
  const auto report = [this](const QString& message) {
    if (!message.isEmpty()) failed_(message);
    refresh();
    changed_();
  };
  connect(bake_, &QPushButton::clicked, this, [this, report] {
    for (const auto& system : selected_systems(editor_)) report(ParticleCacheJobs::instance().bake(editor_, system));
  });
  connect(clear_, &QPushButton::clicked, this, [this, report] {
    for (const auto& system : selected_systems(editor_)) report(ParticleCacheJobs::instance().clear(editor_, system));
  });
  connect(export_, &QPushButton::clicked, this, [this, report] {
    const auto systems = selected_systems(editor_);
    if (systems.empty()) return;
    // One file per System: the first chosen name, then the next Systems' names beside it.
    const auto& document = editor_.session.document();
    const auto* group = document.find_group(systems.front());
    const auto file = run_file_browser(this, {.mode = FileBrowserMode::save, .title = QStringLiteral("Export Alembic points"),
        .filters = QStringLiteral("Alembic (*.abc)"),
        .suggested_name = QString::fromStdString(group ? group->name : std::string("Particles")) + QStringLiteral(".abc")});
    if (file.isEmpty()) return;
    const std::filesystem::path chosen(file.toStdU16String());
    for (std::size_t i = 0; i < systems.size(); ++i) {
      auto path = chosen;
      if (i) {
        const auto* other = document.find_group(systems[i]);
        path.replace_filename(std::filesystem::path(QString::fromStdString(other ? other->name : "Particles").toStdU16String())
                                  .concat(u".abc"));
      }
      report(ParticleCacheJobs::instance().export_alembic(editor_, systems[i], path));
    }
  });
  connect(cancel_, &QPushButton::clicked, this, [this] {
    for (const auto& system : selected_systems(editor_)) ParticleCacheJobs::instance().cancel(system);
    refresh();
  });
  // Bakes progress and finish without document edits.
  poll_ = new QTimer(this);
  poll_->setInterval(250);
  connect(poll_, &QTimer::timeout, this, [this] {
    const auto generation = ParticleCacheJobs::instance().generation();
    const auto revision = editor_.session.document_open() ? editor_.session.document().mutation_revision() : 0;
    if (generation != shown_generation_ || revision != shown_revision_) refresh();
  });
  poll_->start();
  refresh();
}

void ParticleCacheStrip::refresh() {
  shown_generation_ = ParticleCacheJobs::instance().generation();
  shown_revision_ = editor_.session.document_open() ? editor_.session.document().mutation_revision() : 0;
  const auto systems = selected_systems(editor_);
  setEnabled(!systems.empty());
  if (systems.empty()) {
    status_->clear();
    progress_->hide();
    return;
  }
  const auto summary = ParticleCacheJobs::instance().summary(editor_, systems.front());
  const QLocale locale;
  QString text;
  if (summary.running) {
    text = summary.exporting ? QStringLiteral("Exporting Alembic…") : QStringLiteral("Baking…");
  } else if (summary.baked) {
    text = QStringLiteral("Baked frames %1–%2 · up to %3 particles · %4")
               .arg(summary.first)
               .arg(summary.last)
               .arg(locale.toString(qulonglong(summary.slot_count)))
               .arg(locale.formattedDataSize(qint64(summary.bytes)));
  } else {
    text = QStringLiteral("Not baked: the system simulates live.");
  }
  if (!summary.message.isEmpty()) text += QStringLiteral("\n") + summary.message;
  if (systems.size() > 1) text += QStringLiteral("\n(%1 Systems selected; showing the first)").arg(systems.size());
  status_->setText(text);
  progress_->setVisible(summary.running);
  progress_->setRange(0, int(std::max<std::size_t>(summary.total, 1)));
  progress_->setValue(int(summary.done));
  progress_->setFormat(QStringLiteral("%v / %m frames"));
  bake_->setEnabled(!summary.running);
  clear_->setEnabled(summary.baked && !summary.running);
  export_->setEnabled(!summary.running && particle_points_export_available());
  cancel_->setVisible(summary.running);
}
}  // namespace vecto::ui::windows
