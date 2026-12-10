#include "depth_ai_models.hpp"
#include "product_dialog.hpp"
#include "ui_theme.hpp"
#include <QtCore/QFileInfo>
#include <QtCore/QTimer>
#include <QtCore/QUrl>
#include <QtGui/QDesktopServices>
#include <QtWidgets/QDialog>
#include <QtWidgets/QHBoxLayout>
#include <QtWidgets/QHeaderView>
#include <QtWidgets/QLabel>
#include <QtWidgets/QPlainTextEdit>
#include <QtWidgets/QProgressBar>
#include <QtWidgets/QPushButton>
#include <QtWidgets/QTreeWidget>
#include <QtWidgets/QVBoxLayout>
#include <atomic>
#include <memory>
#include <mutex>
#include <optional>
#include <thread>

namespace vecto::ui::windows {
namespace {
QString megabytes(std::uint64_t bytes) {
  return QStringLiteral("%1 MB").arg(double(bytes) / 1'000'000.0, 0, 'f', 0);
}

struct InstallJob final {
  ~InstallJob() { cancelled = true; }  // A closed dialog cancels; the worker then joins.
  std::atomic_bool cancelled{}, finished{};
  std::mutex mutex;
  QString phase;
  std::uint64_t done{};
  std::optional<std::uint64_t> total;
  std::optional<QString> error;
  std::jthread worker;  // Last: joins before the state above is destroyed.
};

// A management window, laid out like the icon library manager: not a notification.
class ModelsDialog final : public QDialog {
 public:
  explicit ModelsDialog(QWidget* parent) : QDialog(parent) {
    setObjectName(QStringLiteral("DepthAiModelsDialog"));
    setWindowTitle(QStringLiteral("AI Models"));
    set_themed_style_sheet(*this, product_theme());
    resize(740, 520);
    auto* layout = new QVBoxLayout(this);

    auto* intro = new QLabel(QStringLiteral("Vecto does not include or host these models. They download from their publishers, "
                                            "and run on this computer. Nothing is uploaded."),
                             this);
    intro->setObjectName(QStringLiteral("DepthAiModelsIntro"));
    intro->setWordWrap(true);
    layout->addWidget(intro);

    catalog_ = new QTreeWidget(this);
    catalog_->setObjectName(QStringLiteral("DepthAiModelCatalog"));
    catalog_->setAccessibleName(QStringLiteral("Downloadable depth models"));
    catalog_->setHeaderLabels({QStringLiteral("Model"), QStringLiteral("Download"), QStringLiteral("License"), QStringLiteral("Status")});
    catalog_->setRootIsDecorated(false);
    catalog_->setMinimumHeight(110);
    catalog_->header()->setSectionResizeMode(QHeaderView::ResizeToContents);
    catalog_->header()->setSectionResizeMode(0, QHeaderView::Stretch);
    catalog_->setToolTip(QStringLiteral("The models listed for Depth (AI). Select one to see where it comes from and its license."));
    layout->addWidget(catalog_, 1);

    details_ = new QPlainTextEdit(this);
    details_->setObjectName(QStringLiteral("DepthAiModelDetails"));
    details_->setReadOnly(true);
    details_->setAccessibleName(QStringLiteral("Model source and license"));
    details_->setToolTip(QStringLiteral("Where the selected model's files come from. You are responsible for following its license."));
    layout->addWidget(details_, 1);

    status_ = new QLabel(this);
    status_->setObjectName(QStringLiteral("DepthAiModelStatus"));
    status_->setWordWrap(true);
    status_->setTextInteractionFlags(Qt::TextSelectableByMouse);
    layout->addWidget(status_);

    progress_ = new QProgressBar(this);
    progress_->setAccessibleName(QStringLiteral("Model download progress"));
    progress_->setRange(0, 1000);
    progress_->setToolTip(QStringLiteral("Progress of the current download."));
    progress_->hide();
    layout->addWidget(progress_);

    auto* actions = new QHBoxLayout;
    const auto button = [&](const QString& label, const char* name, const QString& help) {
      auto* result = new QPushButton(label, this);
      result->setAutoDefault(false);
      result->setObjectName(QString::fromLatin1(name));
      result->setToolTip(help);
      actions->addWidget(result);
      return result;
    };
    install_ = button(QStringLiteral("Install"), "DepthAiModelInstall",
                      QStringLiteral("Downloads the selected model, and the AI runtime if needed, then checks each file's SHA-256."));
    remove_ = button(QStringLiteral("Remove"), "DepthAiModelRemove",
                     QStringLiteral("Deletes the selected model's downloaded files. Depth (AI) Fields using it stop until it is reinstalled."));
    edit_list_ = button(QStringLiteral("Edit Model List…"), "DepthAiModelEditList",
                        QStringLiteral("Opens depth_models.json, where you can add models or replace download links. "
                                       "Reopen this window to see your changes."));
    actions->addStretch();
    cancel_ = button(QStringLiteral("Cancel Download"), "DepthAiModelCancel", QStringLiteral("Stops the current download. Nothing partial is kept."));
    auto* close = button(QStringLiteral("Close"), "DepthAiModelClose", QStringLiteral("Closes this window. A running download is cancelled."));
    layout->addLayout(actions);

    connect(catalog_, &QTreeWidget::currentItemChanged, this, [this] { update_state(); });
    connect(install_, &QPushButton::clicked, this, [this] { start_install(); });
    connect(remove_, &QPushButton::clicked, this, [this] { remove_selected(); });
    connect(edit_list_, &QPushButton::clicked, this, [this] { edit_list(); });
    connect(cancel_, &QPushButton::clicked, this, [this] {
      if (job_) {
        job_->cancelled = true;
        job_->worker.request_stop();
      }
    });
    connect(close, &QPushButton::clicked, this, &QDialog::close);

    reload();
    timer_ = new QTimer(this);
    timer_->setInterval(100);
    connect(timer_, &QTimer::timeout, this, [this] { poll_install(); });
  }

