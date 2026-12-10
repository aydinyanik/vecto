// Build-time export of the production property schemas. No source-code parsing.
#include "vecto/core/document.hpp"
#include "vecto/core/authored_property.hpp"
#include "vecto/core/property_definitions.hpp"
#include "vecto/core/physics_motor.hpp"
#include "vecto/core/physics_constraint_channels.hpp"
#include "previews.hpp"
#include <QtCore/QFile>
#include <QtCore/QFileInfo>
#include <QtCore/QJsonArray>
#include <QtCore/QJsonDocument>
#include <QtCore/QJsonObject>
#include <cstdio>
#include <limits>
#include <type_traits>
#include "vecto/core/physics.hpp"
#include "vecto/core/physics_force.hpp"
#include "vecto/core/rope.hpp"
#include "vecto/core/appearance.hpp"

namespace {
QString text(std::string_view value) { return QString::fromUtf8(value.data(), qsizetype(value.size())); }
QString title(QString id) {
  id.replace('.', ' '); id.replace('_', ' ');
  if (!id.isEmpty()) id[0] = id[0].toUpper();
  return id;
}
template<class T>
void component(QJsonArray& result, QString id, const T&, double low, double high) {
  constexpr bool numeric = std::is_arithmetic_v<T> && !std::is_same_v<T, bool>;
  QJsonObject property{{"id", id}, {"label", title(id.section(".item.", -1))},
      {"type", std::is_same_v<T, bool> ? "Boolean" : std::is_enum_v<T> ? "Choice" : numeric ? "Number" :
               std::is_same_v<T, std::string> ? "Text" : "Color"}};
  if constexpr (numeric) { property.insert("minimum", low); property.insert("maximum", high); }
  result.append(property);
}
} // namespace

