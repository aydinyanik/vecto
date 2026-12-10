#include "lens_flare_effect_controls.hpp"
#include "lens_flare_preset_gallery.hpp"
#include "lens_flare_preset_store.hpp"
#include "lens_designer_panel.hpp"
#include "lens_flare_texture_thumbnails.hpp"
#include "attribute_help.hpp"
#include "fx_source_picker.hpp"
#include "menu_button.hpp"
#include "mixed_value_widgets.hpp"
#include "object_reference_picker.hpp"
#include "property_reset.hpp"
#include "ui_icons.hpp"
#include "../numeric_field.hpp"
#include "../numeric_field_factory.hpp"
#include "vecto/core/color_commands.hpp"
#include "vecto/core/effect_commands.hpp"
#include "vecto/core/group_intent.hpp"
#include "vecto/core/null_display.hpp"
#include "vecto/core/published_frame.hpp"
#include <QtCore/QPointer>
#include <QtCore/QSignalBlocker>
#include <QtWidgets/QComboBox>
#include <QtWidgets/QHBoxLayout>
#include <QtWidgets/QLabel>
#include <QtWidgets/QToolButton>
#include <QtGui/QIcon>
#include <QtGui/QPixmap>
#include <algorithm>
#include <cmath>

namespace vecto::ui::windows {
namespace {
QString text(std::string_view value) { return QString::fromUtf8(value.data(), qsizetype(value.size())); }

// The seeds and Aperture Blades are stored as numbers but mean whole numbers.
bool whole_number(std::string_view id) {
  return id == "lens_flare.dirt_seed" || id == "lens_flare.flicker_seed" || id == "lens_flare.aperture_blades" ||
      id == "lens_flare.max_lights" || id == "lens_flare.variation_seed";
}

QWidget* section(QVBoxLayout*& layout, QWidget* parent) {
  auto* content = new QWidget(parent);
  layout = new QVBoxLayout(content);
  layout->setContentsMargins(0, 2, 0, 0);
  layout->setSpacing(5);
  layout->setAlignment(Qt::AlignTop);
  return content;
}
} // namespace

LensFlareEffectControls::LensFlareEffectControls(core::EditorServices& editor, SelectionProvider selected,
    std::function<void()> changed, std::function<void()> previewed, std::function<void(QString)> failed, QWidget* parent,
    Mode mode)
    : QWidget(parent), editor_(editor), selected_(std::move(selected)), changed_(std::move(changed)),
      previewed_(std::move(previewed)), failed_(std::move(failed)) {
  setObjectName(mode == Mode::designer ? "LensDesignerElementControls" : "LensFlareEffectControls");
  setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Maximum);
  auto* root = new QVBoxLayout(this);
  root->setContentsMargins(0, 0, 0, 0);
  root->setSpacing(5);
  root->setAlignment(Qt::AlignTop);
  layout_ = root;
  const auto element_host = [this, mode] {
    return LensFlareElementControls::Host{
        [this] { return targets(); },
        [this] { return begin(); },
        [this](const core::EffectProperties& properties) { return stream(properties); },
        [this](const core::EffectProperties& properties) { apply(properties); },
        [this](const core::ActionResult& result) { return gesture_.check(result); },
        [this] { commit(); },
        [this] { cancel(); },
        [this] {
          refresh();
          changed_();
        },
        [this] { previewed_(); },
        failed_,
        mode == Mode::inspector ? std::function<void()>([this] { editLens(); }) : std::function<void()>{},
        mode == Mode::designer ? 560 : 260,
        mode == Mode::designer};
  };
  if (mode == Mode::designer) {
    // The Lens Designer's stack: the same element list and attributes, taller.
    elements_ = new LensFlareElementControls(editor_, element_host(), this);
    layout_->addWidget(elements_);
    hide();
    return;
  }
  layout_->addWidget(look_chip());
  layout_->addWidget(number("lens_flare.strength"));