 private:
  void reload() {
    const auto selected = catalog_->currentItem() ? catalog_->currentItem()->data(0, Qt::UserRole).toString() : QString();
    list_ = depth_ai_models();
    catalog_->clear();
    for (const auto& model : list_.models) {
      auto* item = new QTreeWidgetItem(catalog_, {model.name, megabytes(model.download_bytes()), model.license,
                                                  depth_ai_model_is_installed(model.id) ? QStringLiteral("Installed") : QStringLiteral("Not installed")});
      item->setData(0, Qt::UserRole, model.id);
      if (model.id == selected) catalog_->setCurrentItem(item);
    }
    if (!catalog_->currentItem() && catalog_->topLevelItemCount()) catalog_->setCurrentItem(catalog_->topLevelItem(0));
    update_state();
  }

  [[nodiscard]] const DepthAiModel* selected_model() const {
    const auto* item = catalog_->currentItem();
    if (!item) return nullptr;
    const auto id = item->data(0, Qt::UserRole).toString();
    for (const auto& model : list_.models) {
      if (model.id == id) return &model;
    }
    return nullptr;
  }

 public:
  // Shows `id` first when it is listed (Manage Voices opens on the voice model).
  void select(const QString& id) {
    for (int row = 0; row < catalog_->topLevelItemCount(); ++row) {
      auto* item = catalog_->topLevelItem(row);
      if (item->data(0, Qt::UserRole).toString() == id) catalog_->setCurrentItem(item);
    }
  }

 private:
  void update_state() {
    const auto* model = selected_model();
    const bool busy = job_ != nullptr;
    const bool installed = model && depth_ai_model_is_installed(model->id);
    install_->setEnabled(model && !installed && !busy);
    remove_->setEnabled(installed && !busy);
    edit_list_->setEnabled(!busy);
    cancel_->setEnabled(busy);
    if (!busy) status_->setText(list_.problem);
    if (!model) {
      details_->clear();
      return;
    }
    auto text = QStringLiteral("%1\nLicense: %2\n%3\nProject: %4\n")
                    .arg(model->name, model->license, model->license_url, model->source_url);
    if (model->from_user_list) text += QStringLiteral("From your model list.\n");
    // Voice models share camera tracking's smaller runtime on Windows.
    const bool camera_tracking = depth_ai_model_is_camera_tracking(*model) || depth_ai_model_is_voice(*model);
    if (depth_ai_model_is_voice(*model)) {
      text += QStringLiteral("Use: Storyboard voice-over (speaks each shot's Dialogue), not a Depth (AI) Field model.\n");
    } else if (depth_ai_model_is_multi_view(*model)) {
      text += QStringLiteral("Use: camera tracking (multi-view depth), not a Depth (AI) Field model.\n");
    } else if (depth_ai_model_is_dense_matcher(*model)) {
      text += QStringLiteral("Use: camera tracking (dense point cloud), not a Depth (AI) Field model.\n");
    } else if (depth_ai_model_is_feature_matcher(*model)) {
      text += QStringLiteral("Use: Camera Track (matches features across nearby frames), not a Depth (AI) Field model.\n");
    }
    const auto runtime = camera_tracking ? depth_ai_multi_view_runtime_download_bytes() : depth_ai_runtime_download_bytes();
    if (runtime > 0 && camera_tracking) {
      text += QStringLiteral("\nThe first install also downloads ONNX Runtime with its GPU support (Microsoft, %1).\n").arg(megabytes(runtime));
    } else if (runtime > 0) {
      text += QStringLiteral("\nThe first install also downloads ONNX Runtime and its GPU plugin (Microsoft, MIT, %1).\n").arg(megabytes(runtime));
    }
    text += QStringLiteral("\nFiles:\n");
    for (const auto& file : model->files) text += file.url + "\n";
    details_->setPlainText(text);
  }

