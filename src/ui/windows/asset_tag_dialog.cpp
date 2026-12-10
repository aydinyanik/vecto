#include "asset_tag_controller.hpp"
#include "window_header.hpp"
#include "asset_tag_download.hpp"
#include "file_browser_dialog.hpp"
#include "ui_theme.hpp"
#include <QtCore/QDir>
#include <QtCore/QFileInfo>
#include <QtCore/QSignalBlocker>
#include <QtCore/QUrl>
#include <QtGui/QDesktopServices>
#include <QtWidgets/QCheckBox>
#include <QtWidgets/QDialog>
#include <QtWidgets/QDialogButtonBox>
#include <QtWidgets/QLabel>
#include <QtWidgets/QProgressBar>
#include <QtWidgets/QPushButton>
#include <QtWidgets/QVBoxLayout>

namespace vecto::ui::windows {
namespace {
QString mb(std::uint64_t bytes) { return QString::number(static_cast<double>(bytes) / 1000000, 'f', 1) + " MB"; }
}  // namespace

void AssetTagController::show_manager() {
  if (dialog_) { dialog_->show(); dialog_->raise(); dialog_->activateWindow(); return; }
  auto* dialog = new QDialog(owner_);
  dialog_ = dialog;
  dialog->setAttribute(Qt::WA_DeleteOnClose);
  dialog->setObjectName("AssetTagManager");
  dialog->setWindowTitle("Local AI Settings");
  dialog->resize(740, 350);
  auto* layout = new QVBoxLayout(dialog);
  auto* explanation = new QLabel("Optional image tagging runs locally: one worker for background scans, up to eight for selected batches. "
      "It pauses during editing/playback. "
      "To generate and review tags, select assets and right-click → Generate AI Tags. Scores are similarities, not confidence percentages.", dialog);
  explanation->setWordWrap(true); layout->addWidget(explanation);
  enabled_control_ = new QCheckBox("Generate background AI suggestions for this library", dialog);
  enabled_control_->setObjectName("AssetTagEnabled");
  layout->addWidget(enabled_control_);
  auto* downloads = new QHBoxLayout;
  builtin_button_ = new QPushButton("Download SigLIP2 Base Q4", dialog);
  builtin_button_->setObjectName("AssetTagDownload");
  runtime_button_ = new QPushButton("Download Runtime Only", dialog);
  runtime_button_->setObjectName("AssetTagDownloadRuntime");
  cancel_ = new QPushButton("Cancel Task", dialog);
  cancel_->setObjectName("AssetTagCancel");
  downloads->addWidget(builtin_button_); downloads->addWidget(runtime_button_); downloads->addWidget(cancel_);
  layout->addLayout(downloads);
  auto* models = new QHBoxLayout;
  custom_button_ = new QPushButton("Use Custom Model…", dialog);
  custom_button_->setObjectName("AssetTagCustomModel");
  use_builtin_ = new QPushButton("Use SigLIP2", dialog);
  use_builtin_->setObjectName("AssetTagUseBuiltin");
  remove_ = new QPushButton("Remove Downloaded AI", dialog);
  remove_->setObjectName("AssetTagRemove");
  models->addWidget(custom_button_); models->addWidget(use_builtin_); models->addWidget(remove_);
  layout->addLayout(models);
  auto* contract = new QLabel("Custom package: self-contained ONNX + model.json + labels, and text embeddings for embedding models. "
      "RGB float32 NCHW input; embedding or classifier output. "
      "<a href=\"package\">Open package/example folder</a> · "
      "<a href=\"https://huggingface.co/google/siglip2-base-patch16-224\">SigLIP2 · Apache 2.0</a> · "
      "<a href=\"https://github.com/microsoft/onnxruntime/tree/v1.23.2\">ONNX Runtime · MIT</a>", dialog);
  contract->setWordWrap(true); contract->setTextInteractionFlags(Qt::TextBrowserInteraction);
  connect(contract, &QLabel::linkActivated, this, [this](const auto& link) {
    if (link == "package") {
      const auto directory = custom_.isEmpty() ? storage_ + "/package-example" : custom_;
      try { if (custom_.isEmpty()) write_builtin_tag_metadata(directory); QDesktopServices::openUrl(QUrl::fromLocalFile(directory)); }
      catch (const std::exception& error) { message_ = QString::fromUtf8(error.what()); refresh_dialog(); }
    } else QDesktopServices::openUrl(QUrl(link));
  });
  layout->addWidget(contract);
  status_ = new QLabel(dialog); status_->setObjectName("AssetTagStatus"); status_->setWordWrap(true);
  status_->setTextInteractionFlags(Qt::TextSelectableByMouse); layout->addWidget(status_);
  progress_ = new QProgressBar(dialog); progress_->setObjectName("AssetTagProgress"); layout->addWidget(progress_);
  auto* close = new QDialogButtonBox(QDialogButtonBox::Close, dialog);
  layout->addWidget(close);
  for (auto* button : dialog->findChildren<QPushButton*>()) button->setAutoDefault(false);
  connect(close, &QDialogButtonBox::rejected, dialog, &QDialog::close);
  connect(enabled_control_, &QCheckBox::toggled, this, &AssetTagController::set_enabled);
  connect(builtin_button_, &QPushButton::clicked, this, [this] { download(); });
  connect(runtime_button_, &QPushButton::clicked, this, [this] { download(false); });
  connect(custom_button_, &QPushButton::clicked, this, [this] {
    const auto file = run_file_browser(owner_, {.title = "Choose Custom AI Model Manifest", .filters = "Model manifest (model.json)"});
    if (file.isEmpty()) return;
    if (QFileInfo(file).fileName() != "model.json") { message_ = "Choose the package's model.json"; refresh_dialog(); return; }
    use_model(QFileInfo(file).absolutePath());
  });
  connect(use_builtin_, &QPushButton::clicked, this, [this] { use_model(storage_ + "/siglip2-base-q4"); });
  connect(remove_, &QPushButton::clicked, this, &AssetTagController::remove_downloads);
  connect(cancel_, &QPushButton::clicked, this, [this] { cancel(); message_ = "AI task cancelled"; refresh_dialog(); });
  install_title_bar(*dialog, {}, true);
  refresh_dialog(); dialog->show();
}

void AssetTagController::refresh_dialog() {
  if (!dialog_) return;
  dialog_->setPalette(product_palette());
  const auto style = product_theme();
  if (dialog_->styleSheet() != style) dialog_->setStyleSheet(style);
  const QSignalBlocker block(enabled_control_);
  enabled_control_->setChecked(enabled_);
  const bool idle = !future_.valid() && !batch_ && retiring_.empty();
  const bool runtime = tag_runtime_installed(storage_);
  const bool builtin = QFileInfo::exists(storage_ + "/siglip2-base-q4/model.json");
  std::uint64_t runtime_bytes{};
  bool supported = true;
  try { runtime_bytes = tag_runtime_release().bytes; }
  catch (const std::exception&) { supported = false; }
  builtin_button_->setText(builtin ? "SigLIP2 Downloaded" : "Download SigLIP2 · " + mb(63267466 + (runtime ? 0 : runtime_bytes)));
  runtime_button_->setText(runtime ? "Runtime Installed" : "Runtime Only · " + mb(runtime_bytes));
  builtin_button_->setEnabled(idle && !builtin && supported);
  runtime_button_->setEnabled(idle && !runtime && supported);
  custom_button_->setEnabled(idle); use_builtin_->setEnabled(idle && builtin);
  remove_->setEnabled(idle && (QFileInfo::exists(storage_ + "/runtime-1.23.2") || builtin)); cancel_->setEnabled(!idle);
  enabled_control_->setEnabled((runtime && (builtin || !custom_.isEmpty())) || enabled_);
  QString status = message_;
  if (loaded_) status = "Active: " + loaded_->model.name + "\n" + status;
  if (enabled_ && busy()) status += "\nBackground inference paused while interacting / playing.";
  if (!supported) status += "\nThe optional runtime is not packaged for this platform.";
  progress_->setVisible(!idle);
  if (task_) {
    std::lock_guard lock(task_->mutex);
    if (!task_->phase.isEmpty()) status += '\n' + task_->phase;
    if (task_->total && *task_->total) {
      progress_->setRange(0, 1000); progress_->setValue(static_cast<int>(1000 * task_->done / *task_->total));
    } else progress_->setRange(0, 0);
  }
  if (status_->text() != status) status_->setText(status);
}

void AssetTagController::remove_downloads() {
  if (future_.valid() || batch_ || !retiring_.empty()) return;
  set_enabled(false);
  const auto storage = storage_;
  submit([storage](const auto&) {
    remove_builtin_tag_model(storage);
    if (!QDir(storage + "/runtime-1.23.2").removeRecursively()) throw std::runtime_error("Cannot remove the optional runtime");
    Result result; result.kind = "remove"; return result;
  });
  message_ = "Removing optional downloads…";
}
}  // namespace vecto::ui::windows
