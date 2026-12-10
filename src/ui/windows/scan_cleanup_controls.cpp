#include "scan_cleanup_controls.hpp"

#include "vecto/core/drawing_scan.hpp"
#include "vecto/core/property_commands.hpp"
#include "vecto/core/session_commands.hpp"

#include <QtWidgets/QFormLayout>
#include <QtWidgets/QLabel>
#include <QtWidgets/QPushButton>
#include <QtWidgets/QVBoxLayout>

#include <array>
#include <optional>
#include <string>

namespace vecto::ui::windows {
namespace {

// An imported layer's value, for Reset to Default.
std::optional<core::PropertyValue> scan_default(std::string_view id) {
  const core::ScanCleanup cleanup;
  if (id == core::kScanCleanup) return cleanup.enabled;
  if (id == core::kScanPaper) return cleanup.paper;
  if (id == core::kScanInk) return cleanup.ink;
  if (id == core::kScanRemovePaper) return cleanup.remove_paper;
  return std::nullopt;
}

}  // namespace

ScanCleanupControls::ScanCleanupControls(core::EditorServices& editor, std::function<void()> changed,
                                         std::function<void()> preview, std::function<void(QString)> failed,
                                         std::function<void()> register_scans, QWidget* parent)
    : QWidget(parent), editor_(editor), changed_(std::move(changed)), preview_(std::move(preview)),
      failed_(std::move(failed)),
      rows_{editor_, refresh_, edit_,
            {.number_row = QStringLiteral("ScanField_"), .number_field = QStringLiteral("Scan_"),
             .check = QStringLiteral("Scan_"), .choice = QStringLiteral("Scan_"), .label = {},
             .stream = "Edit Paper Cleanup", .color = "Edit Paper Cleanup", .edit = "Edit Paper Cleanup",
             .reset = "Reset Paper Cleanup"},
            scan_default,
            [this] { changed_(); },
            [this] { preview_(); },
            [this](QString message) { failed_(std::move(message)); }} {
  setObjectName(QStringLiteral("ScanCleanupControls"));
  auto* outer = new QVBoxLayout(this);
  outer->setContentsMargins(0, 0, 0, 0);
  outer->setSpacing(4);
  body_ = new QWidget(this);
  form_ = new QFormLayout(body_);
  form_->setContentsMargins(4, 4, 4, 4);
  form_->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
  form_->setAlignment(Qt::AlignTop);
  outer->addWidget(body_);
  register_ = new QPushButton(QStringLiteral("Register Scans…"), this);
  register_->setObjectName(QStringLiteral("RegisterScans"));
  register_->setToolTip(QStringLiteral(
      "Line the scans up: click two register marks (peg holes or crosses) on one scan, and every other scan "
      "moves and turns so its marks match"));
  connect(register_, &QPushButton::clicked, this, [register_scans = std::move(register_scans)] {
    if (register_scans) register_scans();
  });
  outer->addWidget(register_, 0, Qt::AlignLeft);
  auto* note = new QLabel(QStringLiteral(
      "Each drawing holds its scan, streamed from disk, below an empty Cleanup paint layer. "
      "Paper Cleanup changes only how the scans are shown; the files stay untouched."), this);
  note->setObjectName(QStringLiteral("ScanCleanupNote"));
  note->setWordWrap(true);
  outer->addWidget(note);
  outer->addStretch(1);
}

void ScanCleanupControls::refresh() {
  if (edit_ && editor_.session.transaction_active()) return;
  edit_.release();
  static constexpr std::array<std::string_view, 1> prefixes{core::kScanPropertyPrefix};
  register_->setEnabled(editor_.session.inspected_selection().ordered.size() == 1);
  if (refresh_.update(editor_, editor_.properties.common_properties({}, prefixes), {}, true)) {
    InspectorRefresh::refresh_animation(body_);
    return;
  }
  while (form_->count() > 0) {
    auto* item = form_->takeAt(0);
    if (auto* widget = item->widget()) { widget->hide(); widget->deleteLater(); }
    delete item;
  }
  for (const auto& descriptor : refresh_.properties()) rows_.add_row(*form_, descriptor);
}

}  // namespace vecto::ui::windows
