#include "halftone_effect_controls.hpp"
#include "attribute_group_header.hpp"
#include "attribute_help.hpp"
#include "attribute_tooltips.hpp"
#include "font_family_popup.hpp"
#include "halftone_shape_set_controls.hpp"
#include "mixed_value_widgets.hpp"
#include "property_reset.hpp"
#include "typography_dropdown.hpp"
#include "../numeric_field_factory.hpp"
#include "vecto/core/color_commands.hpp"
#include "vecto/core/effect_animation.hpp"
#include "vecto/core/effect_commands.hpp"
#include "vecto/core/text_commands.hpp"
#include <QtCore/QSet>
#include <QtCore/QSignalBlocker>
#include <QtGui/QFontDatabase>
#include <QtWidgets/QComboBox>
#include <QtWidgets/QHBoxLayout>
#include <QtWidgets/QLabel>
#include <QtWidgets/QLineEdit>
#include <QtWidgets/QToolButton>
#include <algorithm>
#include <cmath>

namespace vecto::ui::windows {
namespace {
using S = core::HalftoneFxSettings;
using P = core::HalftoneFxPatch;

constexpr std::array<std::string_view, 7> kChannelLabels{
    "Luminosity", "Hue", "Saturation", "Red", "Green", "Blue", "Alpha"};

QString from_utf8(std::string_view value) {
  return QString::fromUtf8(value.data(), qsizetype(value.size()));
}

QString help_id(std::string_view property) {
  return QStringLiteral("effect.item.") + from_utf8(property);
}

template <class T, class Member>
bool mixed_member(const auto& entries, Member member) {
  const T& first = entries.front().settings.*member;
  return std::ranges::any_of(entries, [&](const auto& t) { return !(t.settings.*member == first); });
}
} // namespace

HalftoneEffectControls::HalftoneEffectControls(core::EditorServices& editor, SelectionProvider selected,
    std::function<void()> changed, std::function<void()> previewed, std::function<void(QString)> failed, QWidget* parent)
    : QWidget(parent), editor_(editor), selected_(std::move(selected)), changed_(std::move(changed)),
      previewed_(std::move(previewed)), failed_(std::move(failed)) {
  setObjectName("HalftoneEffectControls");
  setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Maximum);
  layout_ = new QVBoxLayout(this);
  layout_->setContentsMargins(0, 0, 0, 0);
  layout_->setSpacing(5);
  layout_->setAlignment(Qt::AlignTop);
  const auto number = [this](std::string_view property) {
    const auto found = std::ranges::find(core::kHalftoneFxParameters, property, &core::HalftoneFxParameter::property);
    layout_->addWidget(add_number(*found));
  };
  // Marks and screen.
  layout_->addWidget(add_shape_choice());
  layout_->addWidget(add_choice(QStringLiteral("Channel"), "channel", kChannelLabels,
      &S::channel, &P::channel));
  layout_->addWidget(add_toggle(QStringLiteral("Invert Tone"), "invert", &S::invert, &P::invert));
  layout_->addWidget(add_choice(QStringLiteral("Grid"), "grid", core::halftone_mark_labels<core::HalftoneGrid>,
      &S::grid, &P::grid));
  number("halftone.spacing");
  number("halftone.angle");
  number("halftone.size");
  number("halftone.rotation");
  number("halftone.jitter");
  number("halftone.reveal");
  // Glyph sets: Characters and Shape Set.
  auto* glyphs = new AttributeGroupTitle(QStringLiteral("Glyphs"), this);
  glyphs->setObjectName("halftone.glyphsSection");
  layout_->addWidget(glyphs);
  show_when(glyphs, "halftone.order");
  layout_->addWidget(add_choice(QStringLiteral("Order"), "order", core::halftone_mark_labels<core::HalftoneGlyphOrder>,
      &S::order, &P::order));
  layout_->addWidget(add_choice(QStringLiteral("Fit"), "fit", core::halftone_mark_labels<core::HalftoneGlyphFit>,
      &S::fit, &P::fit));
  layout_->addWidget(add_characters());
  layout_->addWidget(add_font_family());
  shape_set_ = std::make_unique<HalftoneShapeSetControls>(editor_,
      [this](const HalftoneShapeSetControls::Edit& edit) { apply_shapes(edit); }, this);
  layout_->addWidget(shape_set_->widget());
  show_when(shape_set_->widget(), core::kHalftoneFxShapesField);
  number("halftone.cycle");
  number("halftone.cycle_rate");
  layout_->addWidget(add_seed());
  // Color.
  auto* color = new AttributeGroupTitle(QStringLiteral("Color"), this);
  color->setObjectName("halftone.colorSection");
  layout_->addWidget(color);
  layout_->addWidget(add_toggle(QStringLiteral("Preserve Sampled Colors"), "preserve_colors",
      &S::preserve_colors, &P::preserve_colors));
  add_ink_color();
  hide();
}

