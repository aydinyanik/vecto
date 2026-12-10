#include "nan_cleanup_effect_controls.hpp"
#include "attribute_group_header.hpp"
#include "attribute_help.hpp"
#include "attribute_tooltips.hpp"
#include "mixed_value_widgets.hpp"
#include "property_reset.hpp"
#include "vecto/core/color_commands.hpp"
#include "vecto/core/effect_animation.hpp"
#include "vecto/core/effect_commands.hpp"
#include "vecto/core/evaluation_commands.hpp"
#include "vecto/core/image_defects.hpp"
#include <QtCore/QSignalBlocker>
#include <QtCore/QStringList>
#include <QtCore/QTimer>
#include <QtWidgets/QComboBox>
#include <QtWidgets/QHBoxLayout>
#include <QtWidgets/QLabel>
#include <QtWidgets/QPushButton>
#include <QtWidgets/QVBoxLayout>
#include <algorithm>

namespace vecto::ui::windows {
namespace {
QString text(std::string_view value) { return QString::fromUtf8(value.data(), qsizetype(value.size())); }
QString tooltip(std::string_view property) { return attribute_tooltip(QStringLiteral("effect.item.") + text(property)); }

QString frame_list(const std::vector<std::pair<std::int64_t, std::uint64_t>>& frames) {
  constexpr std::size_t kListed = 12;
  QStringList numbers;
  for (std::size_t i = 0; i < frames.size() && i < kListed; ++i) numbers << QString::number(frames[i].first);
  if (frames.size() > kListed) numbers << QStringLiteral("… %1 more").arg(frames.size() - kListed);
  return numbers.join(QStringLiteral(", "));
}
} // namespace

NanCleanupEffectControls::NanCleanupEffectControls(core::EditorServices& editor, SelectionProvider selected,
    std::function<void()> changed, std::function<void()> previewed, std::function<void(QString)> failed, QWidget* parent)
    : QWidget(parent), editor_(editor), selected_(std::move(selected)), changed_(std::move(changed)),
      previewed_(std::move(previewed)), failed_(std::move(failed)) {
  setObjectName("NanCleanupEffectControls");
  setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Maximum);
  auto* layout = new QVBoxLayout(this);
  layout->setContentsMargins(0, 0, 0, 0);
  layout->setSpacing(5);
  layout->setAlignment(Qt::AlignTop);
  layout->addWidget(new AttributeGroupTitle(QStringLiteral("Repair"), this));

  auto* method = new QComboBox(this);
  method->setObjectName("nan_cleanup.method");
  method->setAccessibleName(QStringLiteral("NaN Cleanup Method"));
  method->setPlaceholderText(QString(QChar(0x2014)));
  for (const auto label : core::nan_cleanup_method_labels) method->addItem(text(label));
  method->setToolTip(tooltip("nan_cleanup.method"));
  bindings_.leading(editor_, method, {.animatable = true, .addresses = [this] { return addresses("nan_cleanup.method"); },
      .property = "nan_cleanup.method"}, [this] { refresh(); changed_(); }, failed_, this);
  updates_.push_back([method](const Entries& entries) {
    const auto first = entries.front().settings.method;
    const bool mixed = std::ranges::any_of(entries, [&](const auto& t) { return t.settings.method != first; });
    const QSignalBlocker blocker(method);
    method->setProperty("vectoMixed", mixed);
    method->setCurrentIndex(mixed ? -1 : int(first));
  });
  const auto set_method = [this](core::NanCleanupMethod value) {
    core::NanCleanupPatch patch;
    patch.method = value;
    apply(patch);
  };
  connect(method, qOverload<int>(&QComboBox::currentIndexChanged), this, [set_method](int value) {
    if (value >= 0) set_method(static_cast<core::NanCleanupMethod>(value));
  });
  bind_property_default(method, core::NanCleanupSettings{}.method, set_method);
  auto* method_row = new QWidget(this);
  auto* method_layout = new QHBoxLayout(method_row);
  method_layout->setContentsMargins(0, 0, 0, 0);
  method_layout->setSpacing(5);
  auto* caption = new QLabel(QStringLiteral("Method"), method_row);
  caption->setBuddy(method);
  method_layout->addWidget(caption);
  method_layout->addWidget(method, 1);
  layout->addWidget(method_row);