  // Light Source and Look open by default; the deeper sections start folded
  // (owner 2026-11-02). Panels still restore a remembered fold per section.
  const auto fold = [&](const QString& title, const std::function<void()>& fill) {
    QVBoxLayout* inner = nullptr;
    auto* content = section(inner, this);
    layout_ = inner;
    fill();
    layout_ = root;
    auto* collapsible = new CollapsibleAttributeSection(title, content, this);
    collapsible->setDefaultExpanded(title == QStringLiteral("Light Source") || title == QStringLiteral("Look"));
    collapsible->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Maximum);
    root->addWidget(collapsible);
    return collapsible;
  };
  fold(QStringLiteral("Light Source"), [&] {
    layout_->addWidget(combo("Mode", "lens_flare.source_mode", &S::source_mode, &P::source_mode,
                             core::lens_flare_source_mode_labels));
    layout_->addWidget(light_object());
    // Bright Spots (LF-4b): what counts as a spot of the layer's own image.
    layout_->addWidget(pair("lens_flare.spot_threshold", "lens_flare.spot_spacing"));
    layout_->addWidget(pair("lens_flare.spot_size_by_area", "lens_flare.spot_stability"));
    layout_->addWidget(pair("lens_flare.spot_color_from_image", "lens_flare.spot_intensity_from_brightness"));
    layout_->addWidget(pair("lens_flare.position_x", "lens_flare.position_y"));
    layout_->addWidget(pair("lens_flare.offset_x", "lens_flare.offset_y"));
    layout_->addWidget(light_color());
    layout_->addWidget(number("lens_flare.source_size"));
    layout_->addWidget(pair("lens_flare.center_offset_x", "lens_flare.center_offset_y"));
  });
  // What stands between the light and the camera: the FX's Field layers and Mask
  // objects, measured over the light's disc; each element answers by its Occlusion Response.
  fold(QStringLiteral("Occlusion"), [&] {
    occlusion_ = std::make_unique<LensFlareOcclusionControls>(editor_, LensFlareOcclusionControls::Host{
        [this] { return targets(); },
        [this](const core::EffectProperties& properties) { apply(properties); },
        [this] {
          refresh();
          changed_();
        },
        failed_}, this);
    layout_->addWidget(occlusion_->widget());
  });
  fold(QStringLiteral("Look"), [&] {
    layout_->addWidget(pair("lens_flare.intensity", "lens_flare.size"));
    layout_->addWidget(pair("lens_flare.anamorphic", "lens_flare.chromatic"));
    layout_->addWidget(pair("lens_flare.ghosts", "lens_flare.lens_dirt"));
    // One air for all the Chroma Fans' Fog, so its evolution belongs to the flare.
    layout_->addWidget(number("lens_flare.fog_evolution"));
    // Flicker dims the whole flare over time (Smooth drifts, Twitchy jumps, Pulse beats evenly).
    layout_->addWidget(pair("lens_flare.flicker", "lens_flare.flicker_speed"));
    auto* flicker = new QWidget(this);
    auto* flicker_layout = new QHBoxLayout(flicker);
    flicker_layout->setContentsMargins(0, 0, 0, 0);
    flicker_layout->setSpacing(5);
    flicker_layout->addWidget(combo("Style", "lens_flare.flicker_style", &S::flicker_style, &P::flicker_style,
                                    core::lens_flare_flicker_style_labels), 1);
    flicker_layout->addWidget(number("lens_flare.flicker_seed"), 1);
    visibility_.pop_back();
    layout_->addWidget(flicker);
  });
  // The lens's shared aperture: Ghost Chain, Iris and Starburst elements with Use
  // Lens Aperture take their Blades, Roundness and Rotation from here.
  fold(QStringLiteral("Aperture"), [&] {
    layout_->addWidget(pair("lens_flare.aperture_blades", "lens_flare.aperture_roundness"));
    layout_->addWidget(number("lens_flare.aperture_rotation"));
  });
  fold(QStringLiteral("Elements"), [&] {
    elements_ = new LensFlareElementControls(editor_, element_host(), this);
    layout_->addWidget(elements_);
  });
  // One lens-surface mask per flare: Lens Dirt elements show it, Dirt Influence
  // mottles glows and ghosts with it.
  fold(QStringLiteral("Lens Surface"), [&] {
    layout_->addWidget(combo("Dirt Source", "lens_flare.dirt_source", &S::dirt_source, &P::dirt_source,
                             core::lens_flare_dirt_source_labels));
    layout_->addWidget(dirt_image());
    // Library (LF-5): one of the built-in lens-surface textures, shown with its thumbnail.
    auto* surface = combo("Surface", "lens_flare.dirt_surface", &S::dirt_surface, &P::dirt_surface,
                          core::lens_flare_surface_labels);
    if (auto* choices = surface->findChild<QComboBox*>()) {
      choices->setIconSize(QSize(28, 28));
      for (std::size_t index = 0; index < core::kLensFlareSurfaces; ++index)
        choices->setItemIcon(int(index), lens_flare_surface_icon(core::LensFlareSurface(index)));
    }
    visibility_.push_back({surface, "lens_flare.dirt_surface"});
    layout_->addWidget(surface);
    layout_->addWidget(surface_variation());
    layout_->addWidget(pair("lens_flare.dirt_dust", "lens_flare.dirt_smudges"));
    layout_->addWidget(pair("lens_flare.dirt_fingerprints", "lens_flare.dirt_scratches"));
    layout_->addWidget(pair("lens_flare.dirt_density", "lens_flare.dirt_scale"));
    layout_->addWidget(number("lens_flare.dirt_seed"));
  });
  // Population lights (LF-4a): shown when the Light Object publishes members (a
  // Cloner, particles, a generator or a Group), one light per member, and for Bright
  // Spots (LF-4b), one light per detected spot.
  lights_ = fold(QStringLiteral("Lights"), [&] {
    auto* toggles = new QWidget(this);
    auto* toggle_layout = new QHBoxLayout(toggles);
    toggle_layout->setContentsMargins(0, 0, 0, 0);
    toggle_layout->setSpacing(5);
    toggle_layout->addWidget(new QLabel(QStringLiteral("Use Member"), toggles));
    toggle_layout->addWidget(toggle("Color", "lens_flare.use_member_color", &S::use_member_color, &P::use_member_color));
    toggle_layout->addWidget(
        toggle("Opacity", "lens_flare.use_member_opacity", &S::use_member_opacity, &P::use_member_opacity));
    toggle_layout->addWidget(toggle("Size", "lens_flare.use_member_size", &S::use_member_size, &P::use_member_size));
    toggle_layout->addStretch(1);
    layout_->addWidget(toggles);
    visibility_.push_back({toggles, "lens_flare.use_member_color"});
    auto* normalize = toggle("Normalize", "lens_flare.normalize", &S::normalize, &P::normalize);
    normalize->setAccessibleName(QStringLiteral("Lens Flare Normalize"));
    layout_->addWidget(normalize);
    visibility_.push_back({normalize, "lens_flare.normalize"});
    layout_->addWidget(pair("lens_flare.max_lights", "lens_flare.center_falloff"));
    layout_->addWidget(pair("lens_flare.vary_intensity", "lens_flare.vary_rotation"));
    layout_->addWidget(pair("lens_flare.vary_spacing", "lens_flare.variation_seed"));
  });
  fold(QStringLiteral("Output"), [&] {
    layout_->addWidget(combo("Show", "lens_flare.show", &S::show, &P::show, core::lens_flare_show_labels));
    layout_->addWidget(combo("Quality", "lens_flare.quality", &S::quality, &P::quality,
                             core::lens_flare_quality_labels));
  });
  hide();
}