HalftoneEffectControls::~HalftoneEffectControls() {
  destroying_ = true;
  ink_->cancelEditing();
  if (gesture_ && editor_.session.transaction_active()) (void)editor_.session.cancel_transaction();
}

QWidget* HalftoneEffectControls::labelled(const QString& caption, QWidget* field) {
  auto* row = new QWidget(this);
  auto* layout = new QHBoxLayout(row);
  layout->setContentsMargins(0, 0, 0, 0);
  layout->setSpacing(5);
  field->setParent(row);
  auto* label = new QLabel(caption, row);
  label->setBuddy(field);
  layout->addWidget(label);
  layout->addWidget(field, 1);
  return row;
}

void HalftoneEffectControls::show_when(QWidget* widget, std::string_view property) {
  conditional_.emplace_back(widget, std::string(property));
}

void HalftoneEffectControls::bind(QWidget* field, const std::string& property) {
  field->setObjectName(QString::fromStdString(property));
  field->setToolTip(attribute_tooltip(help_id(property)));
  bindings_.leading(editor_, field, {.animatable = true, .addresses = [this, property] { return addresses(property); },
      .property = property}, [this] { refresh(); changed_(); }, failed_, this);
}

template <class T, std::size_t N>
QWidget* HalftoneEffectControls::add_choice(const QString& caption, const char* name,
    const std::array<std::string_view, N>& labels, T S::* member, std::optional<T> P::* edit) {
  const std::string id = std::string("halftone.") + name;
  auto* combo = new QComboBox(this);
  combo->setAccessibleName(QStringLiteral("Halftone ") + caption);
  combo->setPlaceholderText(QString(QChar(0x2014)));
  for (const auto label : labels) combo->addItem(from_utf8(label));
  bind(combo, id);
  updates_.push_back([combo, member](const Entries& entries) {
    const bool mixed = mixed_member<T>(entries, member);
    const QSignalBlocker blocker(combo);
    combo->setProperty("vectoMixed", mixed);
    combo->setCurrentIndex(mixed ? -1 : int(entries.front().settings.*member));
  });
  const auto submit = [this, edit](T value) {
    P patch;
    patch.*edit = value;
    apply_discrete(patch);
  };
  connect(combo, qOverload<int>(&QComboBox::currentIndexChanged), this, [submit](int value) {
    if (value >= 0) submit(static_cast<T>(value));
  });
  bind_property_default(combo, S{}.*member, submit);
  auto* row = labelled(caption, combo);
  show_when(row, id);
  return row;
}

// Shape lists the FX's marks only: a single custom shape is a one-entry Shape Set.
QWidget* HalftoneEffectControls::add_shape_choice() {
  auto* combo = new QComboBox(this);
  combo->setAccessibleName(QStringLiteral("Halftone Mark Shape"));
  combo->setPlaceholderText(QString(QChar(0x2014)));
  for (std::size_t index = 0; index < core::kHalftoneShapeLabels.size(); ++index) {
    const auto shape = static_cast<core::HalftoneShape>(index);
    if (core::halftone_fx_shape_allowed(shape)) combo->addItem(from_utf8(core::kHalftoneShapeLabels[index]), int(index));
  }
  bind(combo, "halftone.shape");
  updates_.push_back([combo](const Entries& entries) {
    const bool mixed = mixed_member<core::HalftoneShape>(entries, &S::shape);
    const QSignalBlocker blocker(combo);
    combo->setProperty("vectoMixed", mixed);
    combo->setCurrentIndex(mixed ? -1 : combo->findData(int(entries.front().settings.shape)));
  });
  const auto submit = [this](core::HalftoneShape value) {
    P patch;
    patch.shape = value;
    apply_discrete(patch);
  };
  connect(combo, qOverload<int>(&QComboBox::currentIndexChanged), this, [combo, submit](int value) {
    if (value >= 0) submit(static_cast<core::HalftoneShape>(combo->itemData(value).toInt()));
  });
  bind_property_default(combo, S{}.shape, submit);
  return labelled(QStringLiteral("Mark Shape"), combo);
}

