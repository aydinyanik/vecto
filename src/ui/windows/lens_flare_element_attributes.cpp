#include "lens_flare_element_controls.hpp"
#include "attribute_help.hpp"
#include "collapsible_attribute_section.hpp"
#include "lens_flare_texture_thumbnails.hpp"
#include "object_reference_picker.hpp"
#include "mixed_value_widgets.hpp"
#include "property_reset.hpp"
#include "../numeric_field.hpp"
#include "../numeric_field_factory.hpp"
#include "vecto/core/editor_services.hpp"
#include <QtCore/QSignalBlocker>
#include <QtGui/QIcon>
#include <QtGui/QPixmap>
#include <QtWidgets/QComboBox>
#include <QtWidgets/QHBoxLayout>
#include <QtWidgets/QLabel>
#include <algorithm>
#include <array>
#include <cmath>
#include <vector>

// The selected element's attribute rows, part of LensFlareElementControls: the shared
// numeric fields in paired rows, the Textured element's Texture and Image, and the
// LF-7 groups (the ray block, a Glow's hole and colour, a ghost's fill) in folds.
namespace vecto::ui::windows {
namespace {
QString text(std::string_view value) { return QString::fromUtf8(value.data(), qsizetype(value.size())); }

std::optional<std::size_t> index_of(const std::vector<core::LensFlareElement>& elements, const core::Uuid& id) {
  const auto found = std::ranges::find(elements, id, &core::LensFlareElement::id);
  if (found == elements.end()) return std::nullopt;
  return std::size_t(found - elements.begin());
}

QString element_label(const core::LensFlareElement& element) {
  if (!element.name.empty()) return QString::fromStdString(element.name);
  return text(core::lens_flare_element_kind_labels[std::size_t(element.kind)]);
}

using Row = std::array<std::string_view, 2>;

// Display order: related values share one row (radius pairs, from/to ranges,
// blades with roundness, the rim clip with its softness, the dirt mask's reveal
// with its contrast and its scattering with its veil, a value with its light-motion
// behaviour). A row whose fields do not apply to this kind is skipped.
constexpr std::array<Row, 43> kRows{{
    {"amount", ""},
    {"core_radius", "halo_radius"},
    {"halo", "falloff"},
    {"axis", "length"},
    {"axis", "radius"},
    {"aspect", "angle"},
    {"aspect", ""},
    {"ring_width", "ring_side_falloff"},
    {"streaks", "streak_count"},
    {"streak_length", "streak_thickness"},
    {"streak_rainbow", "streak_motion"},
    {"moon_phase", ""},
    {"ghost_threshold", "ghost_knee"},
    {"highlight_recovery", "source_color"},
    {"ghost_blur", "curvature"},
    {"bounces", "bounce_scale"},
    {"bounce_energy", "flare_lights"},
    {"arc_start", "arc_end"},
    {"arc_softness", "softness"},
    {"folds", "depth"},
    {"rays", "ray_motion"},
    {"speed", "motion_twinkle"},
    {"length", "thickness"},
    {"taper", "angle"},
    {"stretch", "length_growth"},
    {"count", "seed"},
    {"axis_from", "axis_to"},
    {"size_from", "size_to"},
    {"blades", "roundness"},
    {"rotation", "softness"},
    {"edge", "fill"},
    {"clip", "clip_softness"},
    {"side_falloff", "coating_shift"},
    {"lens_sweep", ""},
    {"chromatic_spread", "chromatic_growth"},
    {"edge_wobble", "variation"},
    {"size_dims", "dirt_influence"},
    {"reveal", "contrast"},
    {"spread", "veil"},
    {"highlights", "sharpness"},
    {"reach", "drift"},
    {"shimmer", "shimmer_speed"},
    {"occlusion_response", ""},
}};

// The LF-7 ray block (rays, a Glow's hole and colour, a Chroma Fan's wedge): in a fold
// below the element's own rows, except on a Chroma Fan, whose wedge it is. Face Light
// sits beside the cone's softness. Variation is a ray kind's Length Jitter here.
constexpr std::array<Row, 15> kBlockRows{{
    {"inner_radius", "inner_softness"},
    {"offset", "follow"},
    {"asymmetry", ""},
    {"chromatic_split", "glow_width"},
    {"break_up", "break_size"},
    {"break_spread", "break_growth"},
    {"break_slide", "break_edge"},
    {"cone_direction", "cone_spread"},
    {"cone_softness", "face_light"},
    {"cone_focus", ""},
    {"fog", "fog_scale"},
    {"fog_drift", ""},
    {"ray_softness", "rainbow"},
    {"variation", "thickness_jitter"},
    {"complexity", "evolution"},
}};

// Rows shown only when both fields act on the kind (a Chroma Fan's Axis Position and
// Length, a Glow's Aspect and Angle, a Hoop's Arc Softness and Softness); otherwise the
// fields keep their usual rows.
constexpr std::array<Row, 3> kBothRows{{{"axis", "length"}, {"aspect", "angle"}, {"arc_softness", "softness"}}};

bool both_only(const Row& row) {
  return std::ranges::find(kBothRows, row) != kBothRows.end();
}

bool in_block(std::string_view field) {
  return std::ranges::any_of(kBlockRows, [&](const Row& row) { return row[0] == field || row[1] == field; });
}

void add_pair(QVBoxLayout& layout, QWidget* first, QWidget* second, QWidget* owner) {
  if (!first && !second) return;
  if (!first || !second) {
    layout.addWidget(first ? first : second);
    return;
  }
  auto* row = new QWidget(owner);
  auto* row_layout = new QHBoxLayout(row);
  row_layout->setContentsMargins(0, 0, 0, 0);
  row_layout->setSpacing(5);
  row_layout->addWidget(first, 1);
  row_layout->addWidget(second, 1);
  layout.addWidget(row);
}

} // namespace

QVBoxLayout* LensFlareElementControls::fold(QVBoxLayout& layout, const QString& title) {
  const auto group = add_attribute_group(&layout, title, this);
  if (const auto found = folds_.find(group.section->sectionKey()); found != folds_.end())
    group.section->setExpanded(found->second);
  return group.column;
}

void LensFlareElementControls::build_attributes(QVBoxLayout& layout, const E& element) {
  using Kind = core::LensFlareElementKind;
  auto* title = new QLabel(element_label(element));
  title->setObjectName(QStringLiteral("LensFlareSelectedElement"));
  layout.addWidget(title);
  if (element.kind == Kind::textured) {
    layout.addWidget(texture_choice(false));
    layout.addWidget(texture_image());
  }

  const auto applies = [&](std::string_view name) {
    for (const auto& property : core::lens_flare_element_properties())
      if (property.field == name) return core::lens_flare_family_applies(property.family, element.kind);
    return false;
  };
  const bool block = applies("inner_radius");
  const auto field_for = [&](std::string_view name) -> QWidget* {
    // Texture is a choice of library textures (texture_choice), not a number; Face
    // Light a switch.
    if (name.empty() || name == "texture") return nullptr;
    if (name == "face_light") return core::lens_flare_faces_light(element.kind) ? face_light_toggle() : nullptr;
    for (const auto& property : core::lens_flare_element_properties())
      if (property.field == name && core::lens_flare_family_applies(property.family, element.kind))
        return number(property, core::lens_flare_element_default(element.kind, property),
                      core::lens_flare_element_label(element.kind, property));
    for (const auto& property : core::lens_flare_element_integers())
      if (property.field == name && core::lens_flare_family_applies(property.family, element.kind))
        return integer(property);
    return nullptr;
  };
  // A field the ray block shows, or an earlier row already showed (a Hoop's Softness
  // beside its Arc Softness), is not repeated among the element's own rows.
  std::vector<std::string_view> shown;
  // The fields Use Lens Aperture overrides on the kinds that have it.
  std::vector<ui::NumericField*> aperture_fields;
  const bool has_aperture = core::lens_flare_uses_aperture(element.kind);
  const auto main_field = [&](std::string_view name) -> QWidget* {
    if ((block && in_block(name)) || std::ranges::find(shown, name) != shown.end()) return nullptr;
    auto* field = field_for(name);
    if (field) shown.push_back(name);
    if (field && has_aperture && (name == "blades" || name == "roundness" || name == "rotation"))
      aperture_fields.push_back(dynamic_cast<ui::NumericField*>(field));
    return field;
  };
  for (const auto& row : kRows) {
    const auto& [first_name, second_name] = row;
    if (both_only(row) && !(applies(first_name) && applies(second_name))) continue;
    auto* first = main_field(first_name);
    add_pair(layout, first, main_field(second_name), this);
  }
  const bool tinted = element.kind == Kind::lens_dirt || element.kind == Kind::textured;
  layout.addWidget(color(tinted ? QStringLiteral("Tint") : QStringLiteral("Color")));
  // Ghost Chain: along the chain; Lens Orbs: across the orbs (empty by default).
  if (element.kind == Kind::ghost_chain || element.kind == Kind::image_ghost)
    layout.addWidget(ramp(core::make_lens_flare_element(element.kind).ramp, {}));
  if (element.kind == Kind::lens_orbs) layout.addWidget(ramp({}, {}));
  if (has_aperture) {
    layout.addWidget(aperture_toggle());
    // A mixed selection stays editable: the edit still reaches the elements with it off.
    updates_.push_back([this, aperture_fields](const std::vector<LensFlareTarget>& entries) {
      const auto* first = selected(entries.front());
      if (!first) return;
      const auto index = *index_of(entries.front().settings.elements, first->id);
      const bool overridden = std::ranges::all_of(entries, [&](const auto& t) {
        return t.settings.elements[index].use_aperture;
      });
      const QVariant note = overridden ? QVariant(QStringLiteral("effect.item.lens_flare.element.item.aperture_override"))
                                       : QVariant();
      for (auto* field : aperture_fields) {
        field->setEnabled(!overridden);
        field->editor()->setProperty(attribute_help_override_key, note);
      }
    });
  }
  if (core::lens_flare_faces_light(element.kind) && !applies("cone_spread")) layout.addWidget(face_light_toggle());

  if (block) {
    // LF-7: the ray block in a fold (a Chroma Fan shows it as its own rows).
    QVBoxLayout* rows = &layout;
    if (element.kind == Kind::glow) rows = fold(layout, QStringLiteral("Hole and Color"));
    else if (element.kind != Kind::chroma_fan) rows = fold(layout, QStringLiteral("Rays"));
    for (const auto& [first_name, second_name] : kBlockRows)
      add_pair(*rows, field_for(first_name), field_for(second_name), this);
    const auto caption = element.kind == Kind::glow ? QStringLiteral("Color Over Radius")
        : element.kind == Kind::chroma_fan ? QStringLiteral("Color Along Fan") : QStringLiteral("Color Along Ray");
    rows->addWidget(ramp({}, caption));
  }
  if (core::lens_flare_uses_texture(element.kind) && element.kind != Kind::textured) {
    // LF-7: a ghost's body: Fill Gradient and a Texture (or document image) inside.
    auto* rows = fold(layout, QStringLiteral("Fill"));
    for (const auto& property : core::lens_flare_element_properties())
      if (property.field == "fill_gradient")
        rows->addWidget(number(property, core::lens_flare_element_default(element.kind, property), {}));
    rows->addWidget(texture_choice(true));
    rows->addWidget(texture_image());
  }
  layout.addWidget(response());
}

QWidget* LensFlareElementControls::number(const core::LensFlareElementProperty& spec, double default_value,
                                          std::string_view kind_label) {
  const auto label = text(kind_label.empty() ? spec.label : kind_label);
  const double step = spec.display_scale == 1. && spec.maximum <= 10. ? .05 : 1.;
  auto* wrapper = ui::make_numeric_field(label, default_value * spec.display_scale,
      {.accessible_name = QStringLiteral("Lens Flare Element ") + label, .minimum = spec.minimum * spec.display_scale,
       .maximum = spec.maximum * spec.display_scale, .decimals = 2, .step = step, .suffix = text(spec.suffix)}, this);
  auto* field = wrapper->editor();
  const std::string id(spec.field);
  field->setObjectName(QStringLiteral("lens_flare.element.") + text(spec.field));
  bindings_.leading(editor_, field, {.animatable = true, .addresses = [this, id] { return addresses(id); },
      .property = std::string("lens_flare.element.") + id}, host_.changed, host_.failed, this);
  updates_.push_back([this, field, &spec](const std::vector<LensFlareTarget>& entries) {
    const auto* first = selected(entries.front());
    if (!first) return;
    const auto index = *index_of(entries.front().settings.elements, first->id);
    const double value = (*first).*spec.member;
    const bool mixed = std::ranges::any_of(entries, [&](const auto& t) {
      return t.settings.elements[index].*spec.member != value;
    });
    set_numeric_mixed(*field, mixed, value * spec.display_scale);
  });
  connect(field, qOverload<double>(&QDoubleSpinBox::valueChanged), this, [this, &spec](double value) {
    if (refreshing_) return;
    const double clamped = std::clamp(value / spec.display_scale, spec.minimum, spec.maximum);
    host_.stream(element_patch([&](auto& patch) { patch.*spec.patch = clamped; }));
  });
  connect(field, &QDoubleSpinBox::editingFinished, this, [this] { host_.commit(); });
  field->setEditingCanceledCallback([this] { host_.cancel(); });
  return wrapper;
}

QWidget* LensFlareElementControls::integer(const core::LensFlareElementInteger& spec) {
  const auto label = text(spec.label);
  auto* wrapper = ui::make_numeric_field(label, spec.default_value,
      {.accessible_name = QStringLiteral("Lens Flare Element ") + label, .minimum = double(spec.minimum),
       .maximum = double(spec.maximum), .decimals = 0, .step = 1}, this);
  auto* field = wrapper->editor();
  const std::string id(spec.field);
  field->setObjectName(QStringLiteral("lens_flare.element.") + text(spec.field));
  bindings_.leading(editor_, field, {.animatable = true, .addresses = [this, id] { return addresses(id); },
      .property = std::string("lens_flare.element.") + id}, host_.changed, host_.failed, this);
  updates_.push_back([this, field, &spec](const std::vector<LensFlareTarget>& entries) {
    const auto* first = selected(entries.front());
    if (!first) return;
    const auto index = *index_of(entries.front().settings.elements, first->id);
    const auto value = (*first).*spec.member;
    const bool mixed = std::ranges::any_of(entries, [&](const auto& t) {
      return t.settings.elements[index].*spec.member != value;
    });
    set_numeric_mixed(*field, mixed, double(value));
  });
  connect(field, qOverload<double>(&QDoubleSpinBox::valueChanged), this, [this, &spec](double value) {
    if (refreshing_) return;
    auto rounded = std::clamp<std::int32_t>(std::int32_t(std::lround(value)), spec.minimum, spec.maximum);
    // Blades 1 and 2 are not polygons: step over them to a triangle or a circle.
    if (spec.member == &E::blades && rounded > 0 && rounded < 3) rounded = value > 1.5 ? 3 : 0;
    host_.stream(element_patch([&](auto& patch) { patch.*spec.patch = rounded; }));
  });
  connect(field, &QDoubleSpinBox::editingFinished, this, [this] { host_.commit(); });
  field->setEditingCanceledCallback([this] { host_.cancel(); });
  return wrapper;
}

// Textured (LF-5): the library texture by name with its thumbnail. A Step-keyed
// integer channel ("texture"), so the choice holds between keys. Ghosts (LF-7) list
// None first (texture -1: the plain fill).
QWidget* LensFlareElementControls::texture_choice(bool with_none) {
  const int none_rows = with_none ? 1 : 0;
  auto* field = new QComboBox(this);
  field->setObjectName(QStringLiteral("lens_flare.element.texture"));
  field->setAccessibleName(QStringLiteral("Lens Flare Element Texture"));
  field->setIconSize(QSize(28, 28));
  field->setMaxVisibleItems(12);
  field->setPlaceholderText(QString(QChar(0x2014)));
  if (with_none) {
    // An empty icon keeps None's text in line with the thumbnails' labels.
    QPixmap blank(field->iconSize());
    blank.fill(Qt::transparent);
    field->addItem(QIcon(blank), QStringLiteral("None"));
  }
  for (std::size_t index = 0; index < core::kLensFlareOpticalTextures; ++index)
    field->addItem(lens_flare_optical_icon(index), text(core::lens_flare_optical_texture_labels[index]));
  bindings_.leading(editor_, field, {.animatable = true, .addresses = [this] { return addresses("texture"); },
      .property = "lens_flare.element.texture"}, host_.changed, host_.failed, this);
  updates_.push_back([this, field, none_rows](const std::vector<LensFlareTarget>& entries) {
    const auto* first_texture = selected(entries.front());
    if (!first_texture) return;
    const auto index = *index_of(entries.front().settings.elements, first_texture->id);
    const bool mixed = std::ranges::any_of(entries, [&](const auto& t) {
      return t.settings.elements[index].texture != first_texture->texture;
    });
    const QSignalBlocker blocker(field);
    field->setProperty("vectoMixed", mixed);
    field->setCurrentIndex(mixed ? -1 : int(first_texture->texture) + none_rows);
  });
  connect(field, qOverload<int>(&QComboBox::currentIndexChanged), this, [this, none_rows](int value) {
    if (refreshing_ || value < 0) return;
    host_.apply(element_patch([&](auto& patch) { patch.texture = std::int32_t(value - none_rows); }));
  });
  bind_property_default(field, std::int32_t{with_none ? -1 : 0}, [this](std::int32_t value) {
    host_.apply(element_patch([&](auto& patch) { patch.texture = value; }));
  });
  auto* row = new QWidget(this);
  auto* row_layout = new QHBoxLayout(row);
  row_layout->setContentsMargins(0, 0, 0, 0);
  row_layout->setSpacing(5);
  auto* caption = new QLabel(QStringLiteral("Texture"), row);
  caption->setBuddy(field);
  row_layout->addWidget(caption);
  row_layout->addWidget(field, 1);
  return row;
}

// Textured (LF-5): a document image drawn instead of the Texture (None: the Texture);
// inside every ghost of a Ghost Chain, Iris or Lens Orbs (LF-7). A Step-keyed
// reference ("image"), picked from the canvas or Object Manager.
QWidget* LensFlareElementControls::texture_image() {
  auto* field = make_object_reference_picker(editor_, this, QStringLiteral("lens_flare.element.image"),
      QStringLiteral("Image"), [this](std::optional<core::Uuid> value) {
        host_.apply(element_patch([&](auto& patch) { patch.image = value; }));
      });
  field->setLabels(QStringLiteral("Image"), QStringLiteral("Texture"),
                   QStringLiteral("Pick an image from the canvas or Object Manager to draw instead of the Texture"),
                   QStringLiteral("Clear the image and draw the Texture"));
  bindings_.leading(editor_, field, {.animatable = true, .addresses = [this] { return addresses("image"); },
      .property = "lens_flare.element.image"}, host_.changed, host_.failed, this);
  updates_.push_back([this, field](const std::vector<LensFlareTarget>& entries) {
    const auto* first = selected(entries.front());
    if (!first) return;
    const auto index = *index_of(entries.front().settings.elements, first->id);
    field->setReference(first->image);
    field->setMixed(std::ranges::any_of(entries, [&](const auto& t) {
      return t.settings.elements[index].image != first->image;
    }));
  });
  auto* row = new QWidget(this);
  auto* row_layout = new QHBoxLayout(row);
  row_layout->setContentsMargins(0, 0, 0, 0);
  row_layout->setSpacing(5);
  auto* caption = new QLabel(QStringLiteral("Image"), row);
  caption->setBuddy(field);
  row_layout->addWidget(caption);
  row_layout->addWidget(field, 1);
  return row;
}
} // namespace vecto::ui::windows