LensFlareEffectControls::~LensFlareEffectControls() {
  destroying_ = true;
  if (light_color_) light_color_->cancelEditing();
  if (elements_) elements_->cancel_editing();
  if (gesture_ && editor_.session.transaction_active()) (void)editor_.session.cancel_transaction();
  // The occlusion rows call into their helper: delete them before it.
  if (occlusion_) delete occlusion_->widget();
}

bool LensFlareEffectControls::gestureActive() const { return static_cast<bool>(gesture_); }

void LensFlareEffectControls::setEffect(const core::EffectEntry* effect) {
  release_stale_gesture();
  if (gestureActive() && editor_.session.transaction_active()) return;
  active_ = effect && effect->type == core::EffectType::lens_flare;
  setVisible(active_);
  if (active_) refresh();
}

bool LensFlareEffectControls::selectElement(const core::Uuid& element) {
  return active_ && elements_ && elements_->select(element);
}

void LensFlareEffectControls::addElement(core::LensFlareElementKind kind, std::int32_t texture) {
  if (active_ && elements_) elements_->add_element(kind, {}, {}, texture);
}

void LensFlareEffectControls::editLens() {
  const auto entries = targets();
  if (entries.empty()) return;
  if (!open_lens_designer(entries.front().selection)) failed_(QStringLiteral("The Lens Designer is not available"));
}

auto LensFlareEffectControls::targets() const -> Entries {
  Entries result;
  for (const auto& t : gesture_ ? gesture_.effects() : selected_(core::EffectType::lens_flare)) {
    if (std::ranges::any_of(result, [&](const auto& value) { return value.selection == t; })) continue;
    const auto* entries = editor_.session.displayed_document().effects.effect_entries(t.definition, t.effect);
    if (!entries) continue;
    const auto found = std::ranges::find(*entries, t.effect, &core::EffectEntry::id);
    if (found == entries->end() || found->type != core::EffectType::lens_flare) continue;
    std::vector<core::Uuid> layers;
    for (const auto& layer : found->fields) layers.push_back(layer.id);
    result.push_back({t, found->lens_flare, found->lens_flare_light, found->lens_flare_dirt_image,
                      found->lens_flare_occluders, std::move(layers)});
  }
  return result;
}

