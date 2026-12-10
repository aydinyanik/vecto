#include "object_constraint_authored_properties.hpp"

#include "vecto/core/document.hpp"
#include "vecto/core/object_constraint.hpp"

#include <algorithm>
#include <iterator>
#include <type_traits>
#include <string>

namespace vecto::core {
namespace {

// Which tag kinds carry a member: every kind, every kind but IK Chain (channels, space
// and targets), IK Chain settings, or the kinds of one ConstraintTagSettings member.
enum class Scope : std::uint8_t { any, channels, ik, settings };
struct Kinds final {
  Scope scope{Scope::channels};
  ConstraintKindMask kinds{};  // Scope::settings
};
bool in_scope(const ConstraintTag& tag, Kinds kinds) noexcept {
  switch (kinds.scope) {
    case Scope::any: return true;
    case Scope::settings: return (kinds.kinds & constraint_kind_bit(tag.kind)) != 0;
    // A Poses tag has no channels, space or targets.
    default: return tag.kind != ObjectConstraintKind::poses && (tag.kind == ObjectConstraintKind::ik_chain) == (kinds.scope == Scope::ik);
  }
}
// The tag a binding names, provided `owner` owns it and it carries the member.
const ConstraintTag* bound_tag(const Document& document, const PropertyBinding& binding, const Uuid& owner,
                               Kinds scope = {}) noexcept {
  const auto* stack = document.object_constraints.find(owner);
  if (!stack) return nullptr;
  const auto found = std::ranges::find(stack->tags, binding.ids[0], &ConstraintTag::id);
  return found == stack->tags.end() || !in_scope(*found, scope) ? nullptr : &*found;
}
ConstraintTag* bound_tag(Document& document, const PropertyBinding& binding, const Uuid& owner, Kinds scope = {}) {
  if (!bound_tag(std::as_const(document), binding, owner, scope)) return nullptr;
  return document.object_constraints.mutable_tag(binding.ids[0]);
}
template <class Tag>
auto* bound_target(Tag* tag, const PropertyBinding& binding) noexcept {
  using Target = std::conditional_t<std::is_const_v<Tag>, const ConstraintTarget, ConstraintTarget>;
  if (!tag) return static_cast<Target*>(nullptr);
  const auto found = std::ranges::find(tag->targets, binding.ids[1], &ConstraintTarget::id);
  return found == tag->targets.end() ? static_cast<Target*>(nullptr) : &*found;
}

template <auto Member, Scope Of = Scope::channels>
constexpr AuthoredProperty tag_flag(std::string_view id) {
  AuthoredProperty property{id, AnimationValueType::boolean};
  property.read = [](const PropertyBinding& binding, const Document& document,
                     const Uuid& owner) noexcept -> std::optional<AnimationValue> {
    const auto* tag = bound_tag(document, binding, owner, {Of});
    if (!tag) return std::nullopt;
    return Member(*tag);
  };
  property.write = [](const PropertyBinding& binding, Document& document, const Uuid& owner, const AnimationValue& value) {
    auto* tag = bound_tag(document, binding, owner, {Of});
    if (!tag) return false;
    Member(*tag) = std::get<bool>(value);
    return true;
  };
  return property;
}

constexpr AuthoredProperty tag_strength() {
  AuthoredProperty property{"constraint_tag.*.strength", AnimationValueType::number, 0.0, 1.0, true};
  property.read = [](const PropertyBinding& binding, const Document& document,
                     const Uuid& owner) noexcept -> std::optional<AnimationValue> {
    const auto* tag = bound_tag(document, binding, owner, {Scope::any});
    if (!tag) return std::nullopt;
    return tag->strength;
  };
  property.write = [](const PropertyBinding& binding, Document& document, const Uuid& owner, const AnimationValue& value) {
    auto* tag = bound_tag(document, binding, owner, {Scope::any});
    if (!tag) return false;
    tag->strength = std::clamp(std::get<double>(value), 0.0, 1.0);
    return true;
  };
  return property;
}

// A pose's weight on a Poses tag ("constraint_tag.*.pose.*.weight"), 0..1.
constexpr AuthoredProperty pose_weight() {
  AuthoredProperty property{"constraint_tag.*.pose.*.weight", AnimationValueType::number, 0.0, 1.0, true};
  property.read = [](const PropertyBinding& binding, const Document& document,
                     const Uuid& owner) noexcept -> std::optional<AnimationValue> {
    const auto* tag = bound_tag(document, binding, owner, {Scope::settings, constraint_kind_bit(ObjectConstraintKind::poses)});
    if (!tag) return std::nullopt;
    const auto found = std::ranges::find(tag->poses.poses, binding.ids[1], &RigPose::id);
    if (found == tag->poses.poses.end()) return std::nullopt;
    return found->weight;
  };
  property.write = [](const PropertyBinding& binding, Document& document, const Uuid& owner, const AnimationValue& value) {
    auto* tag = bound_tag(document, binding, owner, {Scope::settings, constraint_kind_bit(ObjectConstraintKind::poses)});
    if (!tag) return false;
    const auto found = std::ranges::find(tag->poses.poses, binding.ids[1], &RigPose::id);
    if (found == tag->poses.poses.end()) return false;
    found->weight = std::clamp(std::get<double>(value), 0.0, 1.0);
    return true;
  };
  return property;
}

constexpr AuthoredProperty tag_space() {
  AuthoredProperty property{"constraint_tag.*.space", AnimationValueType::text};
  property.step = true;
  property.read = [](const PropertyBinding& binding, const Document& document,
                     const Uuid& owner) noexcept -> std::optional<AnimationValue> {
    const auto* tag = bound_tag(document, binding, owner);
    if (!tag) return std::nullopt;
    return std::string(object_constraint_space_name(tag->space));
  };
  property.write = [](const PropertyBinding& binding, Document& document, const Uuid& owner, const AnimationValue& value) {
    const auto space = parse_object_constraint_space(std::get<std::string>(value));
    auto* tag = space ? bound_tag(document, binding, owner) : nullptr;
    if (!tag) return false;
    tag->space = *space;
    return true;
  };
  return property;
}

template <auto Member>
constexpr AuthoredProperty target_number(std::string_view id, double minimum, double maximum) {
  AuthoredProperty property{id, AnimationValueType::number, minimum, maximum, true};
  property.read = [](const PropertyBinding& binding, const Document& document,
                     const Uuid& owner) noexcept -> std::optional<AnimationValue> {
    const auto* target = bound_target(bound_tag(document, binding, owner), binding);
    if (!target) return std::nullopt;
    return Member(*target);
  };
  property.write = [](const PropertyBinding& binding, Document& document, const Uuid& owner, const AnimationValue& value) {
    if (!bound_target(bound_tag(std::as_const(document), binding, owner), binding)) return false;
    auto* target = bound_target(bound_tag(document, binding, owner), binding);
    Member(*target) = std::get<double>(value);
    return true;
  };
  return property;
}

template <std::size_t I>
constexpr AuthoredProperty ik_number(std::string_view id) {
  AuthoredProperty property{id, AnimationValueType::number, kIkChainNumbers[I].minimum, kIkChainNumbers[I].maximum, true};
  property.read = [](const PropertyBinding& binding, const Document& document,
                     const Uuid& owner) noexcept -> std::optional<AnimationValue> {
    const auto* tag = bound_tag(document, binding, owner, {Scope::ik});
    if (!tag) return std::nullopt;
    return tag->ik.*kIkChainNumbers[I].member;
  };
  property.write = [](const PropertyBinding& binding, Document& document, const Uuid& owner, const AnimationValue& value) {
    auto* tag = bound_tag(document, binding, owner, {Scope::ik});
    if (!tag) return false;
    tag->ik.*kIkChainNumbers[I].member =
        std::clamp(std::get<double>(value), kIkChainNumbers[I].minimum, kIkChainNumbers[I].maximum);
    return true;
  };
  return property;
}

// ConstraintTagSettings members of the kinds in kConstraintTagNumbers / kConstraintTagBooleans.
template <std::size_t I>
constexpr AuthoredProperty settings_number(std::string_view id) {
  AuthoredProperty property{id, AnimationValueType::number, kConstraintTagNumbers[I].minimum, kConstraintTagNumbers[I].maximum, true};
  property.read = [](const PropertyBinding& binding, const Document& document,
                     const Uuid& owner) noexcept -> std::optional<AnimationValue> {
    const auto* tag = bound_tag(document, binding, owner, {Scope::settings, constraint_kind_bit(kConstraintTagNumbers[I].kind)});
    if (!tag) return std::nullopt;
    return tag->settings.*kConstraintTagNumbers[I].member;
  };
  property.write = [](const PropertyBinding& binding, Document& document, const Uuid& owner, const AnimationValue& value) {
    auto* tag = bound_tag(document, binding, owner, {Scope::settings, constraint_kind_bit(kConstraintTagNumbers[I].kind)});
    if (!tag) return false;
    tag->settings.*kConstraintTagNumbers[I].member = std::clamp(std::get<double>(value), kConstraintTagNumbers[I].minimum, kConstraintTagNumbers[I].maximum);
    return true;
  };
  return property;
}
template <std::size_t I>
constexpr AuthoredProperty settings_flag(std::string_view id) {
  AuthoredProperty property{id, AnimationValueType::boolean};
  property.read = [](const PropertyBinding& binding, const Document& document,
                     const Uuid& owner) noexcept -> std::optional<AnimationValue> {
    const auto* tag = bound_tag(document, binding, owner, {Scope::settings, kConstraintTagBooleans[I].kinds});
    if (!tag) return std::nullopt;
    return tag->settings.*kConstraintTagBooleans[I].member;
  };
  property.write = [](const PropertyBinding& binding, Document& document, const Uuid& owner, const AnimationValue& value) {
    auto* tag = bound_tag(document, binding, owner, {Scope::settings, kConstraintTagBooleans[I].kinds});
    if (!tag) return false;
    tag->settings.*kConstraintTagBooleans[I].member = std::get<bool>(value);
    return true;
  };
  return property;
}
// An enumeration stored by name, Step-sampled.
template <auto Member, auto& Choices, ConstraintKindMask Of>
constexpr AuthoredProperty settings_choice(std::string_view id) {
  AuthoredProperty property{id, AnimationValueType::text};
  property.step = true;
  property.read = [](const PropertyBinding& binding, const Document& document,
                     const Uuid& owner) noexcept -> std::optional<AnimationValue> {
    const auto* tag = bound_tag(document, binding, owner, {Scope::settings, Of});
    if (!tag) return std::nullopt;
    return std::string(Choices[std::size_t(Member(tag->settings))].name);
  };
  property.write = [](const PropertyBinding& binding, Document& document, const Uuid& owner, const AnimationValue& value) {
    const auto index = constraint_choice(Choices, std::get<std::string>(value));
    auto* tag = index ? bound_tag(document, binding, owner, {Scope::settings, Of}) : nullptr;
    if (!tag) return false;
    auto& member = Member(tag->settings);
    member = std::remove_reference_t<decltype(member)>(*index);
    return true;
  };
  return property;
}

// A Stabilize integer stored in ConstraintTagSettings (Step: whole source frames and timestamps).
template <auto Member, std::int64_t Low, std::int64_t High>
constexpr AuthoredProperty stabilize_integer(std::string_view id) {
  AuthoredProperty property{id, AnimationValueType::integer, double(Low), double(High), true};
  property.step = true;
  property.read = [](const PropertyBinding& binding, const Document& document,
                     const Uuid& owner) noexcept -> std::optional<AnimationValue> {
    const auto* tag = bound_tag(document, binding, owner, {Scope::settings, constraint_kind_bit(ObjectConstraintKind::stabilize)});
    if (!tag) return std::nullopt;
    return std::int64_t{Member(tag->settings)};
  };
  property.write = [](const PropertyBinding& binding, Document& document, const Uuid& owner, const AnimationValue& value) {
    auto* tag = bound_tag(document, binding, owner, {Scope::settings, constraint_kind_bit(ObjectConstraintKind::stabilize)});
    const auto* integer = std::get_if<std::int64_t>(&value);
    if (!tag || !integer) return false;
    Member(tag->settings) = std::clamp(*integer, Low, High);
    return true;
  };
  return property;
}
// Source timestamps span the signed 64-bit range a stream may use, kept exact in a double.
constexpr std::int64_t kTimestampLimit = std::int64_t{1} << 53;

constexpr double kOffsetLimit = 1e9;
constexpr double kScaleLimit = 1e6;

constexpr AuthoredProperty kObjectConstraintProperties[]{
    tag_flag<[](auto& tag) -> auto& { return tag.enabled; }, Scope::any>("constraint_tag.*.enabled"),
    tag_strength(),
    tag_space(),
    pose_weight(),
    tag_flag<[](auto& tag) -> auto& { return tag.channels.position_x; }>("constraint_tag.*.position_x"),
    tag_flag<[](auto& tag) -> auto& { return tag.channels.position_y; }>("constraint_tag.*.position_y"),
    tag_flag<[](auto& tag) -> auto& { return tag.channels.rotation; }>("constraint_tag.*.rotation"),
    tag_flag<[](auto& tag) -> auto& { return tag.channels.scale_x; }>("constraint_tag.*.scale_x"),
    tag_flag<[](auto& tag) -> auto& { return tag.channels.scale_y; }>("constraint_tag.*.scale_y"),
    target_number<[](auto& target) -> auto& { return target.weight; }>(
        "constraint_tag.*.target.*.weight", 0.0, kConstraintMaxWeight),
    target_number<[](auto& target) -> auto& { return target.offset_position.x; }>(
        "constraint_tag.*.target.*.offset.x", -kOffsetLimit, kOffsetLimit),
    target_number<[](auto& target) -> auto& { return target.offset_position.y; }>(
        "constraint_tag.*.target.*.offset.y", -kOffsetLimit, kOffsetLimit),
    target_number<[](auto& target) -> auto& { return target.offset_rotation; }>(
        "constraint_tag.*.target.*.offset.rotation", -kOffsetLimit, kOffsetLimit),
    target_number<[](auto& target) -> auto& { return target.offset_scale.x; }>(
        "constraint_tag.*.target.*.offset.scale_x", -kScaleLimit, kScaleLimit),
    target_number<[](auto& target) -> auto& { return target.offset_scale.y; }>(
        "constraint_tag.*.target.*.offset.scale_y", -kScaleLimit, kScaleLimit),
    ik_number<0>("constraint_tag.*.ik.soft_reach"),
    ik_number<1>("constraint_tag.*.ik.max_stretch"),
    ik_number<2>("constraint_tag.*.ik.stretch_distribution"),
    ik_number<3>("constraint_tag.*.ik.min_compression"),
    ik_number<4>("constraint_tag.*.ik.end_follow"),
    ik_number<5>("constraint_tag.*.ik.end_offset"),
    tag_flag<[](auto& tag) -> auto& { return tag.ik.stretch; }, Scope::ik>("constraint_tag.*.ik.stretch"),
    tag_flag<[](auto& tag) -> auto& { return tag.ik.flip_bend; }, Scope::ik>("constraint_tag.*.ik.flip_bend"),
    settings_number<0>("constraint_tag.*.limit.position_x_min"),
    settings_number<1>("constraint_tag.*.limit.position_x_max"),
    settings_number<2>("constraint_tag.*.limit.position_y_min"),
    settings_number<3>("constraint_tag.*.limit.position_y_max"),
    settings_number<4>("constraint_tag.*.limit.rotation_min"),
    settings_number<5>("constraint_tag.*.limit.rotation_max"),
    settings_number<6>("constraint_tag.*.limit.scale_x_min"),
    settings_number<7>("constraint_tag.*.limit.scale_x_max"),
    settings_number<8>("constraint_tag.*.limit.scale_y_min"),
    settings_number<9>("constraint_tag.*.limit.scale_y_max"),
    settings_number<10>("constraint_tag.*.distance.distance"),
    settings_number<11>("constraint_tag.*.distance.minimum"),
    settings_number<12>("constraint_tag.*.distance.maximum"),
    settings_number<13>("constraint_tag.*.path.progress"),
    settings_number<14>("constraint_tag.*.spring.frequency"),
    settings_number<15>("constraint_tag.*.spring.damping"),
    settings_number<16>("constraint_tag.*.spring.max_distance"),
    settings_number<17>("constraint_tag.*.spring.max_angle"),
    settings_number<18>("constraint_tag.*.delay.time"),
    settings_number<19>("constraint_tag.*.chain.frequency_root"),
    settings_number<20>("constraint_tag.*.chain.frequency_tip"),
    settings_number<21>("constraint_tag.*.chain.damping_root"),
    settings_number<22>("constraint_tag.*.chain.damping_tip"),
    settings_number<23>("constraint_tag.*.chain.gravity_root"),
    settings_number<24>("constraint_tag.*.chain.gravity_tip"),
    settings_number<25>("constraint_tag.*.chain.gravity_angle"),
    settings_number<26>("constraint_tag.*.chain.drag"),
    settings_number<27>("constraint_tag.*.chain.max_angle_root"),
    settings_number<28>("constraint_tag.*.chain.max_angle_tip"),
    settings_number<29>("constraint_tag.*.chain.stretch"),
    settings_number<30>("constraint_tag.*.chain.pre_roll"),
    settings_number<31>("constraint_tag.*.landmark.distance"),
    settings_flag<0>("constraint_tag.*.align"),
    settings_flag<1>("constraint_tag.*.follow_stretch"),
    settings_flag<2>("constraint_tag.*.loop"),
    settings_flag<3>("constraint_tag.*.track.hold"),
    settings_flag<4>("constraint_tag.*.track.auto_scale"),
    settings_flag<5>("constraint_tag.*.track.solved_point"),
    settings_choice<[](auto& settings) -> auto& { return settings.axis; }, kConstraintAxisChoices, kConstraintAxisKinds>(
        "constraint_tag.*.axis"),
    settings_choice<[](auto& settings) -> auto& { return settings.distance_mode; }, kConstraintDistanceChoices,
                    constraint_kind_bit(ObjectConstraintKind::distance)>("constraint_tag.*.distance.mode"),
    settings_choice<[](auto& settings) -> auto& { return settings.position_mode; }, kStabilizeModeChoices,
                    constraint_kind_bit(ObjectConstraintKind::stabilize)>("constraint_tag.*.track.position_mode"),
    settings_choice<[](auto& settings) -> auto& { return settings.rotation_mode; }, kStabilizeModeChoices,
                    constraint_kind_bit(ObjectConstraintKind::stabilize)>("constraint_tag.*.track.rotation_mode"),
    stabilize_integer<[](auto& settings) -> auto& { return settings.reference_frame; }, -kTimestampLimit, kTimestampLimit>(
        "constraint_tag.*.track.reference_frame"),
    stabilize_integer<[](auto& settings) -> auto& { return settings.smoothing; }, 0, kStabilizeSmoothingMax>(
        "constraint_tag.*.track.smoothing"),
};
// Each descriptor's id is "constraint_tag.*." + its spec id, in table order.
constexpr bool settings_ids_match() {
  constexpr std::string_view prefix = "constraint_tag.*.";
  std::size_t at = 0;
  while (at < std::size(kObjectConstraintProperties) && kObjectConstraintProperties[at].id != "constraint_tag.*.limit.position_x_min")
    ++at;
  for (const auto& spec : kConstraintTagNumbers) {
    const auto id = kObjectConstraintProperties[at++].id;
    if (!id.starts_with(prefix) || id.substr(prefix.size()) != spec.id) return false;
  }
  for (const auto& spec : kConstraintTagBooleans) {
    const auto id = kObjectConstraintProperties[at++].id;
    if (!id.starts_with(prefix) || id.substr(prefix.size()) != spec.id) return false;
  }
  return true;
}
static_assert(settings_ids_match());
static_assert(kIkChainNumbers[0].id == "ik.soft_reach" && kIkChainNumbers[1].id == "ik.max_stretch" &&
              kIkChainNumbers[2].id == "ik.stretch_distribution" && kIkChainNumbers[3].id == "ik.min_compression" &&
              kIkChainNumbers[4].id == "ik.end_follow" && kIkChainNumbers[5].id == "ik.end_offset" &&
              kIkChainBooleans[0].id == "ik.stretch" && kIkChainBooleans[1].id == "ik.flip_bend");

}  // namespace

std::span<const AuthoredProperty> object_constraint_authored_properties() noexcept { return kObjectConstraintProperties; }

}  // namespace vecto::core