int main(int argc, char** argv) {
  if (argc != 2) { std::fputs("Usage: vecto-help-catalog <output.json>\n", stderr); return 1; }
  using namespace vecto::core;
  QJsonArray result;
  for (const auto& definition : property_definitions()) {
    const char* type = "Text";
    switch (definition.type) {
      case PropertyType::number: type = "Number"; break;
      case PropertyType::boolean: type = "Boolean"; break;
      case PropertyType::color: type = "Color"; break;
      case PropertyType::visibility: case PropertyType::alignment: type = "Choice"; break;
      case PropertyType::string: break;
    }
    QJsonObject property{{"id", text(definition.id)}, {"label", text(definition.label)}, {"type", type}};
    if (!definition.choices.empty()) {
      property.insert("type", "Choice");
      property.insert("choices", QJsonArray::fromStringList(QString::fromStdString(definition.choices).split('|')));
    } else if (definition.type == PropertyType::number &&
               (definition.minimum != -1000000 || definition.maximum != 1000000)) {
      // Omit unspecified presentation bounds, which are not document validation.
      property.insert("minimum", definition.minimum); property.insert("maximum", definition.maximum);
    }
    result.append(property);
  }
  const EffectEntry effect;
  for (const auto& field : kPhysicsNumbers)
    result.append(QJsonObject{{"id", text(field.id)}, {"label", text(field.label)}, {"type", "Number"},
                               {"minimum", field.minimum}, {"maximum", field.maximum}});
  for (const auto& field : kRopeNumbers) {
    if (std::string_view(field.id) == kRopeStretchiness) continue; // Already in the shared property definitions.
    result.append(QJsonObject{{"id", field.id}, {"label", field.label}, {"type", "Number"},
                              {"minimum", field.low}, {"maximum", field.high}});
  }
  const auto numbers = [&](const auto& fields) {
    for (const auto id : fields)
      result.append(QJsonObject{{"id", text(id)}, {"label", title(text(id).section('.', 2))}, {"type", "Number"}});
  };
  numbers(kForceProperties); numbers(kMotorProperties); numbers(kConstraintNumbers);
#define FIELD(ID, MEMBER, PRESENT, ELIGIBLE, LOW, HIGH) \
  component(result, QStringLiteral("effect.item.") + QStringLiteral(ID), effect.MEMBER, double(LOW), double(HIGH));
#include "vecto/core/effect_animation_fields.inc"
#undef FIELD
  const FillMaterialIntent material;
#define FIELD(ID, MEMBER, PRESENT, VALUE, LOW, HIGH, SDF) \
  component(result, QStringLiteral("appearance.entry.item.material.") + QStringLiteral(ID), material.MEMBER, double(LOW), double(HIGH));
#include "vecto/core/material_animation_fields.inc"
#undef FIELD
  const PathLengthMaterialIntent path_material;
#define FIELD(ID, MEMBER, PRESENT, VALUE, LOW, HIGH, SDF) \
  component(result, QStringLiteral("appearance.entry.item.path_material.") + QStringLiteral(ID), path_material.MEMBER, double(LOW), double(HIGH));
#include "vecto/core/path_material_animation_fields.inc"
#undef FIELD
  const AppearanceEntry entry;
  constexpr auto largest = std::numeric_limits<double>::max();
#define STROKE_FIELD(MEMBER, LOW, HIGH) \
  component(result, QStringLiteral("appearance.entry.item.stroke.") + QStringLiteral(#MEMBER), entry.MEMBER, double(LOW), double(HIGH));
#include "vecto/core/stroke_animation_fields.inc"
#undef STROKE_FIELD
#define APPEARANCE_FIELD(MEMBER, LOW, HIGH) \
  component(result, QStringLiteral("appearance.entry.item.compositing.") + QStringLiteral(#MEMBER), entry.MEMBER, double(LOW), double(HIGH));
#include "vecto/core/appearance_compositing_animation_fields.inc"
#undef APPEARANCE_FIELD
  const StrokeWidthKnot knot;
#define WIDTH_FIELD(MEMBER, LOW, HIGH) \
  component(result, QStringLiteral("appearance.entry.item.width.point.item.") + QStringLiteral(#MEMBER), knot.MEMBER, double(LOW), double(HIGH));
#include "vecto/core/stroke_width_animation_fields.inc"
#undef WIDTH_FIELD
  component(result, "appearance.entry.item.dash.item.length", 0.0, 0.01, largest);
  for (const auto* prefix : {"appearance.entry.item", "appearance.entry.item.stop.item", "appearance.entry.item.path_stop.item"}) {
    component(result, QString(prefix) + ".color", entry.color, 0, 1);
    for (const auto* channel : {"lightness", "chroma", "hue", "alpha"})
      result.append(QJsonObject{{"id", QString(prefix) + ".color.component." + channel},
                                {"label", title(channel)}, {"type", "Number"}});
    if (QString(prefix).endsWith("stop.item")) {
      component(result, QString(prefix) + ".offset", 0.0, 0, 1);
      component(result, QString(prefix) + ".interpolation", GradientStopInterpolation::linear, 0, 0);
      component(result, QString(prefix) + ".midpoint", 0.5, kGradientMidpointMinimum, kGradientMidpointMaximum);
    }
  }
  // Audio addresses carry document-local IDs; export the canonical schema, just
  // like visual effects, so a new parameter cannot silently miss tooltip checks.
  for (const auto* property : authored_property_descriptors()) {
    if (!property->id.starts_with("audio_fx.") && !property->id.starts_with("audio_chain.") &&
        !property->id.starts_with("audio_probe.") && !property->id.starts_with("particles3d.look_life.stop.") &&
        !property->id.starts_with("profile.particle-size-life.") && !property->id.starts_with("profile.particle-opacity-life.")) continue;
    const auto id = text(property->id).replace('*', QStringLiteral("item"));
    QJsonObject item{{"id", id}, {"label", title(id.section(".item.", -1))},
        {"type", property->type == AnimationValueType::color ? "Color" : property->type == AnimationValueType::boolean ? "Boolean" :
                 (property->type == AnimationValueType::integer && property->step) ||
                 property->type == AnimationValueType::text ? "Choice" : "Number"}};
    if (property->type != AnimationValueType::boolean && property->type != AnimationValueType::text) {
      item.insert("minimum", property->minimum); item.insert("maximum", property->maximum);
    }
    result.append(item);
    if(property->type==AnimationValueType::color && property->id.starts_with("particles3d.look_life.stop."))
      for(const auto* channel:{"lightness","chroma","hue","alpha"})
        result.append(QJsonObject{{"id",id+".component."+channel},{"label",title(channel)},{"type","Number"}});
  }
  for (const auto* id : {"canvas.selection.resize", "canvas.selection.rotate", "view.isolate", "view.isolate_hierarchy", "view.isolation.turn_off", "view.isolation.dismiss"})
    result.append(QJsonObject{{"id", id}, {"label", title(id)}, {"type", "Command"}});
  QFile output(QString::fromLocal8Bit(argv[1]));
  const auto previews = primitive_help_previews(QFileInfo(output).absolutePath() + "/previews");
  const auto data = QJsonDocument(QJsonObject{{"properties", result}, {"primitives", previews}})
      .toJson(QJsonDocument::Indented);
  if (!output.open(QIODevice::WriteOnly) || output.write(data) != data.size()) {
    std::fputs("Cannot write help property catalog\n", stderr); return 1;
  }
  return 0;
}