QWidget* HalftoneEffectControls::add_toggle(const QString& caption, const char* name, bool S::* member,
    std::optional<bool> P::* edit) {
  const std::string id = std::string("halftone.") + name;
  auto* check = new MixedStateCheckBox(caption, this, S{}.*member);
  check->setAccessibleName(QStringLiteral("Halftone ") + caption);
  bind(check, id);
  updates_.push_back([check, member](const Entries& entries) {
    const bool first = entries.front().settings.*member;
    const bool mixed = mixed_member<bool>(entries, member);
    const QSignalBlocker blocker(check);
    check->setCheckState(mixed ? Qt::PartiallyChecked : first ? Qt::Checked : Qt::Unchecked);
  });
  const auto submit = [this, edit](bool value) {
    P patch;
    patch.*edit = value;
    apply_discrete(patch);
  };
  connect(check, &QCheckBox::clicked, this, submit);
  bind_property_default(check, S{}.*member, submit);
  show_when(check, id);
  return check;
}

QWidget* HalftoneEffectControls::add_number(const core::HalftoneFxParameter& spec) {
  const auto label = from_utf8(spec.label);
  const std::string id(spec.property);
  auto* wrapper = ui::make_numeric_field(label, S{}.*spec.member * spec.display_scale,
      {.accessible_name = QStringLiteral("Halftone ") + label,
       .minimum = spec.minimum * spec.display_scale, .maximum = spec.maximum * spec.display_scale,
       .decimals = id == "halftone.spacing" ? 2 : 1, .step = 1, .suffix = from_utf8(spec.suffix)}, this);
  auto* field = wrapper->editor();
  bind(field, id);
  updates_.push_back([field, spec](const Entries& entries) {
    const double first = entries.front().settings.*spec.member;
    set_numeric_mixed(*field, mixed_member<double>(entries, spec.member), first * spec.display_scale);
  });
  connect(field, qOverload<double>(&QDoubleSpinBox::valueChanged), this, [this, spec](double value) {
    if (refreshing_ || !begin_edit()) return;
    P patch;
    patch.*spec.patch = value / spec.display_scale;
    core::EffectProperties properties;
    properties.halftone = patch;
    if (gesture_.check(editor_.effects.set_effect_properties(gesture_.effects(), properties))) previewed_();
  });
  connect(field, &QDoubleSpinBox::editingFinished, this, [this] { gesture_.commit(); });
  field->setEditingCanceledCallback([this] { gesture_.cancel(); });
  show_when(wrapper, id);
  return wrapper;
}

QWidget* HalftoneEffectControls::add_seed() {
  auto* wrapper = ui::make_numeric_field(QStringLiteral("Seed"), S{}.seed,
      {.accessible_name = QStringLiteral("Halftone Seed"), .minimum = 0,
       .maximum = double(core::kHalftoneFxSeedMax), .decimals = 0, .step = 1}, this);
  auto* field = wrapper->editor();
  bind(field, "halftone.seed");
  updates_.push_back([field](const Entries& entries) {
    set_numeric_mixed(*field, mixed_member<std::int32_t>(entries, &S::seed), double(entries.front().settings.seed));
  });
  connect(field, qOverload<double>(&QDoubleSpinBox::valueChanged), this, [this](double value) {
    if (refreshing_ || !begin_edit()) return;
    P patch;
    patch.seed = static_cast<std::int32_t>(std::lround(value));
    core::EffectProperties properties;
    properties.halftone = patch;
    if (gesture_.check(editor_.effects.set_effect_properties(gesture_.effects(), properties))) previewed_();
  });
  connect(field, &QDoubleSpinBox::editingFinished, this, [this] { gesture_.commit(); });
  field->setEditingCanceledCallback([this] { gesture_.cancel(); });
  show_when(wrapper, "halftone.seed");
  return wrapper;
}