std::vector<core::AnimationPropertyAddress> LensFlareEffectControls::addresses(std::string_view name) const {
  std::vector<core::AnimationPropertyAddress> result;
  if (active_)
    for (const auto& t : targets())
      result.push_back({t.selection.definition, core::effect_animation_property(t.selection.effect, name)});
  return result;
}

void LensFlareEffectControls::bind(QWidget* field, const std::string& id) {
  field->setObjectName(QString::fromStdString(id));
  bindings_.leading(editor_, field, {.animatable = true, .addresses = [this, id] { return addresses(id); }, .property = id},
      [this] {
        refresh();
        changed_();
      }, failed_, this);
}

core::EffectProperties LensFlareEffectControls::patch(const P& value) {
  core::EffectProperties p;
  p.lens_flare = value;
  return p;
}

// The Look macros a take sets, and whether the settings still show that take.
core::LensFlarePatch LensFlareEffectControls::look_macros(const S& settings) {
  P macros;
  macros.intensity = settings.intensity;
  macros.size = settings.size;
  macros.anamorphic = settings.anamorphic;
  macros.ghosts = settings.ghosts;
  macros.chromatic = settings.chromatic;
  return macros;
}

bool LensFlareEffectControls::shows_take(const S& settings, const core::LensFlareLookValues& take) {
  return look_macros(settings) == take.look && settings.elements == take.elements;
}

QWidget* LensFlareEffectControls::row(const QString& label, QWidget* field) {
  auto* widget = new QWidget(this);
  auto* layout = new QHBoxLayout(widget);
  layout->setContentsMargins(0, 0, 0, 0);
  layout->setSpacing(5);
  auto* caption = new QLabel(label, widget);
  caption->setBuddy(field);
  layout->addWidget(caption);
  layout->addWidget(field, 1);
  return widget;
}

QWidget* LensFlareEffectControls::number(std::string_view id) {
  const auto& spec = *core::find_lens_flare_property(id);
  const auto label = text(spec.label);
  auto* wrapper = ui::make_numeric_field(label, spec.default_value * spec.display_scale,
      {.accessible_name = QStringLiteral("Lens Flare ") + label, .minimum = spec.minimum * spec.display_scale,
       .maximum = spec.maximum * spec.display_scale, .decimals = whole_number(id) ? 0 : 2, .step = 1.,
       .suffix = text(spec.suffix)}, this);
  auto* field = wrapper->editor();
  bind(field, std::string(spec.id));
  updates_.push_back([field, &spec](const Entries& entries) {
    const double first = entries.front().settings.*spec.member;
    set_numeric_mixed(*field, std::ranges::any_of(entries, [&](const auto& t) { return t.settings.*spec.member != first; }),
        first * spec.display_scale);
  });
  connect(field, qOverload<double>(&QDoubleSpinBox::valueChanged), this, [this, &spec](double value) {
    if (refreshing_) return;
    P p;
    p.*spec.patch = std::clamp(value / spec.display_scale, spec.minimum, spec.maximum);
    stream(patch(p));
  });
  connect(field, &QDoubleSpinBox::editingFinished, this, [this] { gesture_.commit(); });
  field->setEditingCanceledCallback([this] { gesture_.cancel(); });
  visibility_.push_back({wrapper, std::string(spec.id)});
  return wrapper;
}

