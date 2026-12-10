#include "color_panel.hpp"
#include "vecto/core/appearance_commands.hpp"

#include "appearance_color_edit_session.hpp"
#include "color_field_picker.hpp"
#include "color_picker_support.hpp"
#include "compact_appearance_color_control.hpp"
#include "swatch_chip_grid.hpp"
#include "swatches_panel.hpp"
#include "../system_cursor.hpp"
#include "../numeric_field.hpp"
#include "ui_theme.hpp"
#include "vecto/application/color_picker.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/session_commands.hpp"

#include <QtCore/QSettings>
#include <QtGui/QMouseEvent>
#include <QtWidgets/QComboBox>
#include <QtWidgets/QHBoxLayout>
#include <QtWidgets/QLabel>
#include <QtWidgets/QScrollArea>
#include <QtWidgets/QStackedWidget>
#include <QtWidgets/QTabBar>
#include <QtWidgets/QToolButton>
#include <QtWidgets/QVBoxLayout>

#include <algorithm>
#include <initializer_list>
#include <map>
#include <utility>

namespace vecto::ui::windows {
namespace {

const core::AppearanceEntry* entry_of(const core::Document& document,
                                      const core::AppearanceEntrySelection& selection) {
  const auto* entries = document.appearance.appearance_entries(selection.target);
  if (!entries) return nullptr;
  const auto found = std::ranges::find(*entries, selection.entry, &core::AppearanceEntry::id);
  return found == entries->end() ? nullptr : &*found;
}

QString wheel_label(application::ColorWheelKind kind) {
  const auto name = application::color_wheel_name(kind);
  return QString::fromUtf8(name.data(), static_cast<qsizetype>(name.size()));
}

}  // namespace

ColorPanel::ColorPanel(core::EditorServices& editor, SwatchesPanel& swatches, Callbacks callbacks, QWidget* parent)
  : QWidget(parent), editor_(editor), swatches_(swatches), callbacks_(std::move(callbacks)) {
  setObjectName(QStringLiteral("ColorPanel"));
  loadOptions();
  const auto changed = [this] { if (callbacks_.changed) callbacks_.changed(); };
  const auto failed = [this](QString message) { if (callbacks_.failed) callbacks_.failed(std::move(message)); };
  const auto make_session = [&](bool stroke) {
    return std::make_unique<AppearanceColorEditSession>(
        editor_, [this, stroke] { return callbacks_.targets ? callbacks_.targets(stroke)
                                                            : std::vector<core::AppearanceEntrySelection>{}; },
        [this](const core::ActionResult& result) { report(result); },
        [this] { if (callbacks_.preview) callbacks_.preview(); },
        changed, failed);
  };
  fill_session_ = make_session(false);
  stroke_session_ = make_session(true);

  // Constrained docks scroll rather than squash; the tabs keep the page short.
  auto* outer = new QVBoxLayout(this);
  outer->setContentsMargins(0, 0, 0, 0);
  auto* scroll = new QScrollArea(this);
  scroll->setObjectName(QStringLiteral("ColorPanelScroll"));
  scroll->setWidgetResizable(true);
  scroll->setFrameShape(QFrame::NoFrame);
  scroll->setStyleSheet(standard_scrollbar_theme());
  outer->addWidget(scroll);
  auto* content = new QWidget(scroll);
  content->setObjectName(QStringLiteral("ColorPanelContent"));
  content->setMinimumWidth(240);
  scroll->setWidget(content);
  auto* layout = new QVBoxLayout(content);
  layout->setContentsMargins(6, 6, 6, 6);
  layout->setSpacing(6);

  // The full role/value control selects the target; an orange outline marks it.
  auto* row = new QHBoxLayout;
  row->setSpacing(3);
  layout->addLayout(row);
  const auto target_row = [&](bool stroke) {
    auto& session = stroke ? *stroke_session_ : *fill_session_;
    auto* control = new CompactAppearanceColorControl(
        stroke ? QStringLiteral("Stroke") : QStringLiteral("Fill"), stroke,
        {[&session] { return session.begin(); }, [&session](core::Color color) { session.preview(color); },
         [&session] { session.commit(); }, [&session] { session.cancel(); }, {}, {}},
        content, {76, 141, 255, 255}, true);
    control->setObjectName(stroke ? QStringLiteral("ColorPanelStrokeColor") : QStringLiteral("ColorPanelFillColor"));
    control->setTargetSelection([this, stroke] { if (stroke != strokeActive()) setStrokeActive(stroke); });
    // A gradient swatch opens the Gradient page; its target was selected above.
    control->setGradientEditor([this] { showPage(Page::gradient); });
    control->configureAnimation(editor_, [&session] { return session.animationAddresses(); }, changed, failed);
    row->addWidget(control, 1);
    (stroke ? stroke_ : fill_) = control;
  };
  target_row(false);
  target_row(true);
  auto* stroke_row = row;
  swap_ = new QToolButton(content);
  swap_->setObjectName(QStringLiteral("ColorPanelSwap"));
  swap_->setText(QStringLiteral("⇄"));
  swap_->setToolTip(QStringLiteral("Swap Fill and Stroke colors"));
  swap_->setAccessibleName(swap_->toolTip());
  swap_->setFixedSize(24, 34);
  stroke_row->addWidget(swap_);
  connect(swap_, &QToolButton::clicked, this, [this] { swapFillStroke(); });

  // Before / after: clicking Before restores the color the targets had when selected.
  auto* compare = new QHBoxLayout;
  compare->setSpacing(5);
  before_ = new ColorPreview(content);
  before_->setObjectName(QStringLiteral("ColorPanelBefore"));
  before_->setToolTip(QStringLiteral("Color when these targets were selected · click to restore it"));
  before_->setAccessibleName(QStringLiteral("Restore the Before color"));
  before_->setFixedHeight(24);
  before_->setCornerRadius(3);
  before_->setCursor(system_cursor(Qt::PointingHandCursor));
  before_->installEventFilter(this);
  after_ = new ColorPreview(content);
  after_->setObjectName(QStringLiteral("ColorPanelAfter"));
  after_->setToolTip(QStringLiteral("Current color"));
  after_->setFixedHeight(24);
  after_->setCornerRadius(3);
  compare->addWidget(before_, 1);
  compare->addWidget(after_, 1);
  layout->addLayout(compare);
  readout_ = new QLabel(content);
  readout_->setObjectName(QStringLiteral("ColorPanelReadout"));
  readout_->setTextInteractionFlags(Qt::TextSelectableByMouse);
  layout->addWidget(readout_);

  // Pages: the shared attribute tab bar over a stacked page (as in Cloner).
  tabs_ = new QTabBar(content);
  tabs_->setObjectName(QStringLiteral("ColorPanelTabBar"));
  tabs_->setDrawBase(false);
  tabs_->setExpanding(false);
  tabs_->setAccessibleName(QStringLiteral("Color panel pages"));
  for (const auto* name : {"Picker", "Gradient", "Recolor", "Print"}) tabs_->addTab(QString::fromLatin1(name));
  layout->addWidget(tabs_);
  pages_ = new QStackedWidget(content);
  pages_->setObjectName(QStringLiteral("ColorPanelPages"));
  layout->addWidget(pages_);
  connect(tabs_, &QTabBar::currentChanged, this, [this](int index) {
    pages_->setCurrentIndex(index);
    // Harmonies stay beside the Picker, Gradient and Recolor pages.
    if (harmony_block_) harmony_block_->setVisible(index != static_cast<int>(Page::print));
    QSettings().setValue(QStringLiteral("colorPanel/page"), index);
    refresh();
  });

  // Picker page.
  auto* picker_page = new QWidget(pages_);
  auto* picker_layout = new QVBoxLayout(picker_page);
  picker_layout->setContentsMargins(0, 4, 0, 0);
  picker_layout->setSpacing(6);
  wheel_kind_combo_ = new QComboBox(picker_page);
  wheel_kind_combo_->setObjectName(QStringLiteral("ColorPanelPickerModel"));
  wheel_kind_combo_->setAccessibleName(QStringLiteral("Picker model"));
  wheel_kind_combo_->setToolTip(QStringLiteral(
      "OKHSV: perceptual hue and saturation, every point displayable · HSB: device · RYB: painter's hue wheel"));
  for (const auto kind : application::kColorWheelKinds) wheel_kind_combo_->addItem(wheel_label(kind), static_cast<int>(kind));
  wheel_kind_combo_->setCurrentIndex(wheel_kind_combo_->findData(static_cast<int>(wheel_kind_)));
  connect(wheel_kind_combo_, &QComboBox::activated, this, [this](int index) {
    setWheelKind(static_cast<application::ColorWheelKind>(wheel_kind_combo_->itemData(index).toInt()));
  });
  picker_layout->addWidget(wheel_kind_combo_);
  picker_ = new ColorFieldPicker({
      [this] { return beginPickerEdit(); },
      [this](core::Color color) { previewPickerEdit(color); },
      [this] { commitPickerEdit(); },
      [this] { cancelPickerEdit(); },
      [this](int index, double hue) { harmonyDragged(index, hue); }}, picker_page);
  picker_->setWheel(wheel_kind_);
  picker_layout->addWidget(picker_);
  recent_ = new SwatchChipGrid({
      .hovered = [this](int index) {
        const auto& chips = recent_->chips();
        swatches_.previewPaletteChip(index >= 0 && index < static_cast<int>(chips.size())
                                         ? &chips[static_cast<std::size_t>(index)] : nullptr);
      },
      .clicked = [this](int index, Qt::KeyboardModifiers modifiers) {
        const auto& chips = recent_->chips();
        if (index >= 0 && index < static_cast<int>(chips.size()))
          (void)swatches_.applyPaletteChip(chips[static_cast<std::size_t>(index)], modifiers.testFlag(Qt::AltModifier));
      },
      .activated = {}, .context = {}, .dropped = {}}, false, picker_page);
  recent_->setObjectName(QStringLiteral("ColorPanelRecent"));
  recent_->setFlush(true);
  recent_->setToolTip(QStringLiteral("Recent colors · click to apply (Alt: other target)"));
  picker_layout->addWidget(recent_);
  picker_layout->addStretch(1);
  pages_->addWidget(picker_page);
  pages_->addWidget(buildGradient());
  auto* recolor_page = new QWidget(pages_);
  auto* recolor_layout = new QVBoxLayout(recolor_page);
  recolor_layout->setContentsMargins(0, 4, 0, 0);
  recolor_layout->setSpacing(6);
  buildRecolor(*recolor_layout);
  recolor_layout->addStretch(1);
  pages_->addWidget(recolor_page);
  pages_->addWidget(buildProduction());
  harmony_block_ = buildHarmony();
  layout->addWidget(harmony_block_);
  layout->addStretch(1);
  const int page = std::clamp(QSettings().value(QStringLiteral("colorPanel/page"), 0).toInt(), 0, pages_->count() - 1);
  tabs_->setCurrentIndex(page);
  pages_->setCurrentIndex(page);
  harmony_block_->setVisible(page != static_cast<int>(Page::print));
  setStrokeActive(strokeActive());
}

ColorPanel::~ColorPanel() {
  if ((gradient_color_edit_ || recolor_active_) && editor_.session.transaction_active()) (void)editor_.session.cancel_transaction();
  if (fill_) fill_->cancelEditing();
  if (stroke_) stroke_->cancelEditing();
}

void ColorPanel::showPage(Page page) { tabs_->setCurrentIndex(static_cast<int>(page)); }

void ColorPanel::loadOptions() {
  QSettings settings;
  const int wheel = settings.value(QStringLiteral("colorPanel/wheel"), 0).toInt();
  if (wheel >= 0 && wheel < static_cast<int>(application::kColorWheelKinds.size()))
    wheel_kind_ = static_cast<application::ColorWheelKind>(wheel);
  const int rule = settings.value(QStringLiteral("colorPanel/harmony"), 0).toInt();
  if (rule >= 0 && rule < static_cast<int>(application::kHarmonyRules.size()))
    rule_ = static_cast<application::HarmonyRule>(rule);
  spread_ = std::clamp(settings.value(QStringLiteral("colorPanel/spread"), 30.0).toDouble(), 1.0, 89.0);
  const int style = settings.value(QStringLiteral("colorPanel/harmonyStyle"), 1).toInt();
  harmony_style_ = style == 0 ? application::HarmonyStyle::faithful : application::HarmonyStyle::vibrant;
}

void ColorPanel::storeOptions() const {
  QSettings settings;
  settings.setValue(QStringLiteral("colorPanel/wheel"), static_cast<int>(wheel_kind_));
  settings.setValue(QStringLiteral("colorPanel/harmony"), static_cast<int>(rule_));
  settings.setValue(QStringLiteral("colorPanel/spread"), spread_);
  settings.setValue(QStringLiteral("colorPanel/harmonyStyle"), static_cast<int>(harmony_style_));
}

bool ColorPanel::strokeActive() const {
  const bool stroke = callbacks_.stroke_active && callbacks_.stroke_active();
  // A selection without the requested kind edits the kind it has (e.g. Stroke was
  // last active but the rectangle has only a Fill), instead of a dead picker.
  if (callbacks_.targets && callbacks_.targets(stroke).empty() && !callbacks_.targets(!stroke).empty())
    return !stroke;
  return stroke;
}

bool ColorPanel::inkActive() const {
  return callbacks_.ink_active && callbacks_.ink_color && callbacks_.set_ink && callbacks_.ink_active();
}

void ColorPanel::setStrokeActive(bool stroke) {
  finishGradientColorEdit(false);
  if (callbacks_.set_stroke_active && stroke != strokeActive()) callbacks_.set_stroke_active(stroke);
  before_color_.reset();
  before_targets_.clear();
  refresh();
}

void ColorPanel::setWheelKind(application::ColorWheelKind kind) {
  wheel_kind_ = kind;
  wheel_kind_combo_->setCurrentIndex(wheel_kind_combo_->findData(static_cast<int>(kind)));
  picker_->setWheel(kind);
  storeOptions();
  refreshHarmony();
}

core::ColorProfile ColorPanel::gamut() const { return document_color_profile(*this); }

ColorPanel::TargetState ColorPanel::targetState(bool stroke) const {
  TargetState state;
  if (!callbacks_.targets) return state;
  const auto& document = editor_.session.displayed_document();
  for (const auto& selection : callbacks_.targets(stroke)) {
    const auto* entry = entry_of(document, selection);
    if (!entry) continue;
    state.exists = true;
    state.enabled = state.enabled || entry->enabled;
    if (!state.color) state.color = entry->color;
    else if (*state.color != entry->color) state.mixed = true;
  }
  return state;
}

AppearanceGradientDisplay ColorPanel::gradientDisplay(bool stroke) const {
  if (!callbacks_.targets) return {};
  const auto& document = editor_.session.displayed_document();
  for (const auto& selection : callbacks_.targets(stroke))
    if (const auto* entry = entry_of(document, selection))
      return appearance_gradient_display(editor_, selection.target.id, entry);
  return {};
}

bool ColorPanel::eventFilter(QObject* watched, QEvent* event) {
  if ((watched == gradient_hue_ || watched == gradient_saturation_) && event->type() == QEvent::Hide)
    finishGradientColorEdit(false);
  // Clicking Before restores it (one undo step through the normal edit path).
  if (watched == before_ && event->type() == QEvent::MouseButtonRelease &&
      static_cast<QMouseEvent*>(event)->button() == Qt::LeftButton && before_color_ &&
      before_->rect().contains(static_cast<QMouseEvent*>(event)->position().toPoint())) {
    applyColor(*before_color_);
    return true;
  }
  return QWidget::eventFilter(watched, event);
}

void ColorPanel::showEvent(QShowEvent* event) {
  QWidget::showEvent(event);
  refresh();
}

std::vector<core::AppearanceEntrySelection> ColorPanel::currentTargets() const {
  return callbacks_.targets ? callbacks_.targets(strokeActive()) : std::vector<core::AppearanceEntrySelection>{};
}

void ColorPanel::showReference(core::Color color, QString label) {
  reference_ = Reference{color, color, std::move(label), currentTargets()};
  showPage(Page::picker);
  refresh();
}

void ColorPanel::refresh() {
  if (!isVisible() || refreshing_) return;
  // A reference lasts until the selection (or the active Fill/Stroke) changes.
  if (reference_ && currentTargets() != reference_->targets) reference_.reset();
  refreshing_ = true;
  // While painting the panel edits the brush color, so the Fill/Stroke row steps aside.
  const bool ink = inkActive();
  for (QWidget* widget : std::initializer_list<QWidget*>{fill_, stroke_, swap_}) widget->setVisible(!ink);
  // Keep the outlined target in sync with the toolbar's last active Fill/Stroke.
  const bool stroke = strokeActive();
  fill_->setTargetActive(!stroke);
  stroke_->setTargetActive(stroke);
  for (const bool kind : {false, true}) {
    auto* control = kind ? stroke_ : fill_;
    const auto state = targetState(kind);
    control->setEntryState(state.exists, state.enabled);
    control->setMixedColor(state.mixed);
    if (state.color) control->setColor(*state.color);
    control->setEnabled(state.exists);
    auto gradient = gradientDisplay(kind);
    control->setGradient(std::move(gradient.stops), std::move(gradient.label), gradient.interpolation,
                         gradient.longest_hue_route);
  }
  refreshGradient();
  refreshPicker();
  refreshRecent();
  refreshHarmony();
  refreshRecolor();
  refreshProduction();
  refreshing_ = false;
}

std::optional<core::Color> ColorPanel::activeColor() const {
  if (reference_) return reference_->color;
  if (inkActive()) return callbacks_.ink_color();
  if (const auto target = gradientTarget()) return selectedStopColor(*target);
  const auto state = targetState(strokeActive());
  return state.mixed ? std::nullopt : state.color;
}

void ColorPanel::refreshPicker() {
  if (reference_) {
    picker_->setGamut(gamut());
    picker_->setEnabled(true);
    picker_->setMixed(false);
    if (!picker_->dragging()) picker_->setColor(reference_->color);
    for (auto* preview : {before_, after_}) {
      preview->setEmpty(false);
      preview->setMixedColor(false);
    }
    before_->setColor(reference_->start);
    after_->setColor(reference_->color);
    const auto hex = QString::fromStdString(core::color_hex(reference_->color));
    // A swatch named by its own hex value shows the value once.
    const bool named = !reference_->label.isEmpty() && reference_->label.compare(hex, Qt::CaseInsensitive) != 0;
    readout_->setText(QStringLiteral("Reference%1 · %2 · not applied")
        .arg(named ? QStringLiteral(" ") + reference_->label : QString{}, hex));
    return;
  }
  if (inkActive()) {
    refreshInk();
    return;
  }
  const bool left_ink = std::exchange(ink_shown_, false);
  before_->setToolTip(QStringLiteral("Color when these targets were selected · click to restore it"));
  const bool stroke = strokeActive();
  auto state = targetState(stroke);
  if (const auto target = gradientTarget()) {
    // Gradient mode: the picker, Before/After and readout follow the selected key.
    state.color = selectedStopColor(*target);
    state.mixed = false;
  }
  picker_->setGamut(gamut());
  picker_->setEnabled(state.exists);
  picker_->setMixed(state.mixed);
  if (state.color) picker_->setColor(*state.color);
  // Before tracks the target set; it resets when the selection changes.
  auto current = callbacks_.targets ? callbacks_.targets(stroke) : std::vector<core::AppearanceEntrySelection>{};
  if ((left_ink || current != before_targets_) && !picker_->dragging()) {
    before_targets_ = std::move(current);
    before_color_ = state.mixed ? std::nullopt : state.color;
  }
  before_->setEmpty(!state.exists);
  before_->setMixedColor(state.exists && !before_color_);
  if (before_color_) before_->setColor(*before_color_);
  after_->setEmpty(!state.exists);
  after_->setMixedColor(state.exists && (state.mixed || !state.color));
  if (state.color) after_->setColor(*state.color);
  swap_->setEnabled(targetState(false).exists && targetState(true).exists);
  if (!state.exists) readout_->setText(QStringLiteral("Select objects to edit their colors"));
  else if (state.mixed) readout_->setText(QStringLiteral("Mixed colors"));
  else if (state.color)
    readout_->setText(QString::fromStdString(application::color_model_css(*state.color, application::ColorModel::oklch)) +
                      QStringLiteral("   ") + QString::fromStdString(core::color_hex(*state.color)));
}

// Painting tools: the picker shows the brush color; Before is the color the brush
// had when the painting tool was chosen.
void ColorPanel::refreshInk() {
  const auto color = callbacks_.ink_color();
  if (!ink_shown_) {
    ink_shown_ = true;
    before_color_ = color;
    before_targets_.clear();
  }
  picker_->setGamut(gamut());
  picker_->setEnabled(true);
  picker_->setMixed(false);
  if (!picker_->dragging()) picker_->setColor(color);
  for (auto* preview : {before_, after_}) {
    preview->setEmpty(false);
    preview->setMixedColor(false);
  }
  before_->setColor(before_color_.value_or(color));
  before_->setToolTip(QStringLiteral("Brush color when the painting tool was chosen · click to restore it"));
  after_->setColor(color);
  readout_->setText(QStringLiteral("Brush   ") +
                    QString::fromStdString(application::color_model_css(color, application::ColorModel::oklch)) +
                    QStringLiteral("   ") + QString::fromStdString(core::color_hex(color)));
}

void ColorPanel::refreshRecent() {
  std::vector<SwatchChip> chips;
  for (const auto& color : editor_.session.document().swatches.swatches().recent) {
    SwatchChip chip;
    chip.source = SwatchChip::Source::recent;
    chip.color = color;
    chip.name = QString::fromStdString(core::color_hex(color));
    chips.push_back(std::move(chip));
  }
  recent_->setVisible(!chips.empty());
  if (chips != recent_->chips()) recent_->setChips(std::move(chips), false, false);
}

void ColorPanel::applyColor(core::Color color) {
  if (!beginPickerEdit()) return;
  previewPickerEdit(color);
  commitPickerEdit();
}

void ColorPanel::swapFillStroke() {
  if (!callbacks_.targets || editor_.session.transaction_active()) return;
  const auto& document = editor_.session.document();
  std::map<std::string, std::pair<std::optional<core::AppearanceEntrySelection>,
                                  std::optional<core::AppearanceEntrySelection>>> owners;
  for (const bool stroke : {false, true})
    for (const auto& selection : callbacks_.targets(stroke)) {
      const auto* entry = entry_of(document, selection);
      const auto wanted = stroke ? core::AppearanceEntryKind::stroke : core::AppearanceEntryKind::fill;
      if (!entry || entry->kind != wanted) continue;
      auto& slot = owners[selection.target.id.text()];
      (stroke ? slot.second : slot.first) = selection;
    }
  auto result = editor_.session.begin_transaction("Swap Fill and Stroke Colors");
  if (!result.ok) { report(result); return; }
  bool any{};
  for (const auto& [owner, pair] : owners) {
    if (!pair.first || !pair.second) continue;
    const auto* fill = entry_of(document, *pair.first);
    const auto* stroke = entry_of(document, *pair.second);
    if (!fill || !stroke) continue;
    const auto fill_color = fill->color, stroke_color = stroke->color;
    core::AppearanceProperties to_fill; to_fill.color = stroke_color;
    core::AppearanceProperties to_stroke; to_stroke.color = fill_color;
    result = editor_.appearance.set_appearance_properties({*pair.first}, to_fill);
    if (result.ok) result = editor_.appearance.set_appearance_properties({*pair.second}, to_stroke);
    if (!result.ok) break;
    any = true;
  }
  if (!result.ok || !any) {
    (void)editor_.session.cancel_transaction();
    if (!result.ok) report(result);
    return;
  }
  report(editor_.session.commit_transaction());
}

void ColorPanel::report(const core::ActionResult& result) {
  if (!result.ok && callbacks_.failed) callbacks_.failed(QString::fromStdString(result.message));
  if (callbacks_.changed) callbacks_.changed();
}

}  // namespace vecto::ui::windows