// The Character Set applies when typing finishes (Enter or focus leave), as one step.
QWidget* HalftoneEffectControls::add_characters() {
  auto* input = new QLineEdit(this);
  input->setAccessibleName(QStringLiteral("Halftone Character Set"));
  input->setMaxLength(int(core::kHalftoneMaxCharacterBytes));
  bind(input, "halftone.characters");
  const auto submit = [this](const std::string& value) {
    P patch;
    patch.characters = value;
    apply_discrete(patch);
  };
  connect(input, &QLineEdit::editingFinished, this, [this, input, submit] {
    if (refreshing_ || !input->isModified()) return;
    input->setModified(false);
    submit(input->text().toStdString());
  });
  bind_property_default(input, std::string(core::kHalftoneDefaultCharacters), submit);
  updates_.push_back([this, input](const Entries& entries) {
    if (InspectorRefresh::preserve_pending_input(input, editor_)) return;
    const bool mixed = mixed_member<std::string>(entries, &S::characters);
    const auto value = QString::fromStdString(entries.front().settings.characters);
    const QSignalBlocker blocker(input);
    if (input->text() != (mixed ? QString{} : value)) input->setText(mixed ? QString{} : value);
    input->setPlaceholderText(mixed ? QString(QChar(0x2014)) : QString{});
    input->setProperty("vectoMixed", mixed);
  });
  auto* row = labelled(QStringLiteral("Character Set"), input);
  show_when(row, "halftone.characters");
  return row;
}

QWidget* HalftoneEffectControls::add_font_family() {
  font_family_ = new TypographyFamilyButton(false, this);
  font_family_->setAccessibleName(QStringLiteral("Halftone Font Family"));
  bind(font_family_, "halftone.font_family");
  font_popup_ = new FontFamilyPopup(font_family_);
  font_popup_->preview = [this](const QString& family) { (void)preview_font(family); };
  font_popup_->cancel = [this] {
    if (gesture_) gesture_.cancel();
  };
  font_popup_->commit = [this](const QString& family) {
    if (!preview_font(family)) return false;
    gesture_.commit();
    return true;
  };
  connect(font_family_, &QToolButton::clicked, this, [this] {
    if (font_popup_->isVisible()) {
      font_popup_->hide();
      return;
    }
    if (editor_.session.transaction_active()) return;
    auto families = QFontDatabase::families();
    for (const auto& face : editor_.text.fonts()) {
      const auto family = QString::fromStdString(face.family);
      if (!families.contains(family)) families.append(family);
    }
    QSet<QString> used;
    for (const auto& item : editor_.session.document().texts()) used.insert(QString::fromStdString(item.font.family));
    font_popup_->open(*font_family_, std::move(families), std::move(used), font_family_->text());
  });
  bind_property_default(font_family_, std::string(core::kHalftoneDefaultFontFamily), [this](const std::string& value) {
    P patch;
    patch.font_family = value;
    apply_discrete(patch);
  });
  updates_.push_back([this](const Entries& entries) {
    const bool mixed = mixed_member<std::string>(entries, &S::font_family);
    font_family_->setText(mixed ? QString(QChar(0x2014)) : QString::fromStdString(entries.front().settings.font_family));
    font_family_->setProperty("vectoMixed", mixed);
  });
  // Family, weight and Italic share one row, packed against the right edge.
  auto* fields = new QWidget(this);
  auto* fields_layout = new QHBoxLayout(fields);
  fields_layout->setContentsMargins(0, 0, 0, 0);
  fields_layout->setSpacing(5);
  add_font_style();
  fields_layout->addStretch(1);
  fields_layout->addWidget(font_family_);
  fields_layout->addWidget(font_weight_);
  fields_layout->addWidget(font_italic_);
  auto* row = labelled(QStringLiteral("Font"), fields);
  show_when(row, "halftone.font_family");
  return row;
}

