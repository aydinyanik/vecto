#include "curve_probe_controls.hpp"
#include "attribute_group_header.hpp"
#include "product_dialog.hpp"
#include "../field_menu_command.hpp"
#include "../numeric_field_factory.hpp"
#include "vecto/core/audio_probe.hpp"
#include "vecto/core/authored_property.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/image_commands.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/timeline_commands.hpp"
#include <QtWidgets/QComboBox>
#include <QtWidgets/QHBoxLayout>
#include <QtWidgets/QLabel>
#include <QtWidgets/QListWidget>
#include <QtWidgets/QMenu>
#include <QtWidgets/QPushButton>
#include <QtWidgets/QVBoxLayout>

namespace vecto::ui::windows {
namespace {
// Start, End and Offset are fractions of the curve's length; the field shows percent.
bool percent(std::string_view member) { return member == "start" || member == "end" || member == "offset"; }
}

CurveProbeControls::CurveProbeControls(core::EditorServices& editor, std::function<void()> changed,
    std::function<void()> preview, std::function<void(QString)> error,
    std::function<std::optional<core::Uuid>(QPoint)> pick, QWidget* parent)
    : QWidget(parent), editor_(editor), changed_(std::move(changed)), preview_(std::move(preview)),
      error_(std::move(error)), pick_(std::move(pick)) {
  setObjectName("curveProbeAttributes");
  auto* root = new QVBoxLayout(this);
  root->setContentsMargins(6, 6, 6, 6);
  auto* header = new QHBoxLayout;
  header->addWidget(new AttributeGroupTitle("Curve Probes", this), 1);
  add_ = new QPushButton("Add Probe", this);
  add_->setObjectName("curveProbeAdd");
  add_->setToolTip("Add a Curve Probe to the selected clips");
  header->addWidget(add_);
  root->addLayout(header);
  list_ = new QListWidget(this);
  list_->setObjectName("curveProbeList");
  list_->setAccessibleName("Curve Probes");
  list_->setProperty("attributeHelpExcluded", true);
  list_->setContextMenuPolicy(Qt::CustomContextMenu);
  root->addWidget(list_);
  settings_ = new QWidget(this);
  settings_layout_ = new QVBoxLayout(settings_);
  settings_layout_->setContentsMargins(0, 6, 0, 0);
  root->addWidget(settings_);
  root->addStretch(1);
  connect(add_, &QPushButton::clicked, this, [this] {
    const auto clips = this->clips();
    const auto result = editor_.images.add_audio_probes(clips);
    if (result.ok && !clips.empty()) position_ = int(core::audio_probes(editor_.session.document(), clips.front()).size()) - 1;
    command(result);
  });
  connect(list_, &QListWidget::currentRowChanged, this, [this](int row) {
    if (refreshing_ || row < 0) return;
    position_ = row;
    refresh();
  });
  connect(list_, &QListWidget::itemDoubleClicked, this, [this] {
    const auto targets = this->targets();
    if (targets.empty()) return;
    const auto* probe = core::audio_probe(editor_.session.document(), targets.front());
    const auto name = prompt_text(this, "Rename Curve Probe", "Name", QString::fromStdString(probe->name));
    if (name) command(editor_.images.rename_audio_probes(targets, name->toStdString()));
  });
  connect(list_, &QListWidget::customContextMenuRequested, this, [this](QPoint point) {
    if (auto* item = list_->itemAt(point)) { position_ = list_->row(item); show_menu(list_->viewport()->mapToGlobal(point)); }
  });
}

std::vector<core::Uuid> CurveProbeControls::clips() const { return editor_.images.audio_fx_owners(); }

std::vector<core::AudioProbeSelection> CurveProbeControls::targets() const {
  std::vector<core::AudioProbeSelection> result;
  for (const auto& clip : clips()) {
    const auto probes = core::audio_probes(editor_.session.document(), clip);
    if (position_ >= 0 && std::size_t(position_) < probes.size()) result.push_back({clip, probes[std::size_t(position_)].id});
  }
  return result;
}

auto CurveProbeControls::addresses(std::string_view member) const -> Addresses {
  Addresses result;
  for (const auto& target : targets()) result.push_back({target.owner, core::audio_probe_address(target.probe, member)});
  return result;
}

void CurveProbeControls::command(const core::ActionResult& result) {
  if (!result.ok) error_(QString::fromStdString(result.message));
  changed_(); refresh();
}

void CurveProbeControls::submit(std::string_view member, const core::AnimationValue& value, bool finish) {
  if (refreshing_ || (!gesture_ && editor_.session.transaction_active()) || !gesture_.begin("Edit Curve Probe") ||
      !gesture_.check(editor_.images.edit_audio_fx(addresses(member), value, true))) return;
  if (finish) gesture_.commit();
  else { preview_(); }
}

void CurveProbeControls::show_menu(QPoint global) {
  const auto targets = this->targets();
  if (targets.empty()) return;
  QMenu menu(this);
  const auto action = [&](const QString& label, auto run, bool enabled = true) {
    auto* entry = menu.addAction(label);
    entry->setEnabled(enabled);
    connect(entry, &QAction::triggered, this, [this, run] { ui::run_field_menu_command(this, this, [this, run] { command(run()); }); });
  };
  const auto count = int(core::audio_probes(editor_.session.document(), targets.front().owner).size());
  action("Rename", [this, targets] {
    const auto* probe = core::audio_probe(editor_.session.document(), targets.front());
    const auto name = prompt_text(this, "Rename Curve Probe", "Name", QString::fromStdString(probe->name));
    return name ? editor_.images.rename_audio_probes(targets, name->toStdString()) : core::ActionResult{true, {}};
  });
  action("Duplicate", [this, targets] { ++position_; return editor_.images.duplicate_audio_probes(targets); });
  action("Move Up", [this, targets] { --position_; return editor_.images.reorder_audio_probes(targets, std::size_t(position_)); },
         position_ > 0);
  action("Move Down", [this, targets] { ++position_; return editor_.images.reorder_audio_probes(targets, std::size_t(position_)); },
         position_ + 1 < count);
  menu.addSeparator();
  action("Remove", [this, targets] { position_ = std::max(0, position_ - 1); return editor_.images.remove_audio_probes(targets); });
  menu.exec(global);
}

ObjectReferencePicker* CurveProbeControls::reference_row(const QString& label, bool beat) {
  auto* picker = new ObjectReferencePicker({[this, beat](std::optional<core::Uuid> object) {
        if (refreshing_) return;
        const auto& document = editor_.session.document();
        if (object && !(beat ? core::audio_probe_beat_source(document, *object) : core::audio_probe_curve(document, *object))) {
          error_(beat ? "Pick a sound or an audio clip with beat data" : "Pick a single curve, line or circle");
          return;
        }
        command(beat ? editor_.images.set_audio_beat_source(targets(), object) : editor_.images.set_audio_curve(targets(), object));
      },
      [this](const core::Uuid& id) { return QString::fromStdString(std::string(editor_.session.displayed_document().name_of(id))); },
      pick_, {}, {}}, settings_);
  picker->setObjectName(beat ? "curveProbeBeatSource" : "curveProbeCurve");
  picker->setLabels(label, beat ? QStringLiteral("This clip") : QStringLiteral("Pick a curve"),
                    beat ? QStringLiteral("Pick the sound or clip whose beats set the tempo, or drop it here")
                         : QStringLiteral("Pick the curve the clip's time runs along, or drop it here"),
                    beat ? QStringLiteral("Use this clip's beats") : QStringLiteral("Clear the curve"));
  auto* row = new QWidget(settings_);
  auto* layout = new QHBoxLayout(row);
  layout->setContentsMargins(0, 0, 0, 0); layout->setSpacing(5);
  auto* caption = new QLabel(label, row); caption->setBuddy(picker);
  layout->addWidget(caption); layout->addWidget(picker, 1);
  settings_layout_->addWidget(row);
  if (beat) beat_row_ = row;
  return picker;
}

void CurveProbeControls::number_row(const core::AudioFxNumberSpec& spec) {
  const auto member = std::string(spec.member);
  const double scale = percent(member) ? 100. : 1.;
  const auto label = QString::fromUtf8(spec.label.data(), qsizetype(spec.label.size()));
  auto* row = ui::make_numeric_field(label, spec.default_value * scale, {.object_name=QString("curveProbe_%1").arg(QString::fromStdString(member)),
      .minimum=spec.minimum * scale, .maximum=spec.maximum * scale, .decimals=2, .step=scale > 1 ? 1. : .1,
      .suffix=scale > 1 ? QStringLiteral(" %") : QString{}}, settings_);
  auto* field = row->editor();
  (void)bindings_.leading(editor_, field, {.animatable=true,
      .addresses=[this, member] { return addresses(member); }}, changed_, error_, this);
  connect(field, &QDoubleSpinBox::valueChanged, this, [this, member, scale](double value) { submit(member, value / scale, false); });
  connect(field, &QDoubleSpinBox::editingFinished, this, [this] { if (gesture_) gesture_.commit(); });
  field->setEditingCanceledCallback([this] { gesture_.cancel(); });
  settings_layout_->addWidget(row);
  refresh_.bind_sampled([this, field, member, scale] {
    show_component_numeric_mixed(*field, editor_.session.displayed_document(), addresses(member), scale);
  });
}

QComboBox* CurveProbeControls::mode_row(const QString& label, std::string_view member, std::span<const std::string_view> labels) {
  const auto name = std::string(member);
  auto* combo = new QComboBox(settings_);
  combo->setObjectName(QString("curveProbe_%1").arg(QString::fromStdString(name)));
  combo->setAccessibleName(label);
  combo->setPlaceholderText(QString(QChar(0x2014)));
  for (const auto text : labels) combo->addItem(QString::fromUtf8(text.data(), qsizetype(text.size())));
  (void)bindings_.leading(editor_, combo, {.animatable=true, .addresses=[this, name] { return addresses(name); }},
                          changed_, error_, this);
  connect(combo, qOverload<int>(&QComboBox::currentIndexChanged), this, [this, name](int index) {
    if (index >= 0) { submit(name, std::int64_t(index), true); refresh(); }
  });
  auto* row = new QWidget(settings_);
  auto* layout = new QHBoxLayout(row);
  layout->setContentsMargins(0, 0, 0, 0); layout->setSpacing(5);
  auto* caption = new QLabel(label, row); caption->setBuddy(combo);
  layout->addWidget(caption); layout->addWidget(combo, 1);
  settings_layout_->addWidget(row);
  refresh_.bind_sampled([this, combo, name] {
    std::optional<std::int64_t> common; bool mixed{};
    for (const auto& address : addresses(name)) {
      const auto binding = core::bind_authored_property(address.property);
      const auto value = binding.property ? binding.property->read(binding, editor_.session.displayed_document(), address.owner)
                                          : std::nullopt;
      if (!value) continue;
      const auto index = std::get<std::int64_t>(*value);
      if (common && *common != index) mixed = true;
      common = index;
    }
    const QSignalBlocker blocker(combo);
    combo->setProperty("vectoMixed", mixed);
    combo->setCurrentIndex(mixed || !common ? -1 : int(*common));
  });
  return combo;
}

void CurveProbeControls::build_settings() {
  while (auto* item = settings_layout_->takeAt(0)) { delete item->widget(); delete item; }
  bindings_ = {};
  beat_row_ = nullptr;
  diagnostic_ = nullptr;
  if (targets().empty()) return;
  auto* curve = reference_row("Curve", false);
  const auto numbers = core::audio_probe_numbers();
  const auto spec = [&](std::string_view member) {
    return *std::ranges::find(numbers, member, &core::AudioFxNumberSpec::member);
  };
  number_row(spec("start"));
  number_row(spec("end"));
  number_row(spec("offset"));
  mode_row("Direction", "direction", core::kAudioProbeDirectionLabels);
  number_row(spec("laps"));
  mode_row("Timing", "timing", core::kAudioProbeTimingLabels);
  mode_row("Laps per", "laps_per", core::kAudioProbeLapsPerLabels);
  auto* beat = reference_row("Beats", true);
  mode_row("Interpolation", "interpolation", core::kAudioProbeInterpolationLabels);
  diagnostic_ = new QLabel(settings_);
  diagnostic_->setObjectName("curveProbeDiagnostic");
  diagnostic_->setWordWrap(true);
  settings_layout_->addWidget(diagnostic_);
  refresh_.bind_sampled([this, curve, beat] {
    std::optional<std::optional<core::Uuid>> curve_value, beat_value;
    bool curve_mixed{}, beat_mixed{}, tempo{};
    for (const auto& target : targets()) {
      const auto* probe = core::audio_probe(editor_.session.displayed_document(), target);
      if (!probe) continue;
      if (curve_value && *curve_value != probe->curve) curve_mixed = true;
      if (beat_value && *beat_value != probe->beat_source) beat_mixed = true;
      curve_value = probe->curve; beat_value = probe->beat_source;
      tempo |= probe->timing == core::AudioProbeTiming::tempo;
    }
    curve->setReference(curve_value ? *curve_value : std::nullopt); curve->setMixed(curve_mixed);
    beat->setReference(beat_value ? *beat_value : std::nullopt); beat->setMixed(beat_mixed);
    if (beat_row_) beat_row_->setVisible(tempo);
    const auto all = targets();
    const auto status = all.empty() ? core::AudioProbeStatus{}
        : core::audio_probe_status(editor_.session.displayed_document(), all.front(), editor_.timeline.current_frame());
    diagnostic_->setText(QString::fromStdString(status.diagnostic));
    diagnostic_->setVisible(!status.diagnostic.empty());
  });
}

void CurveProbeControls::refresh() {
  if (gesture_ && editor_.session.transaction_active()) return;
  gesture_.release();
  refreshing_ = true;
  const auto clips = this->clips();
  const auto probes = clips.empty() ? std::span<const core::AudioCurveProbe>{}
                                    : core::audio_probes(editor_.session.document(), clips.front());
  position_ = probes.empty() ? 0 : std::clamp(position_, 0, int(probes.size()) - 1);
  {
    const QSignalBlocker blocker(list_);
    list_->clear();
    for (const auto& probe : probes) list_->addItem(QString::fromStdString(probe.name));
    if (!probes.empty()) list_->setCurrentRow(position_);
    // Sized to its rows (up to six), like the Audio FX stack; hidden while empty.
    const int rows = std::min<int>(int(probes.size()), 6);
    list_->setVisible(rows > 0);
    if (rows > 0) list_->setFixedHeight(rows * list_->sizeHintForRow(0) + 2 * list_->frameWidth() + 2);
  }
  add_->setEnabled(!clips.empty() && !editor_.session.transaction_active());
  std::vector<std::string> structure{std::to_string(position_)};
  for (const auto& target : targets()) { structure.push_back(target.owner.text()); structure.push_back(target.probe.text()); }
  if (!refresh_.update(editor_, {}, std::move(structure), true)) build_settings();
  bindings_.refresh();
  refreshing_ = false;
}
} // namespace vecto::ui::windows