// The Library surface's Seed and Scale. Never keyed: a new seed regenerates the texture.
QWidget* LensFlareEffectControls::surface_variation() {
  auto* widget = new QWidget(this);
  auto* layout = new QHBoxLayout(widget);
  layout->setContentsMargins(0, 0, 0, 0);
  layout->setSpacing(5);
  const auto add = [&](const QString& label, const char* id, const QString& help, double default_value,
                       const ui::NumericFieldSpec& spec) {
    auto* wrapper = ui::make_numeric_field(label, default_value, spec, this);
    auto* field = wrapper->editor();
    field->setObjectName(QString::fromLatin1(id));
    bindings_.leading(editor_, field, {.animatable = false, .property = id}, [this] {
      refresh();
      changed_();
    }, failed_, this);
    bind_attribute_help(field, help);
    connect(field, &QDoubleSpinBox::editingFinished, this, [this] { gesture_.commit(); });
    field->setEditingCanceledCallback([this] { gesture_.cancel(); });
    layout->addWidget(wrapper, 1);
    return field;
  };
  auto* seed = add(QStringLiteral("Seed"), "lens_flare.surface_seed", QStringLiteral("effect.item.lens_flare.surface_seed"), 1.,
      {.accessible_name = QStringLiteral("Lens Flare Surface Seed"), .minimum = double(core::kLensFlareSurfaceSeedMin),
       .maximum = double(core::kLensFlareSurfaceSeedMax), .decimals = 0, .step = 1., .suffix = {}});
  auto* scale = add(QStringLiteral("Scale"), "lens_flare.surface_scale",
      QStringLiteral("effect.item.lens_flare.surface_scale"), 100.,
      {.accessible_name = QStringLiteral("Lens Flare Surface Scale"), .minimum = core::kLensFlareSurfaceScaleMin * 100.,
       .maximum = core::kLensFlareSurfaceScaleMax * 100., .decimals = 1, .step = 1., .suffix = QStringLiteral(" %")});
  updates_.push_back([seed, scale](const Entries& entries) {
    const auto& first = entries.front().settings;
    set_numeric_mixed(*seed, std::ranges::any_of(entries, [&](const auto& t) {
      return t.settings.surface_seed != first.surface_seed;
    }), first.surface_seed);
    set_numeric_mixed(*scale, std::ranges::any_of(entries, [&](const auto& t) {
      return t.settings.surface_scale != first.surface_scale;
    }), first.surface_scale * 100.);
  });
  connect(seed, qOverload<double>(&QDoubleSpinBox::valueChanged), this, [this](double value) {
    if (refreshing_) return;
    P p;
    p.surface_seed = std::int32_t(std::lround(value));
    stream(patch(p));
  });
  connect(scale, qOverload<double>(&QDoubleSpinBox::valueChanged), this, [this](double value) {
    if (refreshing_) return;
    P p;
    p.surface_scale = std::clamp(value / 100., core::kLensFlareSurfaceScaleMin, core::kLensFlareSurfaceScaleMax);
    stream(patch(p));
  });
  visibility_.push_back({widget, "lens_flare.surface_seed"});
  return widget;
}

QWidget* LensFlareEffectControls::pair(std::string_view first, std::string_view second) {
  auto* widget = new QWidget(this);
  auto* layout = new QHBoxLayout(widget);
  layout->setContentsMargins(0, 0, 0, 0);
  layout->setSpacing(5);
  auto* a = number(first);
  auto* b = number(second);
  visibility_.pop_back();
  visibility_.pop_back();
  layout->addWidget(a, 1);
  layout->addWidget(b, 1);
  visibility_.push_back({widget, std::string(first)});
  return widget;
}

template <class T, std::size_t N>
QWidget* LensFlareEffectControls::combo(const char* label, const char* property, T S::*member, std::optional<T> P::*edit,
                                        const std::array<std::string_view, N>& choices) {
  auto* field = new QComboBox(this);
  for (const auto choice : choices) field->addItem(text(choice));
  field->setAccessibleName(QStringLiteral("Lens Flare ") + label);
  field->setPlaceholderText(QString(QChar(0x2014)));
  bind(field, property);
  updates_.push_back([field, member](const Entries& entries) {
    const auto first = entries.front().settings.*member;
    const bool mixed = std::ranges::any_of(entries, [&](const auto& t) { return t.settings.*member != first; });
    const QSignalBlocker blocker(field);
    field->setProperty("vectoMixed", mixed);
    field->setCurrentIndex(mixed ? -1 : int(first));
  });
  connect(field, qOverload<int>(&QComboBox::currentIndexChanged), this, [this, edit](int value) {
    if (refreshing_ || value < 0) return;
    P p;
    p.*edit = static_cast<T>(value);
    apply(patch(p));
  });
  bind_property_default(field, S{}.*member, [this, edit](T value) {
    P p;
    p.*edit = value;
    apply(patch(p));
  });
  return row(label, field);
}

QWidget* LensFlareEffectControls::toggle(const char* label, const char* property, bool S::*member,
                                         std::optional<bool> P::*edit) {
  auto* field = new MixedStateCheckBox(QString::fromLatin1(label), this, false);
  field->setAccessibleName(QStringLiteral("Lens Flare Use Member ") + QString::fromLatin1(label));
  bind(field, property);
  updates_.push_back([field, member](const Entries& entries) {
    const bool first = entries.front().settings.*member;
    const bool mixed = std::ranges::any_of(entries, [&](const auto& t) { return t.settings.*member != first; });
    const QSignalBlocker blocker(field);
    field->setCheckState(mixed ? Qt::PartiallyChecked : first ? Qt::Checked : Qt::Unchecked);
  });
  connect(field, &QCheckBox::checkStateChanged, this, [this, edit](Qt::CheckState value) {
    if (refreshing_ || value == Qt::PartiallyChecked) return;
    P p;
    p.*edit = value == Qt::Checked;
    apply(patch(p));
  });
  bind_property_default(field, S{}.*member, [this, edit](bool value) {
    P p;
    p.*edit = value;
    apply(patch(p));
  });
  return field;
}