// The weight list and Italic (I) write the Font Style text, such as "Black" or "Light Italic".
void HalftoneEffectControls::add_font_style() {
  const auto submit = [this](const std::string& value) {
    P patch;
    patch.font_style = value;
    apply_discrete(patch);
  };
  const auto chosen = [this, submit] {
    if (refreshing_) return;
    const int index = font_weight_->currentIndex();
    const int weight = index < 0 ? 400 : font_weight_->itemData(index).toInt();
    submit(core::halftone_font_style_name(weight, font_italic_->isChecked()));
  };

  font_weight_ = new TypographyComboBox({}, this);
  font_weight_->setAccessibleName(QStringLiteral("Halftone Font Weight"));
  font_weight_->setPlaceholderText(QString(QChar(0x2014)));
  font_weight_->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
  for (const auto& entry : core::kHalftoneFontWeights) font_weight_->addItem(from_utf8(entry.name), entry.weight);
  bind(font_weight_, "halftone.font_style");
  connect(font_weight_, &QComboBox::activated, this, chosen);
  bind_property_default(font_weight_, std::string(core::kHalftoneDefaultFontStyle), submit);

  font_italic_ = new QToolButton(this);
  font_italic_->setText(QStringLiteral("I"));
  font_italic_->setCheckable(true);
  font_italic_->setAccessibleName(QStringLiteral("Halftone Italic"));
  font_italic_->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
  auto slanted = font_italic_->font();
  slanted.setItalic(true);
  font_italic_->setFont(slanted);
  bind(font_italic_, "halftone.font_style");
  connect(font_italic_, &QToolButton::clicked, this, chosen);
  bind_property_default(font_italic_, std::string(core::kHalftoneDefaultFontStyle), submit);

  updates_.push_back([this](const Entries& entries) {
    const auto& style = entries.front().settings.font_style;
    const bool mixed = mixed_member<std::string>(entries, &S::font_style);
    const QSignalBlocker weight_blocker(font_weight_);
    const QSignalBlocker italic_blocker(font_italic_);
    font_weight_->setCurrentIndex(mixed ? -1 : font_weight_->findData(core::halftone_font_style_weight(style)));
    font_italic_->setChecked(!mixed && core::halftone_font_style_italic(style));
    font_weight_->setProperty("vectoMixed", mixed);
    font_italic_->setProperty("vectoMixed", mixed);
  });
}

void HalftoneEffectControls::add_ink_color() {
  ink_ = new CompactAppearanceColorControl("Ink Color", false,
      {[this] { return begin_edit(); }, [this](core::Color value) { preview_color(value); },
       [this] { gesture_.commit(); }, [this] { gesture_.cancel(); }, {}, {}}, this,
      S{}.ink, true);
  ink_->setObjectName("halftone.ink");
  ink_->setToolTip(attribute_tooltip(help_id("halftone.ink")));
  ink_->setStableSamplingSource(true);
  ink_->setEffectInputSampling([this] {
    std::vector<core::EffectSelection> result;
    for (const auto& t : targets()) result.push_back(t.selection);
    return result;
  });
  ink_->configureAnimation(editor_, [this] { return addresses("halftone.ink"); },
      [this] { refresh(); changed_(); }, failed_);
  ink_->setPickerSamplingCallbacks(
      [this] { picker_sample_.begin(editor_, addresses("halftone.ink")); },
      [this] {
        const auto result = picker_sample_.preview(editor_, 0.0);
        picker_sample_.clear();
        if (gesture_.check(result)) {
          refresh_color(targets());
          previewed_();
        }
      });
  ink_->setSamplePreview([this](core::Color value) { preview_color(value, true); });
  layout_->addWidget(ink_);
}

void HalftoneEffectControls::preview_color(core::Color value, bool rgb_only) {
  if (!begin_edit()) return;
  std::vector<core::AnimationSample> values;
  for (const auto& t : targets()) {
    if (rgb_only) value.alpha = t.settings.ink.alpha;
    values.push_back({{}, t.selection.definition,
        core::effect_animation_property(t.selection.effect, "halftone.ink"), value});
  }
  if (gesture_.check(editor_.colors.edit_color_values(values, "Edit Halftone Ink"))) {
    refresh_color(targets());
    previewed_();
  }
}

void HalftoneEffectControls::refresh_color(const Entries& entries) {
  if (entries.empty()) return;
  ink_->setVisible(std::ranges::any_of(entries, [](const auto& t) {
    return core::halftone_fx_parameter_applies(t.settings, "halftone.ink");
  }));
  ink_->setColor(entries.front().settings.ink);
  ink_->setMixedColor(mixed_member<core::Color>(entries, &S::ink));
}

