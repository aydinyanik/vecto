#include "matte_model_install.hpp"
#include "asset_tag_download.hpp"
#include "asset_tag_model.hpp"
#include "product_dialog.hpp"
#include "../../application/tracking_auto_masks.hpp"
#include "vecto/application/matte_segmentation.hpp"
#include <QtCore/QPointer>
#include <QtCore/QTimer>
#include <atomic>
#include <memory>
#include <mutex>
#include <optional>
#include <thread>

namespace vecto::ui::windows {
namespace {
struct Download final {
  ~Download() { cancelled = true; }  // A closed dialog cancels; the worker then joins.
  std::atomic_bool cancelled{}, finished{};
  std::mutex mutex;
  QString phase;
  std::uint64_t done{};
  std::optional<std::uint64_t> total;
  std::optional<QString> error;
  std::jthread worker;  // Last: joins before the state above is destroyed.
};

using Installer = void (*)(const QString&, const std::atomic_bool&, std::stop_token, PackTransferProgress);

struct InstallText final {
  QString question, explanation, progress, failure;
};

// Asks first, then installs on a worker with a cancellable progress dialog; `configure` publishes the
// installed files and `finished` runs on the UI thread with whether the install succeeded.
void install_interactively(QWidget* parent, const InstallText& text, Installer installer, void (*configure)(),
                           std::function<void(bool)> finished) {
  const auto storage = default_tag_storage();
  if (!confirm_action(parent, text.question, text.explanation.arg(storage), QStringLiteral("Download"))) {
    finished(false);
    return;
  }
  auto* dialog = new ProgressDialog(parent ? parent->window() : nullptr, text.progress, QStringLiteral("Starting download…"));
  dialog->setAttribute(Qt::WA_DeleteOnClose); dialog->set_range(0, 1000);
  auto download = std::make_shared<Download>();
  dialog->set_cancel_handler([download] { download->cancelled = true; download->worker.request_stop(); });
  // The dialog's callbacks own the state; the worker only borrows it until joined.
  download->worker = std::jthread([download = download.get(), storage, installer](std::stop_token stop) {
    try {
      installer(storage, download->cancelled, stop, [download](QString phase, auto done, auto total) {
        std::lock_guard lock(download->mutex);
        download->phase = std::move(phase); download->done = done; download->total = total;
      });
    } catch (const std::exception& e) {
      std::lock_guard lock(download->mutex); download->error = QString::fromUtf8(e.what());
    }
    download->finished = true;
  });
  auto* timer = new QTimer(dialog);
  QObject::connect(timer, &QTimer::timeout, dialog,
      [dialog, timer, download, parent = QPointer<QWidget>(parent), finished, configure, failure = text.failure] {
    if (!download->finished) {
      std::lock_guard lock(download->mutex);
      if (!download->phase.isEmpty()) dialog->set_label_text(download->phase);
      if (download->total && *download->total) dialog->set_value(int(1000 * download->done / *download->total));
      return;
    }
    timer->stop();
    const bool cancelled = download->cancelled;
    std::optional<QString> error;
    { std::lock_guard lock(download->mutex); error = download->error; }
    dialog->finish();
    if (!error) configure();
    else if (!cancelled)
      show_message(parent, DialogTone::error, failure, *error);
    finished(!error);
  });
  timer->start(100);
  dialog->show();
}
} // namespace

bool matte_segmentation_model_available() { return matte_segmentation_model_installed(default_tag_storage()); }

void configure_matte_segmentation_from_storage() {
  const auto storage = default_tag_storage();
  if (!matte_segmentation_model_installed(storage)) return;
  application::configure_matte_segmentation_model(tag_runtime_library(storage).toStdString(),
      matte_segmentation_model_directory(storage).toStdString());
}

void install_matte_segmentation_model_interactively(QWidget* parent, std::function<void(bool)> finished) {
  if (matte_segmentation_model_installed(default_tag_storage())) { configure_matte_segmentation_from_storage(); finished(true); return; }
  install_interactively(parent,
      {QStringLiteral("Install AI Segmentation?"),
       QStringLiteral("Refine Matte Scribbles can find the whole subject your strokes point at with SAM 2.1 Small "
                      "(Meta, Apache 2.0). Vecto downloads about 183 MB from Hugging Face, plus ONNX Runtime "
                      "(Microsoft, MIT, about 8 MB) if it is not installed yet, into\n%1\n\n"
                      "Segmentation runs on this computer; nothing is uploaded. Without the model, Scribbles "
                      "segments by color."),
       QStringLiteral("Installing AI Segmentation"), QStringLiteral("AI Segmentation Not Installed")},
      [](const QString& storage, const std::atomic_bool& cancelled, std::stop_token stop, PackTransferProgress progress) {
        install_matte_segmentation_model(storage, cancelled, stop, std::move(progress));
      },
      configure_matte_segmentation_from_storage, std::move(finished));
}

bool tracking_mask_models_available() { return tracking_mask_models_installed(default_tag_storage()); }

void configure_tracking_mask_models_from_storage() {
  const auto storage = default_tag_storage();
  if (!tracking_mask_models_installed(storage)) return;
  configure_matte_segmentation_from_storage();
  core::configure_tracking_auto_mask_models(tag_runtime_library(storage).toStdString(),
      tracking_mask_model_directory(storage).toStdString());
}

void install_tracking_mask_models_interactively(QWidget* parent, std::function<void(bool)> finished) {
  if (tracking_mask_models_installed(default_tag_storage())) { configure_tracking_mask_models_from_storage(); finished(true); return; }
  install_interactively(parent,
      {QStringLiteral("Install Auto Masks?"),
       QStringLiteral("Auto Masks keeps moving people, animals and vehicles and the sky out of the Motion "
                      "Tracker's analysis. It finds subjects with D-FINE S (Apache 2.0, about 42 MB), outlines "
                      "them with SAM 2.1 Small (Meta, Apache 2.0, about 183 MB) and finds the sky with a "
                      "U2-Net sky model (MIT, about 176 MB). Vecto downloads what is not installed yet from "
                      "Hugging Face, plus ONNX Runtime (Microsoft, MIT) if needed, into\n%1\n\n"
                      "The models run on this computer; nothing is uploaded."),
       QStringLiteral("Installing Auto Masks"), QStringLiteral("Auto Masks Not Installed")},
      [](const QString& storage, const std::atomic_bool& cancelled, std::stop_token stop, PackTransferProgress progress) {
        install_tracking_mask_models(storage, cancelled, stop, std::move(progress));
      },
      configure_tracking_mask_models_from_storage, std::move(finished));
}
} // namespace vecto::ui::windows
