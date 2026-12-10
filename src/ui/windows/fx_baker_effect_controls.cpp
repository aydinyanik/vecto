#include "fx_baker_effect_controls.hpp"
#include "attribute_help.hpp"
#include "fx_bake_jobs.hpp"
#include "mixed_value_widgets.hpp"
#include "property_reset.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/effect_commands.hpp"
#include "vecto/core/session_commands.hpp"
#include <QtCore/QDir>
#include <QtCore/QLocale>
#include <QtCore/QUrl>
#include <QtGui/QDesktopServices>
#include <QtCore/QSignalBlocker>
#include <QtCore/QTimer>
#include <QtWidgets/QComboBox>
#include <QtWidgets/QHBoxLayout>
#include <QtWidgets/QLabel>
#include <QtWidgets/QProgressBar>
#include <QtWidgets/QPushButton>
#include <QtWidgets/QVBoxLayout>
#include <algorithm>

namespace vecto::ui::windows {
namespace {
template <std::size_t N>
QComboBox* choice(QWidget* parent, QVBoxLayout* layout, const char* caption, const char* name,
                  const std::array<std::string_view, N>& labels) {
  auto* row = new QWidget(parent); auto* row_layout = new QHBoxLayout(row);
  row_layout->setContentsMargins(0, 0, 0, 0); row_layout->setSpacing(5);
  auto* combo = new QComboBox(row);
  combo->setObjectName(QStringLiteral("fx_baker.") + name);
  combo->setAccessibleName(QStringLiteral("FX Baker ") + caption);
  combo->setPlaceholderText(QString(QChar(0x2014)));
  for (const auto label : labels) combo->addItem(QString::fromUtf8(label.data(), qsizetype(label.size())));
  bind_attribute_help(combo, QStringLiteral("effect.item.fx_baker.") + name);
  auto* label = new QLabel(caption, row); label->setBuddy(combo);
  row_layout->addWidget(label); row_layout->addWidget(combo, 1); layout->addWidget(row);
  return combo;
}
QPushButton* command(QWidget* parent, QHBoxLayout* layout, const char* text, const char* name) {
  auto* button = new QPushButton(text, parent);
  button->setObjectName(name);
  bind_attribute_help(button, QString::fromLatin1(name));
  layout->addWidget(button);
  return button;
}
QString size_text(std::uint64_t bytes) { return QLocale().formattedDataSize(qint64(bytes)); }
}  // namespace

FxBakerEffectControls::FxBakerEffectControls(core::EditorServices& editor, SelectionProvider selected,
    std::function<void()> changed, std::function<void()> previewed, std::function<void(QString)> failed, QWidget* parent)
    : QWidget(parent), editor_(editor), selected_(std::move(selected)), changed_(std::move(changed)),
      previewed_(std::move(previewed)), failed_(std::move(failed)) {
  setObjectName("FxBakerEffectControls"); setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Maximum);
  layout_ = new QVBoxLayout(this);
  layout_->setContentsMargins(0, 0, 0, 0); layout_->setSpacing(5); layout_->setAlignment(Qt::AlignTop);
  format_ = choice(this, layout_, "Format", "format", core::fx_baker_format_labels);
  connect(format_, qOverload<int>(&QComboBox::currentIndexChanged), this, [this](int value) {
    if (value >= 0) apply({.format = static_cast<core::FxBakerFormat>(value)});
  });
  bind_property_default(format_, core::FxBakerFormat::lossless, [this](core::FxBakerFormat value) { apply({.format = value}); });
  range_ = choice(this, layout_, "Range", "range", core::fx_baker_range_labels);
  connect(range_, qOverload<int>(&QComboBox::currentIndexChanged), this, [this](int value) {
    if (value >= 0) apply({.range = static_cast<core::FxBakerRange>(value)});
  });
  bind_property_default(range_, core::FxBakerRange::playback_range, [this](core::FxBakerRange value) { apply({.range = value}); });
  auto_rebake_ = new MixedStateCheckBox(QStringLiteral("Auto Re-bake"), this, false);
  auto_rebake_->setObjectName(QStringLiteral("fx_baker.auto_rebake"));
  auto_rebake_->setAccessibleName(QStringLiteral("FX Baker Auto Re-bake"));
  bind_attribute_help(auto_rebake_, QStringLiteral("effect.item.fx_baker.auto_rebake"));
  connect(auto_rebake_, &QCheckBox::checkStateChanged, this, [this](Qt::CheckState value) {
    if (value != Qt::PartiallyChecked) apply({.auto_rebake = value == Qt::Checked});
  });
  bind_property_default(auto_rebake_, false, [this](bool value) { apply({.auto_rebake = value}); });
  layout_->addWidget(auto_rebake_);