  void start_install() {
    const auto* model = selected_model();
    if (!model || job_) return;
    job_ = std::make_unique<InstallJob>();
    progress_->setValue(0);
    progress_->show();
    status_->setText(QStringLiteral("Starting download…"));
    update_state();
    job_->worker = std::jthread([job = job_.get(), model = *model](std::stop_token stop) {
      try {
        install_depth_ai_model(model, job->cancelled, stop, [job](QString phase, auto done, auto total) {
          std::lock_guard lock(job->mutex);
          job->phase = std::move(phase);
          job->done = done;
          job->total = total;
        });
      } catch (const std::exception& error) {
        std::lock_guard lock(job->mutex);
        job->error = QString::fromUtf8(error.what());
      }
      job->finished = true;
    });
    timer_->start();
  }

  void poll_install() {
    if (!job_) return;
    if (!job_->finished) {
      std::lock_guard lock(job_->mutex);
      if (!job_->phase.isEmpty()) status_->setText(job_->phase);
      if (job_->total && *job_->total) progress_->setValue(int(1000 * job_->done / *job_->total));
      return;
    }
    timer_->stop();
    const bool cancelled = job_->cancelled;
    std::optional<QString> error;
    {
      std::lock_guard lock(job_->mutex);
      error = job_->error;
    }
    job_.reset();
    progress_->hide();
    if (!error) configure_depth_ai_from_storage();
    reload();
    status_->setText(error ? (cancelled ? QStringLiteral("Download cancelled.") : *error) : QStringLiteral("Installed."));
  }

  void remove_selected() {
    const auto* model = selected_model();
    if (!model) return;
    if (!confirm_action(this, QStringLiteral("Remove %1?").arg(model->name),
                        QStringLiteral("Its downloaded files are deleted. You can install it again at any time."), QStringLiteral("Remove"),
                        ProductDialog::ButtonRole::destructive)) {
      return;
    }
    try {
      remove_depth_ai_model(model->id);
      reload();
      status_->setText(QStringLiteral("Removed."));
    } catch (const std::exception& error) {
      status_->setText(QString::fromUtf8(error.what()));
    }
  }

  void edit_list() {
    try {
      QDesktopServices::openUrl(QUrl::fromLocalFile(depth_ai_user_list_path()));
      status_->setText(QStringLiteral("Your model list: %1").arg(depth_ai_user_list_path()));
    } catch (const std::exception& error) {
      status_->setText(QString::fromUtf8(error.what()));
    }
  }

  QTreeWidget* catalog_{};
  QPlainTextEdit* details_{};
  QLabel* status_{};
  QProgressBar* progress_{};
  QPushButton* install_{};
  QPushButton* remove_{};
  QPushButton* edit_list_{};
  QPushButton* cancel_{};
  QTimer* timer_{};
  DepthAiModelList list_;
  std::unique_ptr<InstallJob> job_;
};
} // namespace

void show_depth_ai_models_dialog(QWidget* parent, const QString& select) {
  ModelsDialog dialog(parent ? parent->window() : nullptr);
  if (!select.isEmpty()) dialog.select(select);
  dialog.exec();
}
} // namespace vecto::ui::windows
