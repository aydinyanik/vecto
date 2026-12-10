#include "document_cmyk_profile_control.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/color_commands.hpp"
#include "file_browser_dialog.hpp"
#include "product_dialog.hpp"
#include "vecto/color/icc.hpp"
#include "vecto/color/cmyk_converter.hpp"
#include "vecto/core/cmyk_conversion.hpp"

#include <QtCore/QSignalBlocker>
#include <QtCore/QPointer>
#include <QtCore/QThread>
#include <QtCore/QThreadPool>
#include <QtWidgets/QApplication>
#include <QtWidgets/QListView>
#include <QtWidgets/QPushButton>

#include <filesystem>
#include <fstream>
#include <stdexcept>

namespace vecto::ui::windows {
namespace {
enum Item : int { kNone = 0, kCurrent = 1, kChoose = 2 };
}  // namespace

core::IccProfileRef cmyk_icc_resource(const QString& path) {
  std::ifstream file(std::filesystem::path(path.toStdU16String()), std::ios::binary | std::ios::ate);
  if (!file) throw std::runtime_error("The ICC profile could not be opened.");
  const auto size = static_cast<std::streamoff>(file.tellg());
  if (size <= 0 || size > static_cast<std::streamoff>(color::icc::kMaxProfileBytes))
    throw std::runtime_error("The ICC profile is empty or larger than 4 MiB.");
  std::vector<std::uint8_t> bytes(static_cast<std::size_t>(size));
  file.seekg(0);
  file.read(reinterpret_cast<char*>(bytes.data()), size);
  if (!file) throw std::runtime_error("The ICC profile could not be read.");
  const auto info = color::icc::inspect(bytes);
  if (!info.cmyk_source || !info.cmyk_destination)
    throw std::runtime_error(info.color_model != color::icc::ColorModel::cmyk
        ? "The document CMYK profile must be a CMYK profile."
        : "This CMYK profile cannot convert in both directions (it needs A2B and B2A tables).");
  auto resource = std::make_shared<core::IccProfileResource>();
  resource->sha256 = info.sha256;
  resource->description = info.description;
  resource->bytes = std::move(bytes);
  return {std::move(resource)};
}

namespace {
QString profile_name(const core::IccProfileRef& profile) {
  return profile->description.empty() ? QStringLiteral("ICC %1").arg(QString::fromStdString(profile->sha256.substr(0, 12)))
                                      : QString::fromStdString(profile->description);
}
}  // namespace

core::CmykConverterFactory make_desktop_cmyk_converter_factory() {
  return [factory = color::make_cmyk_converter_factory()](const core::IccProfileResource& profile) {
    if (!qApp || QThread::currentThread() != qApp->thread()) return factory(profile);
    // No Cancel: a pending document operation must not use a fallback on cancellation.
    ProgressDialog progress(QApplication::activeWindow(), QStringLiteral("Color management"),
                            QStringLiteral("Preparing CMYK profile…"), QString{});
    progress.setWindowModality(Qt::ApplicationModal);
    const QPointer<ProgressDialog> target(&progress);
    auto result = std::make_shared<std::shared_ptr<const core::CmykConverter>>();
    QThreadPool::globalInstance()->start([factory, profile, target, result] {
      const auto built = factory(profile);
      QMetaObject::invokeMethod(qApp, [target, result, built] {
        *result = built;
        if (target) target->finish();
      }, Qt::QueuedConnection);
    });
    progress.exec();  // Services paint/events; profile transforms never compile on this thread.
    return *result;
  };
}

DocumentCmykProfileControl::DocumentCmykProfileControl(
    core::EditorServices& editor, std::function<void(const core::ActionResult&)> applied, QWidget* parent)
    : QComboBox(parent), editor_(editor), applied_(std::move(applied)) {
  setObjectName(QStringLiteral("documentCmykProfile"));
  setAccessibleName(QStringLiteral("Document CMYK profile"));
  addItem(QStringLiteral("None (uncalibrated)"), kNone);
  addItem(QString{}, kCurrent);
  addItem(QStringLiteral("Choose ICC Profile…"), kChoose);
  connect(this, qOverload<int>(&QComboBox::activated), this, [this](int index) {
    const int item = itemData(index).toInt();
    if (item == kNone) change({});
    else if (item == kChoose) choose();
    refresh();
  });
  refresh();
}

void DocumentCmykProfileControl::choose() {
  FileBrowserRequest request;
  request.title = QStringLiteral("Choose Document CMYK Profile");
  request.filters = QStringLiteral("ICC profiles (*.icc *.icm)");
  const auto path = run_file_browser(this, request);
  if (path.isEmpty()) return;
  try { change(cmyk_icc_resource(path)); }
  catch (const std::exception& error) {
    show_message(this, DialogTone::warning, QStringLiteral("Unsupported ICC profile"), QString::fromUtf8(error.what()));
  }
}

void DocumentCmykProfileControl::change(core::IccProfileRef profile) {
  if (profile == editor_.session.document().color.cmyk_profile()) return;
  ProductDialog ask(this, QStringLiteral("Document CMYK Profile"),
      (profile ? QStringLiteral("Change the document CMYK profile to %1?").arg(profile_name(profile))
               : QStringLiteral("Remove the document CMYK profile?")) +
          QStringLiteral("\n\nConvert keeps CMYK colors looking the same by changing their ink numbers. Assign keeps "
                         "the ink numbers, so CMYK colors may shift. RGB and Lab colors are not affected."),
      DialogTone::question, u"palette");
  auto* convert = ask.add_button(QStringLiteral("Convert Inks"), QDialog::Accepted);
  auto* assign = ask.add_button(QStringLiteral("Assign Profile"), QDialog::Accepted, ProductDialog::ButtonRole::primary);
  ask.add_cancel_button();
  ask.set_default_button(assign);
  ask.exec();
  const auto* chosen = ask.clicked_button();
  if (chosen == convert) applied_(editor_.colors.convert_cmyk_profile(std::move(profile)));
  else if (chosen == assign) applied_(editor_.colors.set_cmyk_profile(std::move(profile)));
}

void DocumentCmykProfileControl::refresh() {
  const QSignalBlocker block(this);
  const auto& profile = editor_.session.document().color.cmyk_profile();
  const int current = findData(kCurrent);
  if (profile) {
    // Unresolved: missing bytes or a profile this build cannot convert with.
    const bool resolved = core::document_cmyk_converter(editor_.session.document()) != nullptr;
    setItemText(current, resolved ? profile_name(profile) : QStringLiteral("%1 (unresolved)").arg(profile_name(profile)));
    setItemData(current, resolved
        ? QStringLiteral("CMYK colors are managed through this profile (relative colorimetric, black point compensation).")
        : QStringLiteral("The profile sha256 %1 is missing or unsupported. CMYK colors use the uncalibrated "
                         "fallback until you choose the profile again.").arg(QString::fromStdString(profile->sha256)),
        Qt::ToolTipRole);
    setCurrentIndex(current);
  } else {
    setCurrentIndex(findData(kNone));
  }
  if (auto* view = qobject_cast<QListView*>(this->view())) view->setRowHidden(current, !profile);
  setToolTip(itemData(currentIndex(), Qt::ToolTipRole).toString().isEmpty()
      ? QStringLiteral("Profile for every CMYK color in the document. Without one, CMYK uses an uncalibrated conversion.")
      : itemData(currentIndex(), Qt::ToolTipRole).toString());
  setEnabled(!editor_.session.transaction_active() && !editor_.session.text_edit().has_value());
}

}  // namespace vecto::ui::windows
