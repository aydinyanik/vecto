// Included by authored_properties.cpp: parameters of procedural objects
// (deformers, Generate kinds, point generators and clouds, Effectors, Fields and
// Fluid), generated from the VECTO_PARAMETER tables that procedural_animation_base
// and the editors share. An address may have several table entries for different
// kinds (Random and Spline Effector seeds); its descriptor tries them in table
// order, as the legacy chain did, and its range spans them while each entry
// clamps or rejects against its own. Flow Trails add their generate.line_join to
// the Path Offset/Outline entry. Particle colors, bursts and prototype weights
// are particle components (particle_authored_properties.inc).
namespace procedural {

constexpr double limit = (std::numeric_limits<double>::max)();
constexpr double positive = (std::numeric_limits<double>::min)();

struct Channel final {
  std::string_view id;
  AnimationValueType type;
  double minimum, maximum;
  std::optional<AnimationValue> (*read)(const Document&, const Uuid&) noexcept;
  // nullopt when the owner is not of this entry's kind.
  std::optional<bool> (*write)(Document&, const Uuid&, const AnimationValue&);
};

template <class Intent> constexpr auto kind_of(const Intent& value) noexcept {
  if constexpr (requires { value.kind; }) return value.kind;
  else return 0;
}

// Binds `value`, `kind` and `Kind` for the table's member and kind expressions.
#define VECTO_PROCEDURAL_OWNER                                   \
  auto* found = find_in<VECTO_PROCEDURAL_INTENT>(document, owner); \
  if (!found) return std::nullopt;                               \
  auto& value = *found;                                          \
  [[maybe_unused]] const auto kind = kind_of(value);             \
  using Kind [[maybe_unused]] = decltype(kind);
#define VECTO_PROCEDURAL_CHANNEL(P, TYPE, L, H, E, READ, WRITE)                                    \
  Channel{P, AnimationValueType::TYPE, double(L), double(H),                                        \
      [](const Document& document, const Uuid& owner) noexcept -> std::optional<AnimationValue> {   \
        VECTO_PROCEDURAL_OWNER                                                                      \
        if (!(E)) return std::nullopt;                                                              \
        return READ;                                                                                \
      },                                                                                            \
      [](Document& document, const Uuid& owner, const AnimationValue& sample) -> std::optional<bool> { \
        VECTO_PROCEDURAL_OWNER                                                                      \
        if (!(E)) return std::nullopt;                                                              \
        WRITE                                                                                       \
      }},
#define VECTO_PARAMETER_NUMBER(P, M, L, H, E)                       \
  VECTO_PROCEDURAL_CHANNEL(P, number, L, H, E, value.M,             \
      value.M = std::clamp(std::get<double>(sample), double(L), double(H)); return true;)
#define VECTO_PARAMETER_INTEGER(P, M, L, H, E)                                                   \
  VECTO_PROCEDURAL_CHANNEL(P, integer, L, H, E, static_cast<std::int64_t>(value.M),              \
      const auto number = std::get<std::int64_t>(sample);                                        \
      if (number < std::int64_t(L) || number > std::int64_t(H)) return false;                   \
      value.M = static_cast<decltype(value.M)>(number); return true;)
#define VECTO_PARAMETER_BOOL(P, M, E) \
  VECTO_PROCEDURAL_CHANNEL(P, boolean, 0, 0, E, value.M, value.M = std::get<bool>(sample); return true;)
#define VECTO_PARAMETER_CHOICE(P, M, NAME, PARSE, E)                                       \
  VECTO_PROCEDURAL_CHANNEL(P, text, 0, 0, E, std::string(NAME(value.M)),                   \
      const auto parsed = PARSE(std::get<std::string>(sample));                            \
      if (!parsed) return false;                                                           \
      value.M = *parsed; return true;)

constexpr Channel kChannels[]{
#define VECTO_PROCEDURAL_INTENT FluidIntent
#include "vecto/core/fluid_animation_properties.inc"
#undef VECTO_PROCEDURAL_INTENT
#define VECTO_PROCEDURAL_INTENT BendIntent
#include "vecto/core/deformer_animation_properties.inc"
#undef VECTO_PROCEDURAL_INTENT
#define VECTO_PROCEDURAL_INTENT PointGeneratorIntent
#include "vecto/core/point_display_animation_properties.inc"
#undef VECTO_PROCEDURAL_INTENT
#define VECTO_PROCEDURAL_INTENT PointCloudIntent
#include "vecto/core/point_cloud_animation_properties.inc"
#undef VECTO_PROCEDURAL_INTENT
#define VECTO_PROCEDURAL_INTENT EffectorIntent
#include "vecto/core/effector_animation_properties.inc"
#undef VECTO_PROCEDURAL_INTENT
#define VECTO_PROCEDURAL_INTENT FieldIntent
#include "vecto/core/field_animation_properties.inc"
#undef VECTO_PROCEDURAL_INTENT
#define VECTO_PROCEDURAL_INTENT GenerateModifierIntent
#include "vecto/core/generate_animation_properties.inc"
    VECTO_PARAMETER_CHOICE(kGenerateLineJoin, line_join, generate_line_join_name, parse_generate_line_join,
                           kind == Kind::flow_trails)
#undef VECTO_PROCEDURAL_INTENT
};
#undef VECTO_PARAMETER_NUMBER
#undef VECTO_PARAMETER_INTEGER
#undef VECTO_PARAMETER_BOOL
#undef VECTO_PARAMETER_CHOICE
#undef VECTO_PROCEDURAL_CHANNEL
#undef VECTO_PROCEDURAL_OWNER

// Start/end pairs that normalize_procedural_ranges reorders.
enum class RangePair : std::uint8_t { none, bend, effector_spline, field_path, packing_scale, packing_rotation };

struct Group final {
  std::array<const Channel*, 2> channels{};
  RangePair range{RangePair::none};
  bool range_end{};
};

constexpr std::pair<RangePair, bool> range_of(std::string_view id) noexcept {
  if (id == kBendStart || id == kBendEnd) return {RangePair::bend, id == kBendEnd};
  if (id == kEffectorSplineStart || id == kEffectorSplineEnd)
    return {RangePair::effector_spline, id == kEffectorSplineEnd};
  if (id == kFieldPathStart || id == kFieldPathEnd) return {RangePair::field_path, id == kFieldPathEnd};
  if (id == "packing.minimum_scale" || id == "packing.maximum_scale")
    return {RangePair::packing_scale, id == "packing.maximum_scale"};
  if (id == "packing.rotation_min" || id == "packing.rotation_max")
    return {RangePair::packing_rotation, id == "packing.rotation_max"};
  return {};
}

constexpr std::size_t group_count() noexcept {
  std::size_t count = 0;
  for (std::size_t i = 0; i < std::size(kChannels); ++i) {
    bool first = true;
    for (std::size_t j = 0; j < i && first; ++j) first = kChannels[j].id != kChannels[i].id;
    count += first ? 1 : 0;
  }
  return count;
}

// Groups entries by address in first-appearance order; a constant-evaluation
// error marks a third entry or entries of different types for one address.
constexpr auto make_groups() {
  std::array<Group, group_count()> groups{};
  std::size_t used = 0;
  for (const auto& channel : kChannels) {
    auto group = std::ranges::find_if(groups.begin(), groups.begin() + used,
                                       [&](const Group& entry) { return entry.channels[0]->id == channel.id; });
    if (group == groups.begin() + used) {
      *group = {{&channel, nullptr}, range_of(channel.id).first, range_of(channel.id).second};
      ++used;
    } else if (group->channels[1] || group->channels[0]->type != channel.type) {
      throw "procedural address entries must share one type, at most two per address";
    } else {
      group->channels[1] = &channel;
    }
  }
  return groups;
}
constexpr auto kGroups = make_groups();

const Group& group_of(const PropertyBinding& binding) noexcept {
  return *static_cast<const Group*>(binding.property->context);
}
std::optional<AnimationValue> read_group(const PropertyBinding& binding, const Document& document,
                                         const Uuid& owner) noexcept {
  for (const auto* channel : group_of(binding).channels)
    if (channel)
      if (auto value = channel->read(document, owner)) return value;
  return std::nullopt;
}
bool write_group(const PropertyBinding& binding, Document& document, const Uuid& owner, const AnimationValue& value) {
  for (const auto* channel : group_of(binding).channels)
    if (channel)
      if (const auto written = channel->write(document, owner, value)) return *written;
  return false;
}

constexpr auto make_properties() {
  std::array<AuthoredProperty, kGroups.size()> properties{};
  for (std::size_t i = 0; i < kGroups.size(); ++i) {
    const auto& group = kGroups[i];
    const auto& first = *group.channels[0];
    auto& property = properties[i];
    property.id = first.id;
    property.type = first.type;
    property.minimum = first.minimum;
    property.maximum = first.maximum;
    if (const auto* second = group.channels[1]) {
      property.minimum = std::min(property.minimum, second->minimum);
      property.maximum = std::max(property.maximum, second->maximum);
    }
    // Sampled numbers clamp to their entry's bounds, as before.
    property.clamp = first.type == AnimationValueType::number;
    property.step = animation_property_requires_step(first.id);
    property.read = read_group;
    property.write = write_group;
    property.context = &group;
    if (group.range != RangePair::none) property.finalize = SampleFinalize::procedural_range;
  }
  return properties;
}

}  // namespace procedural

constexpr auto kProceduralProperties = procedural::make_properties();