  color_ = new CompactAppearanceColorControl("Color", false,
      {[this] { return begin(); }, [this](core::Color value) { preview_color(value); },
       [this] { gesture_.commit(); }, [this] { gesture_.cancel(); }, {}, {}},
      this, core::NanCleanupSettings{}.color, true);
  color_->setObjectName("nan_cleanup.color");
  color_->setToolTip(tooltip("nan_cleanup.color"));
  color_->configureAnimation(editor_, [this] { return addresses("nan_cleanup.color"); },
      [this] { refresh(); changed_(); }, failed_);
  color_->setPickerSamplingCallbacks([this] { picker_sample_.begin(editor_, addresses("nan_cleanup.color")); }, [this] {
    const auto result = picker_sample_.preview(editor_, 0.0);
    picker_sample_.clear();
    if (gesture_.check(result)) previewed_();
  });
  color_->setSamplePreview([this](core::Color value) { preview_color(value, true); });
  updates_.push_back([this](const Entries& entries) {
    const auto first = entries.front().settings.color;
    color_->setColor(first);
    color_->setMixedColor(std::ranges::any_of(entries, [&](const auto& t) { return t.settings.color != first; }));
    color_->setVisible(std::ranges::any_of(entries, [](const auto& t) {
      return t.settings.method == core::NanCleanupMethod::color;
    }));
  });
  layout->addWidget(color_);

  // A view aid, not authored animation: renders never show it.
  highlight_ = new MixedStateCheckBox(QStringLiteral("Highlight"), this, false);
  highlight_->setObjectName("nan_cleanup.highlight");
  highlight_->setAccessibleName(QStringLiteral("NaN Cleanup Highlight"));
  bind_attribute_help(highlight_, QStringLiteral("effect.item.nan_cleanup.highlight"));
  updates_.push_back([this](const Entries& entries) {
    const bool first = entries.front().settings.highlight;
    const bool mixed = std::ranges::any_of(entries, [&](const auto& t) { return t.settings.highlight != first; });
    const QSignalBlocker blocker(highlight_);
    highlight_->setCheckState(mixed ? Qt::PartiallyChecked : first ? Qt::Checked : Qt::Unchecked);
  });
  const auto set_highlight = [this](bool value) {
    core::NanCleanupPatch patch;
    patch.highlight = value;
    apply(patch);
  };
  bind_property_default(highlight_, false, set_highlight);
  connect(highlight_, &QCheckBox::clicked, this, set_highlight);
  layout->addWidget(highlight_);

  layout->addWidget(new AttributeGroupTitle(QStringLiteral("Defects"), this));
  status_ = new QLabel(this);
  status_->setObjectName(QStringLiteral("NanCleanupStatus"));
  status_->setWordWrap(true);
  status_->setTextInteractionFlags(Qt::TextSelectableByMouse);
  bind_attribute_help(status_, QStringLiteral("NanCleanupStatus"));
  layout->addWidget(status_);
  scan_ = new QPushButton(QStringLiteral("Scan Frames"), this);
  scan_->setObjectName(QStringLiteral("NanCleanupScan"));
  bind_attribute_help(scan_, QStringLiteral("NanCleanupScan"));
  connect(scan_, &QPushButton::clicked, this, [this] {
    if (scan_running_) stop_scan();
    else start_scan();
  });
  layout->addWidget(scan_);
  scan_timer_ = new QTimer(this);
  scan_timer_->setInterval(250);
  connect(scan_timer_, &QTimer::timeout, this, [this] {
    refresh_status();
    if (scan_running_) return;
    scan_timer_->stop();
    if (scan_failed_) failed_(QStringLiteral("Scan Frames stopped: a frame of the sequence could not be read."));
    changed_();
  });
  hide();
}

NanCleanupEffectControls::~NanCleanupEffectControls() {
  destroying_ = true;
  stop_scan();
  color_->cancelEditing();
  if (gesture_ && editor_.session.transaction_active()) (void)editor_.session.cancel_transaction();
}

bool NanCleanupEffectControls::gestureActive() const { return static_cast<bool>(gesture_); }

void NanCleanupEffectControls::setEffect(const core::EffectEntry* effect) {
  if (gestureActive() && editor_.session.transaction_active()) return;
  active_ = effect && effect->type == core::EffectType::nan_cleanup;
  setVisible(active_);
  if (active_) refresh();
}

auto NanCleanupEffectControls::targets() const -> Entries {
  Entries result;
  for (const auto& t : gesture_ ? gesture_.effects() : selected_(core::EffectType::nan_cleanup)) {
    if (std::ranges::any_of(result, [&](const auto& value) { return value.selection == t; })) continue;
    const auto* entries = editor_.session.displayed_document().effects.effect_entries(t.definition, t.effect);
    if (!entries) continue;
    const auto found = std::ranges::find(*entries, t.effect, &core::EffectEntry::id);
    if (found != entries->end() && found->type == core::EffectType::nan_cleanup) result.push_back({t, found->nan_cleanup});
  }
  return result;
}

std::vector<core::AnimationPropertyAddress> NanCleanupEffectControls::addresses(std::string_view property) const {
  std::vector<core::AnimationPropertyAddress> result;
  for (const auto& t : targets())
    result.push_back({t.selection.definition, core::effect_animation_property(t.selection.effect, property)});
  return result;
}

std::optional<core::Uuid> NanCleanupEffectControls::owner() const {
  const auto entries = targets();
  if (entries.empty()) return std::nullopt;
  const auto& effect = entries.front().selection.effect;
  for (const auto& item : editor_.evaluation.evaluator().scene().items) {
    if (!item.image_pixels && !item.image_plate) continue;
    for (const auto& style : item.style_program)
      for (const auto& fx : style.effects)
        if (fx.effect == effect) return item.owner;
  }
  return std::nullopt;
}