  auto* commands = new QWidget(this); auto* row = new QHBoxLayout(commands);
  row->setContentsMargins(0, 0, 0, 0); row->setSpacing(5);
  bake_ = command(commands, row, "Bake", "FxBakerBake");
  rebake_ = command(commands, row, "Re-bake Stale", "FxBakerRebakeStale");
  clear_ = command(commands, row, "Clear Bake", "FxBakerClear");
  cancel_ = command(commands, row, "Cancel", "FxBakerCancel");
  layout_->addWidget(commands);
  const auto run = [this](FxBakeJobs::Mode mode) {
    for (const auto& target : targets()) {
      const auto error = FxBakeJobs::instance().start(editor_, target.selection, mode);
      if (!error.isEmpty()) { failed_(error); break; }
    }
    refresh_status();
  };
  connect(bake_, &QPushButton::clicked, this, [run] { run(FxBakeJobs::Mode::bake); });
  connect(rebake_, &QPushButton::clicked, this, [run] { run(FxBakeJobs::Mode::rebake_stale); });
  connect(clear_, &QPushButton::clicked, this, [this] {
    for (const auto& target : targets()) FxBakeJobs::instance().clear(editor_, target.selection);
    refresh_status(); changed_();
  });
  connect(cancel_, &QPushButton::clicked, this, [this] {
    for (const auto& target : targets()) FxBakeJobs::instance().cancel(target.selection);
    refresh_status();
  });
  progress_ = new QProgressBar(this);
  progress_->setObjectName(QStringLiteral("FxBakerProgress"));
  progress_->setAccessibleName(QStringLiteral("FX Baker progress"));
  progress_->setTextVisible(true);
  bind_attribute_help(progress_, QStringLiteral("FxBakerProgress"));
  layout_->addWidget(progress_);
  status_ = new QLabel(this);
  status_->setObjectName(QStringLiteral("FxBakerStatus"));
  status_->setAccessibleName(QStringLiteral("FX Baker status"));
  status_->setWordWrap(true);
  bind_attribute_help(status_, QStringLiteral("FxBakerStatus"));
  layout_->addWidget(status_);
  show_folder_ = new QPushButton(QStringLiteral("Show Folder"), this);
  show_folder_->setObjectName(QStringLiteral("FxBakerShowFolder"));
  bind_attribute_help(show_folder_, QStringLiteral("FxBakerShowFolder"));
  layout_->addWidget(show_folder_);
  connect(show_folder_, &QPushButton::clicked, this, [this] {
    const auto entries = targets();
    if (entries.empty()) return;
    const auto folder = FxBakeJobs::instance().folder(editor_, entries.front().selection);
    if (folder.isEmpty()) { failed_(QStringLiteral("No cache location: add one in Preferences > Memory & Cache.")); return; }
    // The folder is created on the first bake; an empty one shows where frames will go.
    if (!QDir().mkpath(folder) || !QDesktopServices::openUrl(QUrl::fromLocalFile(folder)))
      failed_(QStringLiteral("Cannot open ") + folder);
  });
  // Progress and stale state change without document edits (background bake, upstream edits).
  poll_ = new QTimer(this); poll_->setInterval(250);
  connect(poll_, &QTimer::timeout, this, [this] {
    const auto generation = FxBakeJobs::instance().generation();
    const auto revision = editor_.session.document_open() ? editor_.session.document().mutation_revision() : 0;
    if (generation != shown_generation_ || revision != shown_revision_) refresh_status();
  });
  FxBakeJobs::instance().watch(editor_, *this);
  hide();
}
FxBakerEffectControls::~FxBakerEffectControls() {
  destroying_ = true;
  if (gesture_ && editor_.session.transaction_active()) (void)editor_.session.cancel_transaction();
}
bool FxBakerEffectControls::gestureActive() const { return static_cast<bool>(gesture_); }
void FxBakerEffectControls::setEffect(const core::EffectEntry* effect) {
  if (gestureActive() && editor_.session.transaction_active()) return;
  active_ = effect && effect->type == core::EffectType::fx_baker;
  setVisible(active_);
  if (active_) { poll_->start(); refresh(); } else poll_->stop();
}
auto FxBakerEffectControls::targets() const -> Entries {
  Entries result;
  for (const auto& t : gesture_ ? gesture_.effects() : selected_(core::EffectType::fx_baker)) {
    if (std::ranges::any_of(result, [&](const auto& value) { return value.selection == t; })) continue;
    const auto* entries = editor_.session.displayed_document().effects.effect_entries(t.definition, t.effect);
    if (!entries) continue;
    const auto found = std::ranges::find(*entries, t.effect, &core::EffectEntry::id);
    if (found != entries->end() && found->type == core::EffectType::fx_baker) result.push_back({t, found->fx_baker});
  }
  return result;
}
void FxBakerEffectControls::apply(const core::FxBakerPatch& patch) {
  if (refreshing_) return;
  if (gesture_) gesture_.commit();
  if (!gesture_.begin_effects("Edit FX Baker", [this]() -> const Entries& { return gesture_start_ = targets(); })) return;
  core::EffectProperties properties; properties.fx_baker = patch;
  if (gesture_.check(editor_.effects.set_effect_properties(gesture_.effects(), properties))) gesture_.commit();
}
void FxBakerEffectControls::finish(const core::ActionResult& result) {
  if (destroying_) return;
  refresh(); if (!result.ok) failed_(QString::fromStdString(result.message)); else changed_();
}
void FxBakerEffectControls::refresh() {
  if (!active_ || gestureActive()) return;
  const auto entries = targets(); if (entries.empty()) return;
  refreshing_ = true;
  const auto mixed = [&](auto member) {
    return std::ranges::any_of(entries, [&](const auto& t) { return t.settings.*member != entries.front().settings.*member; });
  };
  {
    const QSignalBlocker a(format_), b(range_), c(auto_rebake_);
    const auto& first = entries.front().settings;
    format_->setCurrentIndex(mixed(&core::FxBakerSettings::format) ? -1 : int(first.format));
    range_->setCurrentIndex(mixed(&core::FxBakerSettings::range) ? -1 : int(first.range));
    auto_rebake_->setCheckState(mixed(&core::FxBakerSettings::auto_rebake) ? Qt::PartiallyChecked
        : first.auto_rebake ? Qt::Checked : Qt::Unchecked);
  }
  refreshing_ = false;
  refresh_status();
}
void FxBakerEffectControls::refresh_status() {
  if (!active_) return;
  shown_generation_ = FxBakeJobs::instance().generation();
  shown_revision_ = editor_.session.document_open() ? editor_.session.document().mutation_revision() : 0;
  FxBakeSummary total;
  for (const auto& target : targets()) {
    const auto summary = FxBakeJobs::instance().summary(editor_, target.selection);
    total.baked += summary.baked; total.stale += summary.stale; total.missing += summary.missing;
    total.disk_bytes += summary.disk_bytes; total.running = total.running || summary.running;
    total.done += summary.done; total.total += summary.total;
    if (!summary.message.isEmpty()) total.message = summary.message;
  }
  const auto frames = total.baked + total.stale + total.missing;
  QString state;
  if (total.running) state = QStringLiteral("Baking (%1%)").arg(total.total ? 100 * total.done / total.total : 0);
  else if (!frames || total.baked + total.stale == 0) state = QStringLiteral("Not baked");
  else if (total.baked == frames) state = QStringLiteral("Baked");
  else if (total.baked == 0 && total.missing == 0) state = QStringLiteral("Stale");
  else if (total.stale) state = QStringLiteral("Partially stale");
  else state = QStringLiteral("Partially baked");
  QStringList lines{QStringLiteral("%1 · %2 of %3 frames valid · %4 on disk")
      .arg(state).arg(total.baked).arg(frames).arg(size_text(total.disk_bytes))};
  if (total.stale) lines << QStringLiteral("%1 stale frames compute live until re-baked.").arg(total.stale);
  if (!total.message.isEmpty() && !total.running) lines << total.message;
  if (const auto entries = targets(); entries.size() == 1)
    if (const auto folder = FxBakeJobs::instance().folder(editor_, entries.front().selection); !folder.isEmpty())
      lines << QStringLiteral("Folder: ") + QDir::toNativeSeparators(folder);
  status_->setText(lines.join('\n'));
  progress_->setVisible(total.running);
  progress_->setRange(0, int(std::max<std::size_t>(total.total, 1)));
  progress_->setValue(int(total.done));
  progress_->setFormat(QStringLiteral("Baking %v of %m frames"));
  bake_->setEnabled(!total.running && total.baked < frames);
  rebake_->setEnabled(!total.running && total.stale > 0);
  clear_->setEnabled(total.disk_bytes > 0);
  cancel_->setVisible(total.running);
}
} // namespace vecto::ui::windows
