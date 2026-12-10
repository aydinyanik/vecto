#include "assets_panel.hpp"
#include "window_header.hpp"
#include "asset_pack_service.hpp"
#include "file_browser_dialog.hpp"
#include "ui_theme.hpp"

#include <QtCore/QPointer>
#include <QtCore/QSettings>
#include <QtCore/QSignalBlocker>
#include <QtWidgets/QComboBox>
#include <QtWidgets/QDialog>
#include <QtWidgets/QHeaderView>
#include <QtWidgets/QLabel>
#include <QtWidgets/QLineEdit>
#include <QtWidgets/QPlainTextEdit>
#include <QtWidgets/QProgressBar>
#include <QtWidgets/QPushButton>
#include <QtWidgets/QTreeWidget>
#include <QtWidgets/QVBoxLayout>
#include <algorithm>

namespace vecto::ui::windows {
namespace {
QString text(const std::string& value) { return QString::fromStdString(value); }
QString path_text(const std::filesystem::path& value) { return QString::fromStdU16String(value.u16string()); }
QString mib(std::uint64_t bytes) { return QString::number(static_cast<double>(bytes) / (1024 * 1024), 'f', 1) + " MiB"; }
}  // namespace

struct AssetsPanel::PackControls {
  QPointer<QDialog> window;
  QLineEdit *search{}, *storage{};
  QComboBox* filter{};
  QTreeWidget* catalog{};
  QPlainTextEdit* details{};
  QLabel* status{};
  QProgressBar* progress{};
  QPushButton *refresh{}, *install{}, *install_all{}, *remove{}, *cancel{}, *browse{};
};

void AssetsPanel::manage_packs() {
  if (pack_controls_ && pack_controls_->window) {
    pack_controls_->window->show(); pack_controls_->window->raise(); pack_controls_->window->activateWindow(); return;
  }
  pack_controls_ = std::make_shared<PackControls>();
  auto& ui = *pack_controls_;
  auto* dialog = new QDialog(this);
  ui.window = dialog;
  dialog->setAttribute(Qt::WA_DeleteOnClose);
  dialog->setObjectName("AssetPackManager");
  dialog->setWindowTitle("Manage Libraries");
  dialog->setStyleSheet(product_theme());
  dialog->resize(680, 620);
  auto* layout = new QVBoxLayout(dialog);
  auto* filters = new QHBoxLayout;
  ui.search = new QLineEdit(dialog);
  ui.search->setPlaceholderText("Search icon libraries…");
  ui.search->setAccessibleName("Search icon libraries");
  ui.filter = new QComboBox(dialog);
  ui.filter->addItems({"All libraries", "Available", "Installed"});
  ui.filter->setAccessibleName("Library installation filter");
  filters->addWidget(ui.search, 1); filters->addWidget(ui.filter);
  ui.refresh = new QPushButton("Check for Updates", dialog);
  ui.refresh->setAutoDefault(false);
  ui.refresh->setObjectName("AssetPackRefresh");
  filters->addWidget(ui.refresh);
  layout->addLayout(filters);
  ui.catalog = new QTreeWidget(dialog);
  ui.catalog->setObjectName("AssetPackCatalog");
  ui.catalog->setAccessibleName("Downloadable icon libraries");
  ui.catalog->setHeaderLabels({"Library", "Release", "Icons", "Download", "Status"});
  ui.catalog->setRootIsDecorated(false);
  ui.catalog->setMinimumHeight(110);
  ui.catalog->header()->setSectionResizeMode(QHeaderView::ResizeToContents);
  ui.catalog->header()->setSectionResizeMode(0, QHeaderView::Stretch);
  for (const auto& release : icon_pack_catalog_entries()) {
    auto* item = new QTreeWidgetItem(ui.catalog, {text(release.name)});
    item->setData(0, Qt::UserRole, text(release.id));
  }
  ui.catalog->setCurrentItem(ui.catalog->topLevelItem(0));
  layout->addWidget(ui.catalog, 1);
  ui.details = new QPlainTextEdit(dialog);
  ui.details->setObjectName("AssetPackDetails");
  ui.details->setReadOnly(true);
  ui.details->setAccessibleName("Pack provenance and license");
  layout->addWidget(ui.details, 2);
  auto* storage = new QHBoxLayout;
  storage->addWidget(new QLabel("Pack storage", dialog));
  ui.storage = new QLineEdit(dialog);
  ui.storage->setReadOnly(true);
  ui.storage->setAccessibleName("Icon pack storage folder");
  ui.storage->setText(QSettings().value("assets/pack-storage", path_text(library_.directory() / ".downloads")).toString());
  storage->addWidget(ui.storage, 1);
  ui.browse = new QPushButton("Choose…", dialog);
  ui.browse->setAutoDefault(false);
  storage->addWidget(ui.browse);
  layout->addLayout(storage);
  ui.status = new QLabel(dialog);
  ui.status->setObjectName("AssetPackStatus");
  ui.status->setWordWrap(true);
  ui.status->setTextInteractionFlags(Qt::TextSelectableByMouse);
  layout->addWidget(ui.status);
  ui.progress = new QProgressBar(dialog);
  ui.progress->setAccessibleName("Icon pack operation progress");
  layout->addWidget(ui.progress);
  auto* actions = new QHBoxLayout;
  const auto button = [&](const char* label, const char* name) {
    auto* result = new QPushButton(label, dialog);
    result->setAutoDefault(false);
    result->setObjectName(name); actions->addWidget(result); return result;
  };
  ui.install = button("Install", "AssetPackInstall");
  ui.install_all = button("Install All", "AssetPackInstallAll");
  ui.install_all->setToolTip("Install every available pack in the current catalog");
  ui.remove = button("Remove", "AssetPackRemove");
  actions->addStretch();
  ui.cancel = button("Cancel Download", "AssetPackCancel");
  auto* close = button("Close", "AssetPackClose");
  layout->addLayout(actions);
  connect(ui.search, &QLineEdit::textChanged, dialog, [this] { update_pack_dialog(); });
  connect(ui.filter, &QComboBox::currentIndexChanged, dialog, [this] { update_pack_dialog(); });
  connect(ui.catalog, &QTreeWidget::currentItemChanged, dialog, [this] { update_pack_dialog(); });
  connect(ui.refresh, &QPushButton::clicked, dialog, [this] { run_pack_operation(PackOperation::refresh); });
  connect(ui.install, &QPushButton::clicked, dialog, [this] { run_pack_operation(PackOperation::install); });
  connect(ui.install_all, &QPushButton::clicked, dialog, [this] { run_pack_operation(PackOperation::install_all); });
  connect(ui.remove, &QPushButton::clicked, dialog, [this] { run_pack_operation(PackOperation::remove); });
  connect(ui.cancel, &QPushButton::clicked, dialog, [this] { stop_.request_stop(); });
  connect(close, &QPushButton::clicked, dialog, &QDialog::close);
  connect(ui.browse, &QPushButton::clicked, dialog, [this, dialog] {
    const auto path = run_file_browser(dialog, {.mode = FileBrowserMode::folder, .title = "Icon Pack Storage",
        .current_path = pack_controls_->storage->text()});
    if (!path.isEmpty()) {
      pack_controls_->storage->setText(path);
      QSettings().setValue("assets/pack-storage", path);
    }
  });
  update_pack_dialog();
  install_title_bar(*dialog, {}, true);
  dialog->show();
  ui.search->setFocus();
}

void AssetsPanel::update_pack_dialog() {
  if (!pack_controls_ || !pack_controls_->window) return;
  auto& ui = *pack_controls_;
  const auto seeds = icon_pack_catalog_entries();
  const QSignalBlocker blocker(ui.catalog);
  QTreeWidgetItem* first_visible{};
  bool any_installable{};
  for (int row = 0; row < ui.catalog->topLevelItemCount(); ++row) {
    auto* item = ui.catalog->topLevelItem(row);
    const auto id = item->data(0, Qt::UserRole).toString().toStdString();
    const auto existing = std::ranges::find_if(packs_, [&](const auto& pack) { return pack.release.id == id; });
    const auto cached = std::ranges::find(pack_catalog_, id, &application::AssetPackRelease::id);
    const bool present = existing != packs_.end(), known = cached != pack_catalog_.end();
    const auto release = known ? *cached : present ? existing->release : seeds[static_cast<std::size_t>(row)];
    const bool hidden = !(text(release.name) + " " + text(release.license_id)).contains(ui.search->text(), Qt::CaseInsensitive) ||
        (ui.filter->currentIndex() == 1 && present) || (ui.filter->currentIndex() == 2 && !present);
    item->setHidden(hidden);
    if (!hidden && !first_visible) first_visible = item;
    item->setText(1, text(release.version));
    item->setText(2, release.asset_count ? QString::number(release.asset_count) : "On install");
    item->setText(3, release.download_bytes ? mib(release.download_bytes) : "On download");
    const bool update = present && known && (existing->release.revision != release.revision || existing->release.source_integrity != release.source_integrity);
    item->setText(4, present ? update ? "Update available" : "Installed" : "Available");
    any_installable |= !present || update;
  }
  if (!ui.catalog->currentItem() || ui.catalog->currentItem()->isHidden()) ui.catalog->setCurrentItem(first_visible);
  const auto id = ui.catalog->currentItem() ? ui.catalog->currentItem()->data(0, Qt::UserRole).toString().toStdString() : std::string{};
  const auto installed = std::ranges::find_if(packs_, [&](const auto& pack) { return pack.release.id == id; });
  const auto candidate = std::ranges::find(pack_catalog_, id, &application::AssetPackRelease::id);
  const bool present = installed != packs_.end();
  const bool known = candidate != pack_catalog_.end();
  const auto seed = std::ranges::find(seeds, id, &application::AssetPackRelease::id);
  const auto release = known ? *candidate : present ? installed->release : seed != seeds.end() ? *seed : application::AssetPackRelease{};
  const bool idle = !work_.valid();
  const bool installable = !id.empty() && (!present || (known && (installed->release.revision != release.revision || installed->release.source_integrity != release.source_integrity)));
  ui.refresh->setEnabled(idle);
  ui.install->setText(present ? "Update" : "Install");
  ui.install->setEnabled(idle && installable);
  ui.install_all->setEnabled(idle && any_installable);
  ui.remove->setEnabled(idle && present);
  ui.browse->setEnabled(idle);
  ui.cancel->setEnabled(pack_active_ && !idle);
  ui.progress->setVisible(pack_active_ && !idle);
  QString details = text(release.name) + "\nWebsite: " + text(release.website) + "\nRepository: " + text(release.repository) +
      "\nLicense: " + text(release.license_id);
  if (!release.version.empty()) details += "\nAvailable release: " + text(release.version) + "\nPinned revision / digest: " + text(release.revision) +
      "\nArtwork source: " + text(release.source_url) + "\nAdditional disk space (estimate): " + mib(release.required_storage_bytes());
  if (!release.source_integrity.empty()) details += "\nArchive integrity: " + text(release.source_integrity);
  if (!release.asset_count) details += "\nExact icon count and download size are recorded after package validation.";
  if (present) {
    details += "\n\nInstalled: " + text(installed->release.version) + "\nInstalled revision / digest: " + text(installed->release.revision) +
        "\nRetrieved (UTC): " + text(installed->retrieved_at) + "\nSource SHA-256: " + text(installed->source_sha256) +
        "\nStorage: " + path_text(installed->directory);
    if (!installed->removed_assets.empty()) {
      details += "\nRemoved in this update (metadata was not reassigned):";
      for (const auto& key : installed->removed_assets) details += "\n  " + text(key);
    }
    details += "\n\n" + text(installed->license_text);
  }
  if (ui.details->toPlainText() != details) ui.details->setPlainText(details);
  QString status = pack_message_.isEmpty() ? "Check for Updates to resolve the latest upstream release. Installed icons work offline." : pack_message_;
  if (pack_active_ && pack_progress_) {
    const std::lock_guard lock(pack_progress_->mutex);
    status = pack_progress_->phase;
    if (pack_progress_->total && *pack_progress_->total) {
      ui.progress->setRange(0, 100);
      ui.progress->setValue(static_cast<int>(100 * pack_progress_->completed / *pack_progress_->total));
    } else ui.progress->setRange(0, 0);
  }
  if (ui.status->text() != status) { ui.status->setText(status); if (pack_active_) report_status(status); }
}

void AssetsPanel::run_pack_operation(PackOperation operation) {
  if (work_.valid() || !pack_controls_ || !pack_controls_->window) return;
  const auto* selected = pack_controls_->catalog->currentItem();
  if (!selected && (operation == PackOperation::install || operation == PackOperation::remove)) return;
  const auto id = selected ? selected->data(0, Qt::UserRole).toString().toStdString() : std::string{};
  auto queue = icon_pack_catalog_entries();
  if (operation == PackOperation::install || operation == PackOperation::remove)
    std::erase_if(queue, [&](const auto& release) { return release.id != id; });
  const std::filesystem::path storage(pack_controls_->storage->text().toStdU16String());
  pack_progress_ = std::make_shared<PackProgress>();
  pack_progress_->phase = operation == PackOperation::refresh ? "Checking the latest upstream release…" :
      operation == PackOperation::remove ? "Removing icon library…" : "Preparing icon download…";
  pack_active_ = true;
  indexing_ = operation == PackOperation::install || operation == PackOperation::install_all;
  report_status(pack_progress_->phase);
  start([operation, queue, storage, progress = pack_progress_](const auto& library, std::stop_token stop) {
    std::atomic_bool canceled{stop.stop_requested()};
    std::stop_callback cancellation(stop, [&canceled] { canceled.store(true); });
    const PackTransferProgress update = [progress](QString phase, std::uint64_t completed, std::optional<std::uint64_t> total) {
      const std::lock_guard lock(progress->mutex);
      progress->phase = std::move(phase); progress->completed = completed; progress->total = total;
    };
    QStringList failures;
    unsigned completed{};
    const auto installed = library.packs();
    const auto cached = library.pack_catalog();
    for (const auto& seed : queue) {
      if (stop.stop_requested()) break;
      const auto scoped = [update, name = text(seed.name)](QString phase, auto count, auto total) { update(name + " · " + phase, count, total); };
      try {
        if (operation == PackOperation::remove) { library.remove_pack(seed.id); ++completed; continue; }
        scoped("Resolving current official release…", 0, std::nullopt);
        const auto known = std::ranges::find(cached, seed.id, &application::AssetPackRelease::id);
        auto release = operation != PackOperation::refresh && known != cached.end() ? *known : resolve_icon_pack(seed.id, canceled);
        const auto existing = std::ranges::find_if(installed, [&](const auto& pack) { return pack.release.id == seed.id; });
        const bool same = existing != installed.end() && existing->release.revision == release.revision && existing->release.source_integrity == release.source_integrity;
        if (same) { release.asset_count = existing->release.asset_count; release.download_bytes = existing->release.download_bytes; }
        if (stop.stop_requested()) break;
        library.cache_pack_release(release);
        if (operation != PackOperation::refresh && !same) {
          auto prepared = download_icon_pack(release, canceled, stop, scoped);
          const auto published = library.install_pack(std::move(prepared.pack), prepared.icons, storage, stop,
              [scoped](auto count, auto total) { scoped("Installing icon variants", count, std::optional<std::uint64_t>(total)); });
          library.cache_pack_release(published.release);
        }
        ++completed;
      } catch (const std::exception& error) {
        if (stop.stop_requested()) break;
        failures.push_back(text(seed.name) + ": " + QString::fromUtf8(error.what()));
      }
    }
    QString message = stop.stop_requested() ? "Cancelled" : operation == PackOperation::refresh ? "Catalog checked" :
        operation == PackOperation::remove ? "Icon library removed" : "Icon libraries installed";
    message += QString(" · %1 of %2 families completed").arg(completed).arg(queue.size());
    if (!failures.isEmpty()) message += "\n" + failures.join('\n');
    return message;
  });
}
}  // namespace vecto::ui::windows