bool NanCleanupEffectControls::begin() {
  if (gesture_.stale()) gesture_.release();
  return gesture_.begin_effects("Edit NaN Cleanup", [this]() -> const Entries& { return gesture_start_ = targets(); });
}

void NanCleanupEffectControls::apply(const core::NanCleanupPatch& patch) {
  if (refreshing_) return;
  if (gesture_) gesture_.commit();
  core::EffectProperties properties;
  properties.nan_cleanup = patch;
  if (begin() && gesture_.check(editor_.effects.set_effect_properties(gesture_.effects(), properties))) gesture_.commit();
}

void NanCleanupEffectControls::preview_color(core::Color color, bool rgb_only) {
  if (!begin()) return;
  std::vector<core::AnimationSample> samples;
  for (const auto& t : targets()) {
    auto value = color;
    if (rgb_only) value.alpha = t.settings.color.alpha;
    samples.push_back({{}, t.selection.definition, core::effect_animation_property(t.selection.effect, "nan_cleanup.color"), value});
  }
  if (gesture_.check(editor_.colors.edit_color_values(samples, "Edit NaN Cleanup Color"))) previewed_();
}

void NanCleanupEffectControls::finish(const core::ActionResult& result) {
  if (destroying_) return;
  refresh();
  if (!result.ok) failed_(QString::fromStdString(result.message));
  else changed_();
}

void NanCleanupEffectControls::refresh_values() {
  if (gestureActive()) return;
  const auto entries = targets();
  if (entries.empty()) return;
  for (const auto& update : updates_) update(entries);
  bindings_.refresh();
  refresh_status();
}

// What the decoder found in the owner's frames: this frame, the defective frames, and how
// many sequence frames Scan Frames would still check.
void NanCleanupEffectControls::refresh_status() {
  const auto id = owner();
  const auto defects = id ? editor_.evaluation.image_defects(*id) : std::nullopt;
  const auto* image = id ? editor_.session.document().raster.find_image(*id) : nullptr;
  const bool sequence = image && image->video && image->video->editorial && image->video->editorial->sequence;
  QStringList lines;
  if (!id || !image) {
    lines << QStringLiteral("Counts show for image and image sequence layers.");
  } else {
    const auto current = defects ? defects->current : 0;
    lines << (current ? QStringLiteral("This frame: %1 NaN/Inf pixels").arg(current) : QStringLiteral("This frame: clean"));
    if (sequence && defects && !defects->frames.empty())
      lines << QStringLiteral("Defective frames: %1").arg(frame_list(defects->frames));
    if (sequence && defects && defects->unchecked)
      lines << QStringLiteral("%1 frames not checked yet").arg(defects->unchecked);
    else if (sequence && defects && defects->frames.empty())
      lines << QStringLiteral("All frames checked: no defects");
  }
  if (scan_running_)
    lines << QStringLiteral("Scanning frame %1 of %2…").arg(scan_done_.load()).arg(scan_total_.load());
  status_->setText(lines.join(QLatin1Char('\n')));
  scan_->setText(scan_running_ ? QStringLiteral("Stop Scan") : QStringLiteral("Scan Frames"));
  scan_->setEnabled(scan_running_ || (sequence && defects && defects->unchecked));
}

void NanCleanupEffectControls::refresh() {
  if (!active_ || gestureActive()) return;
  refreshing_ = true;
  std::vector<std::string> structure;
  for (const auto& t : targets()) {
    structure.push_back(t.selection.definition.text());
    structure.push_back(t.selection.effect.text());
  }
  if (!refresh_.update(editor_, {}, std::move(structure), true)) refresh_.bind_sampled([this] { refresh_values(); });
  refreshing_ = false;
}

void NanCleanupEffectControls::start_scan() {
  const auto id = owner();
  const auto* image = id ? editor_.session.document().raster.find_image(*id) : nullptr;
  if (!image || scan_running_) return;
  stop_scan();
  scan_done_ = 0;
  scan_total_ = 0;
  scan_failed_ = false;
  scan_running_ = true;
  // The thread keeps its own copy: the document may change while it decodes.
  scan_thread_ = std::jthread([this, image = *image](std::stop_token stop) {
    try {
      (void)core::scan_image_defects(image, stop, [this](std::size_t done, std::size_t total) {
        scan_done_ = done;
        scan_total_ = total;
      });
    } catch (const std::exception&) {
      scan_failed_ = true;
    }
    scan_running_ = false;
  });
  scan_timer_->start();
  refresh_status();
}

void NanCleanupEffectControls::stop_scan() {
  if (!scan_thread_.joinable()) return;
  scan_thread_.request_stop();
  scan_thread_.join();
}
} // namespace vecto::ui::windows
