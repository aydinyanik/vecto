#include "scan_import.hpp"

#ifdef VECTO_LINKED_IMAGES

#include "file_browser_dialog.hpp"
#include "image_controls.hpp"
#include "product_dialog.hpp"
#include "scan_still_source.hpp"
#include "../numeric_field.hpp"
#include "vecto/core/drawing_layer_commands.hpp"
#include "vecto/core/session_commands.hpp"

#include <QtCore/QEventLoop>
#include <QtCore/QFileInfo>
#include <QtCore/QRegularExpression>
#include <QtCore/QTimer>
#include <QtWidgets/QComboBox>
#include <QtWidgets/QFormLayout>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <mutex>
#include <optional>
#include <thread>
#include <vector>

namespace vecto::ui::windows {
namespace {

struct ScanFile final {
  QString path, prefix;
  std::optional<std::int32_t> number;
};

// The last run of digits in the file's base name, and the text before it.
ScanFile scan_file(const QString& path) {
  ScanFile file{path, QFileInfo(path).completeBaseName(), std::nullopt};
  static const QRegularExpression digits(QStringLiteral("(\\d+)(?!.*\\d)"));
  if (const auto match = digits.match(file.prefix); match.hasMatch()) {
    bool ok = false;
    const auto value = match.captured(1).right(9).toInt(&ok);
    if (ok) file.number = value;
    file.prefix = file.prefix.left(match.capturedStart(1));
  }
  return file;
}

// The files' shared name before their numbers, without trailing separators.
QString layer_name(const std::vector<ScanFile>& files) {
  QString shared = files.front().prefix;
  for (const auto& file : files) {
    qsizetype length = 0;
    while (length < shared.size() && length < file.prefix.size() && shared[length] == file.prefix[length]) ++length;
    shared.truncate(length);
  }
  while (!shared.isEmpty() && (shared.back() == '_' || shared.back() == '-' || shared.back() == '.' || shared.back().isSpace()))
    shared.chop(1);
  return shared.isEmpty() ? QStringLiteral("Scans") : shared;
}

}  // namespace

bool import_scans(core::EditorServices& editor, QWidget* parent) {
  if (editor.session.transaction_active()) {
    show_message(parent, DialogTone::warning, QStringLiteral("Import Scans"), QStringLiteral("Finish the active edit first."));
    return false;
  }
  const auto paths = run_file_browser_files(parent, {.mode = FileBrowserMode::open_many,
      .title = QStringLiteral("Import Scans"), .filters = ImageControls::still_image_filter()});
  if (paths.empty()) return false;
  std::vector<ScanFile> files;
  for (const auto& path : paths) files.push_back(scan_file(path));
  const bool numbered = std::ranges::all_of(files, [](const ScanFile& file) { return file.number.has_value(); });
  std::ranges::stable_sort(files, [&](const ScanFile& a, const ScanFile& b) {
    if (numbered && a.number != b.number) return *a.number < *b.number;
    return QString::compare(a.path, b.path, Qt::CaseInsensitive) < 0;
  });
  const bool distinct = numbered && std::ranges::adjacent_find(files, {}, &ScanFile::number) == files.end();

  ProductDialog dialog(parent, QStringLiteral("Import Scans"),
      QStringLiteral("%1 scans, %2 to %3. Each becomes a drawing that streams from disk, with an empty Cleanup layer "
                     "to paint on.").arg(files.size())
          .arg(QFileInfo(files.front().path).fileName(), QFileInfo(files.back().path).fileName()),
      DialogTone::question, u"scan");
  dialog.setObjectName(QStringLiteral("ImportScansDialog"));
  auto* body = new QWidget(&dialog);
  auto* form = new QFormLayout(body);
  form->setContentsMargins(0, 0, 0, 0);
  auto* timing = new QComboBox(body);
  timing->setObjectName(QStringLiteral("ImportScansTiming"));
  timing->setAccessibleName(QStringLiteral("Scan timing"));
  timing->addItem(QStringLiteral("Expose On"));
  timing->addItem(QStringLiteral("From File Numbers"));
  timing->setToolTip(distinct ? QStringLiteral("From File Numbers: drawing 5 lands four frames after drawing 1; "
                                               "gaps hold the previous drawing")
                              : QStringLiteral("From File Numbers needs a different number in every file name"));
  if (!distinct) timing->setItemData(1, 0, Qt::UserRole - 1);
  form->addRow(QStringLiteral("Timing"), timing);
  auto* exposure = new ScrubbableDoubleSpinBox(body);
  exposure->setObjectName(QStringLiteral("ImportScansExposure"));
  exposure->setAccessibleName(QStringLiteral("Frames per scan"));
  exposure->setDecimals(0);
  exposure->setRange(1, 100);
  exposure->setSingleStep(1);
  exposure->setSuffix(QStringLiteral(" frames"));
  exposure->setValue(std::max(1, editor.drawing_layers.drawing_session().exposure));
  exposure->setToolTip(QStringLiteral("Frames each scan holds; with From File Numbers, the last scan's length"));
  form->addRow(QStringLiteral("Expose On"), exposure);
  dialog.add_body(body);
  auto* confirm = dialog.add_button(QStringLiteral("Import"), QDialog::Accepted, ProductDialog::ButtonRole::primary);
  confirm->setObjectName(QStringLiteral("ImportScansConfirm"));
  dialog.add_cancel_button();
  dialog.set_default_button(confirm);
  if (dialog.exec() != QDialog::Accepted) return false;
  const bool by_number = timing->currentIndex() == 1 && distinct;
  const auto frames = static_cast<std::int32_t>(std::lround(exposure->value()));

  // Prepare every scan (read, digest, decode once) on a few workers.
  std::vector<std::optional<core::ImageIntent>> prepared(files.size());
  std::atomic<std::size_t> next{0}, finished{0};
  std::mutex mutex;
  QString error;
  std::stop_source stop;
  ProgressDialog progress(parent, QStringLiteral("Import Scans"), QStringLiteral("Reading scans…"));
  progress.set_range(0, int(files.size()));
  {
    const auto count = std::clamp<unsigned>(std::thread::hardware_concurrency() / 4, 1, 8);
    std::vector<std::jthread> workers;
    for (unsigned i = 0; i < std::min<std::size_t>(count, files.size()); ++i)
      workers.emplace_back([&, token = stop.get_token()] {
        for (std::size_t index; !token.stop_requested() && (index = next++) < files.size(); ++finished) {
          try {
            prepared[index] = prepare_scan_still(std::filesystem::path(files[index].path.toStdWString()), token);
          } catch (const std::exception& failure) {
            std::lock_guard lock(mutex);
            if (error.isEmpty()) error = QString::fromUtf8(failure.what());
            stop.request_stop();
          }
        }
      });
    QEventLoop loop;
    QTimer timer;
    QObject::connect(&timer, &QTimer::timeout, &loop, [&] {
      progress.set_value(int(finished.load()));
      if (finished.load() >= files.size() || stop.stop_requested()) loop.quit();
    });
    progress.set_cancel_handler([&] { stop.request_stop(); loop.quit(); });
    progress.show();
    timer.start(30);
    loop.exec();
    stop.request_stop();
  }
  const bool cancelled = progress.was_canceled();
  progress.finish();
  if (cancelled) return false;
  if (!error.isEmpty() || std::ranges::any_of(prepared, [](const auto& scan) { return !scan.has_value(); })) {
    show_message(parent, DialogTone::error, QStringLiteral("Import Scans"),
                 error.isEmpty() ? QStringLiteral("A scan could not be read.") : error);
    return false;
  }
  std::vector<core::ImageIntent> scans;
  std::vector<std::int32_t> numbers;
  for (std::size_t i = 0; i < files.size(); ++i) {
    scans.push_back(std::move(*prepared[i]));
    if (by_number) numbers.push_back(*files[i].number);
  }
  const auto result = editor.drawing_layers.import_scan_drawings(std::move(scans), layer_name(files).toStdString(), frames,
      by_number ? std::optional{std::move(numbers)} : std::nullopt);
  if (!result.ok) show_message(parent, DialogTone::error, QStringLiteral("Import Scans"), QString::fromStdString(result.message));
  return result.ok;
}

}  // namespace vecto::ui::windows
#endif  // VECTO_LINKED_IMAGES