QWidget* LensFlareEffectControls::look_chip() {
  // The preset chip opens the preset gallery (LF-3): Apply replaces the look,
  // elements and groups in one undoable edit; with Keep (the default) the Light
  // Source, its animation and the occluders stay.
  look_ = new MenuButton(this);
  look_->setObjectName("LensFlareLook");
  look_->setAccessibleName("Lens Flare Look");
  bind_attribute_help(look_, QStringLiteral("effect.item.lens_flare.look"));
  look_->setIconSize(QSize(48, 27));
  connect(look_, &QToolButton::clicked, this, [this] { openPresets(); });
  updates_.push_back([this](const Entries& entries) {
    auto& store = LensFlarePresetStore::shared();
    const auto* first = store.matching(entries.front().settings);
    const bool same = std::ranges::all_of(entries, [&](const auto& t) {
      return store.matching(t.settings) == first;
    });
    look_->setText(!same ? QString(QChar(0x2014)) : first ? QString::fromStdString(first->name)
                                                          : QStringLiteral("Custom"));
    look_->setIcon(QIcon{});
    if (!same || !first) return;
    const QPointer<MenuButton> chip(look_);
    const auto image = LensFlarePresetThumbnails::shared().request(*first, QSize(96, 54), look_,
        [chip](const QImage& ready) {
          if (chip) chip->setIcon(QIcon(QPixmap::fromImage(ready)));
        });
    if (!image.isNull()) look_->setIcon(QIcon(QPixmap::fromImage(image)));
  });
  // A renamed or deleted preset renames the chip.
  LensFlarePresetStore::shared().subscribe(this, [this] {
    if (active_ && !gestureActive()) refresh_values();
  });
  // Variations: a seeded take of the current look (one undo step); every click
  // rolls the next seed, so the same clicks give the same takes. The chip and its
  // two buttons sit together right after the label; spare width stays at the end.
  auto* chip = new QWidget(this);
  chip->setObjectName(QStringLiteral("LensFlareLookRow"));
  auto* chip_layout = new QHBoxLayout(chip);
  chip_layout->setContentsMargins(0, 0, 0, 0);
  chip_layout->setSpacing(5);
  look_->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);
  chip_layout->addWidget(look_);
  auto* variations = new QToolButton(chip);
  variations->setObjectName(QStringLiteral("LensFlareVariations"));
  set_icon_button(variations, u"sparkles", QStringLiteral("Variations"), {16, 16});
  bind_attribute_help(variations, QStringLiteral("effect.item.lens_flare.variations"));
  connect(variations, &QToolButton::clicked, this, [this] { vary_look(); });
  chip_layout->addWidget(variations);
  // Edit Lens…: the Lens Designer (full element stack, groups, preview).
  auto* edit_lens = new QToolButton(chip);
  edit_lens->setObjectName(QStringLiteral("LensFlareEditLens"));
  set_icon_button(edit_lens, u"pencil", QStringLiteral("Edit Lens\u2026"), {16, 16});
  bind_attribute_help(edit_lens, QStringLiteral("effect.item.lens_flare.edit_lens"));
  connect(edit_lens, &QToolButton::clicked, this, [this] { editLens(); });
  chip_layout->addWidget(edit_lens);
  // Save as Preset…: this look, its elements and groups join My Presets.
  auto* save = new QToolButton(chip);
  save->setObjectName(QStringLiteral("LensFlareSavePreset"));
  set_icon_button(save, u"bookmark-plus", QStringLiteral("Save as Preset\u2026"), {16, 16});
  bind_attribute_help(save, QStringLiteral("effect.item.lens_flare.save_preset"));
  connect(save, &QToolButton::clicked, this, [this] { savePreset(); });
  chip_layout->addWidget(save);
  chip_layout->addStretch(1);
  return row(QStringLiteral("Look"), chip);
}

void LensFlareEffectControls::vary_look() {
  const auto entries = targets();
  if (entries.empty() || !begin()) return;
  const auto seed = ++variation_seed_;
  for (const auto& t : entries) {
    // A look varies from the look's own values (core). A custom element list varies
    // from its values before the first take while the FX still shows the last take,
    // so repeated clicks never compound.
    auto base = t.settings;
    const auto custom = !core::reference_lens_flare_look(base);
    const auto key = t.selection.effect.text();
    if (custom) {
      const auto found = variation_bases_.find(key);
      if (found != variation_bases_.end() && shows_take(base, found->second.take)) {
        core::apply_lens_flare_patch(base, found->second.base.look);
        base.elements = found->second.base.elements;
      } else {
        variation_bases_[key].base = {look_macros(base), base.elements};
      }
    }
    auto values = core::vary_lens_flare_look(base, seed);
    if (custom) variation_bases_[key].take = values;
    core::EffectProperties properties;
    properties.lens_flare = values.look;
    properties.lens_flare_elements = core::LensFlareElementsEdit{t.selection.effect, std::move(values.elements),
                                                                   std::nullopt};
    if (!gesture_.check(editor_.effects.set_effect_properties(std::vector{t.selection}, properties))) return;
  }
  previewed_();
  gesture_.commit();
}