bool HalftoneEffectControls::preview_font(const QString& family) {
  if (!begin_edit()) return false;
  P patch;
  patch.font_family = family.toStdString();
  core::EffectProperties properties;
  properties.halftone = patch;
  if (!gesture_.check(editor_.effects.set_effect_properties(gesture_.effects(), properties))) return false;
  previewed_();
  return true;
}

bool HalftoneEffectControls::gestureActive() const { return static_cast<bool>(gesture_); }

void HalftoneEffectControls::setEffect(const core::EffectEntry* effect) {
  if (gesture_.stale()) {
    gesture_.release();
    ink_->cancelEditing();
  }
  if (gestureActive() && editor_.session.transaction_active()) return;
  active_ = effect && effect->type == core::EffectType::halftone;
  setVisible(active_);
  if (active_) refresh();
}

auto HalftoneEffectControls::targets() const -> Entries {
  Entries result;
  for (const auto& t : gesture_ ? gesture_.effects() : selected_(core::EffectType::halftone)) {
    if (std::ranges::any_of(result, [&](const auto& value) { return value.selection == t; })) continue;
    const auto* entries = editor_.session.displayed_document().effects.effect_entries(t.definition, t.effect);
    if (!entries) continue;
    const auto found = std::ranges::find(*entries, t.effect, &core::EffectEntry::id);
    if (found != entries->end() && found->type == core::EffectType::halftone)
      result.push_back({t, found->halftone, found->halftone_shapes});
  }
  return result;
}

std::vector<core::AnimationPropertyAddress> HalftoneEffectControls::addresses(std::string_view property) const {
  std::vector<core::AnimationPropertyAddress> result;
  for (const auto& t : targets())
    result.push_back({t.selection.definition, core::effect_animation_property(t.selection.effect, property)});
  return result;
}

bool HalftoneEffectControls::begin_edit() {
  if (gesture_.stale()) gesture_.release();
  return gesture_.begin_effects("Edit Halftone", [this]() -> const Entries& { return gesture_start_ = targets(); });
}

void HalftoneEffectControls::apply_discrete(const P& patch) {
  if (refreshing_) return;
  if (gesture_) gesture_.commit();
  if (!begin_edit()) return;
  core::EffectProperties properties;
  properties.halftone = patch;
  if (gesture_.check(editor_.effects.set_effect_properties(gesture_.effects(), properties))) gesture_.commit();
}

// Each selected FX's own list is edited by object identity, all in one undo step.
void HalftoneEffectControls::apply_shapes(const std::function<std::vector<core::Uuid>(std::vector<core::Uuid>)>& edit) {
  if (refreshing_) return;
  if (gesture_) gesture_.commit();
  const auto entries = targets();
  if (std::ranges::none_of(entries, [&](const Target& t) { return edit(t.shapes) != t.shapes; })) return;
  if (!gesture_.begin_effects("Edit Halftone Shape Set",
          [this]() -> const Entries& { return gesture_start_ = targets(); }))
    return;
  for (const auto& t : entries) {
    auto shapes = edit(t.shapes);
    if (shapes == t.shapes) continue;
    core::EffectProperties properties;
    properties.halftone_shapes = std::move(shapes);
    if (!gesture_.check(editor_.effects.set_effect_properties({t.selection}, properties))) return;
  }
  gesture_.commit();
}

void HalftoneEffectControls::finish(const core::ActionResult& result) {
  if (destroying_) return;
  refresh();
  if (!result.ok) failed_(QString::fromStdString(result.message));
  else changed_();
}

void HalftoneEffectControls::refresh_values() {
  if (gestureActive()) return;
  const auto entries = targets();
  if (entries.empty()) return;
  for (const auto& update : updates_) update(entries);
  for (const auto& [widget, property] : conditional_) {
    widget->setVisible(std::ranges::any_of(entries, [&](const Target& t) {
      return core::halftone_fx_parameter_applies(t.settings, property);
    }));
  }
  refresh_color(entries);
  const auto& shapes = entries.front().shapes;
  shape_set_->refresh(shapes, std::ranges::any_of(entries, [&](const Target& t) { return t.shapes != shapes; }));
  bindings_.refresh();
}

void HalftoneEffectControls::refresh() {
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
} // namespace vecto::ui::windows