void LensFlareEffectControls::openPresets() {
  const auto entries = targets();
  if (entries.empty()) return;
  if (gesture_) gesture_.commit();
  if (!gallery_) {
    const auto selections = [this] {
      std::vector<core::EffectSelection> list;
      for (const auto& t : targets()) list.push_back(t.selection);
      return list;
    };
    gallery_ = new LensFlarePresetGallery({
        [this, selections](const core::LensFlarePreset& preset, core::LensFlarePresetMode mode) {
          // Hover preview: an effect compare candidate, never an edit.
          if (editor_.effects.begin_lens_flare_preset_preview(selections(), preset.values, mode).ok) previewed_();
        },
        [this] {
          editor_.effects.end_effect_compare(editor_.effects.effect_compare_token());
          previewed_();
        },
        [this, selections](const core::LensFlarePreset& preset, core::LensFlarePresetMode mode) {
          editor_.effects.end_effect_compare(editor_.effects.effect_compare_token());
          const auto label = mode == core::LensFlarePresetMode::merge ? "Add Lens Flare Preset Elements"
                                                                      : "Apply Lens Flare Preset";
          finish(editor_.effects.apply_lens_flare_preset(selections(), preset.values, mode, label));
          previewed_();
        },
        [this] { return savePreset(); },
        failed_}, this);
  }
  const auto* current = LensFlarePresetStore::shared().matching(entries.front().settings);
  gallery_->open(*look_, current ? current->id : std::string{});
}

std::string LensFlareEffectControls::savePreset() {
  const auto entries = targets();
  if (entries.empty()) return {};
  if (gesture_) gesture_.commit();
  auto created = save_lens_flare_preset(window(), entries.front().settings, failed_);
  if (!created.empty()) refresh_values();
  return created;
}

QWidget* LensFlareEffectControls::light_object() {
  const auto id = std::string("lens_flare.light_object");
  auto* field = make_object_reference_picker(editor_, this, QString::fromStdString(id), QStringLiteral("Light Object"),
      [this](std::optional<core::Uuid> value) {
        core::EffectProperties p;
        p.lens_flare_light.emplace(value);
        apply(p);
      });
  bind(field, id);
  updates_.push_back([field](const Entries& entries) {
    const auto first = entries.front().light;
    field->setReference(first);
    field->setMixed(std::ranges::any_of(entries, [&](const auto& t) { return t.light != first; }));
  });
  auto* widget = row(QStringLiteral("Light Object"), field);
  visibility_.push_back({widget, "lens_flare.light_object"});
  return widget;
}

QWidget* LensFlareEffectControls::dirt_image() {
  const auto id = std::string("lens_flare.dirt_image");
  auto* field = make_fx_source_picker(editor_, this, QString::fromStdString(id), QStringLiteral("Dirt Image"),
      &core::EffectProperties::lens_flare_dirt_image, [this](const core::EffectProperties& p) { apply(p); });
  bind(field, id);
  updates_.push_back([field](const Entries& entries) {
    const auto first = entries.front().dirt_image;
    field->setReference(first);
    field->setMixed(std::ranges::any_of(entries, [&](const auto& t) { return t.dirt_image != first; }));
  });
  auto* widget = row(QStringLiteral("Dirt Image"), field);
  visibility_.push_back({widget, id});
  return widget;
}

QWidget* LensFlareEffectControls::light_color() {
  light_color_ = new CompactAppearanceColorControl(QStringLiteral("Light Color"), false,
      {[this] { return begin(); }, [this](core::Color value) { preview_color(value); },
       [this] { gesture_.commit(); }, [this] { gesture_.cancel(); }, {}, {}}, this, S{}.light_color, true);
  light_color_->setObjectName("lens_flare.light_color");
  light_color_->setStableSamplingSource(true);
  light_color_->configureAnimation(editor_, [this] { return addresses("lens_flare.light_color"); }, [this] {
    refresh();
    changed_();
  }, failed_);
  light_color_->setPickerSamplingCallbacks([this] { picker_sample_.begin(editor_, addresses("lens_flare.light_color")); }, [this] {
    const auto result = picker_sample_.preview(editor_, 0.0);
    picker_sample_.clear();
    if (!gesture_.check(result)) return;
    refresh_values();
    previewed_();
  });
  light_color_->setSamplePreview([this](core::Color value) { preview_color(value, true); });
  updates_.push_back([this](const Entries& entries) {
    const auto first = entries.front().settings.light_color;
    light_color_->setColor(first);
    light_color_->setMixedColor(std::ranges::any_of(entries, [&](const auto& t) { return t.settings.light_color != first; }));
  });
  return light_color_;
}

void LensFlareEffectControls::preview_color(core::Color value, bool rgb_only) {
  if (!begin()) return;
  std::vector<core::AnimationSample> values;
  for (const auto& t : targets()) {
    if (rgb_only) value.alpha = t.settings.light_color.alpha;
    values.push_back({{}, t.selection.definition, core::effect_animation_property(t.selection.effect, "lens_flare.light_color"), value});
  }
  if (!gesture_.check(editor_.colors.edit_color_values(values, "Edit Lens Flare Light Color"))) return;
  refresh_values();
  previewed_();
}

void LensFlareEffectControls::release_stale_gesture() {
  if (!gesture_.stale()) return;
  gesture_.release();
  gesture_start_.clear();
  picker_sample_.clear();
  if (light_color_) light_color_->cancelEditing();
  if (elements_) elements_->cancel_editing();
}

bool LensFlareEffectControls::begin() {
  release_stale_gesture();
  return gesture_.begin_effects("Edit Lens Flare", [this]() -> const Entries& { return gesture_start_ = targets(); });
}

bool LensFlareEffectControls::stream(const core::EffectProperties& p) {
  if (refreshing_ || !begin() || !gesture_.check(editor_.effects.set_effect_properties(gesture_.effects(), p))) return false;
  previewed_();
  return true;
}

void LensFlareEffectControls::apply(const core::EffectProperties& p) {
  if (refreshing_) return;
  if (gesture_) gesture_.commit();
  if (stream(p)) gesture_.commit();
}

void LensFlareEffectControls::commit() { gesture_.commit(); }

void LensFlareEffectControls::cancel() { gesture_.cancel(); }

void LensFlareEffectControls::finish(const core::ActionResult& result) {
  if (destroying_) return;
  refresh();
  if (!result.ok) failed_(QString::fromStdString(result.message));
  else changed_();
}

bool LensFlareEffectControls::shows_lights(const LensFlareTarget& target) const {
  if (target.settings.source_mode == core::LensFlareSourceMode::bright_spots) return true;
  if (target.settings.source_mode != core::LensFlareSourceMode::object || !target.light) return false;
  // The published frame says so once it has evaluated the flare.
  for (const auto& item : editor_.frame.scene().items)
    for (const auto& style : item.style_program)
      for (const auto& value : style.effects)
        if (value.effect == target.selection.effect && value.lens_flare_render.data &&
            !value.lens_flare_render.data->lights.empty())
          return true;
  // Before that: a Cloner, a Blend or a Group with children publishes members.
  const auto& document = editor_.session.displayed_document();
  if (document.find_generate_modifier(*target.light) || document.find_blend(*target.light)) return true;
  const auto* group = document.find_group(*target.light);
  const auto* children = group && core::plain_null(*group) ? document.children_of(*target.light) : nullptr;
  return children && !children->empty();
}

void LensFlareEffectControls::refresh_values() {
  const auto entries = targets();
  if (entries.empty()) return;
  const bool previous = refreshing_;
  refreshing_ = true;
  for (const auto& update : updates_) update(entries);
  for (const auto& [widget, property] : visibility_)
    widget->setVisible(std::ranges::all_of(entries, [&](const auto& t) {
      return core::lens_flare_property_applies(t.settings, property);
    }));
  if (lights_)
    lights_->setVisible(std::ranges::any_of(entries, [&](const auto& t) { return shows_lights(t); }));
  if (elements_) elements_->refresh(entries);
  if (occlusion_) occlusion_->refresh(entries);
  bindings_.refresh();
  refreshing_ = previous;
}

void LensFlareEffectControls::refresh() {
  if (!active_ || gestureActive()) return;
  std::vector<std::string> structure;
  for (const auto& t : targets()) {
    structure.emplace_back(t.selection.definition.text());
    structure.emplace_back(t.selection.effect.text());
  }
  if (!refresh_.update(editor_, {}, std::move(structure), true))
    refresh_.bind_sampled([this] {
      if (!gestureActive()) refresh_values();
    });
}
} // namespace vecto::ui::windows
