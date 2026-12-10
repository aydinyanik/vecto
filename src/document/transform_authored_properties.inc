// Included by authored_properties.cpp: the local TRS channels of every
// transformable node. Channel samples replace the authored affine; decoding
// stores the channel beside the decoded affine.
#define VECTO_TRANSFORM_CHANNEL(ID, FIELD)                                             \
  with_store(AuthoredProperty{ID, AnimationValueType::number,                       \
      std::numeric_limits<double>::lowest(), std::numeric_limits<double>::max(), false, false, \
      [](const PropertyBinding&, const Document& document, const Uuid& owner) noexcept                        \
          -> std::optional<AnimationValue> {                                           \
        const auto* transform = document.transform_of(owner);                          \
        if (!transform) return std::nullopt;                                           \
        return transform->FIELD;                                                       \
      },                                                                               \
      [](const PropertyBinding&, Document& document, const Uuid& owner, const AnimationValue& value) {         \
        auto* transform = document.mutable_transform(owner);                           \
        if (!transform) return false;                                                  \
        transform->FIELD = std::get<double>(value);                                    \
        transform->affine.reset();                                                     \
        return true;                                                                   \
      }},                                                                              \
      [](const PropertyBinding&, Document& document, const Uuid& owner, const AnimationValue& value) {         \
        auto* transform = document.mutable_transform(owner);                           \
        if (!transform) return false;                                                  \
        transform->FIELD = std::get<double>(value);                                    \
        return true;                                                                   \
      })
constexpr AuthoredProperty kTransformProperties[]{
    VECTO_TRANSFORM_CHANNEL(kTransformPositionX, position.x),
    VECTO_TRANSFORM_CHANNEL(kTransformPositionY, position.y),
    VECTO_TRANSFORM_CHANNEL(kTransformRotation, rotation),
    VECTO_TRANSFORM_CHANNEL(kTransformScaleX, scale.x),
    VECTO_TRANSFORM_CHANNEL(kTransformScaleY, scale.y),
    VECTO_TRANSFORM_CHANNEL(kTransformOriginX, origin.x),
    VECTO_TRANSFORM_CHANNEL(kTransformOriginY, origin.y),
};
#undef VECTO_TRANSFORM_CHANNEL

// transform.prefix.<prefix id>.<channel>: the inherited transform factors
// collapse and release keep ahead of the local transform. A channel sample
// keeps the factor's residual affine; decoding stores the channel as is.
template <class Transform>
auto* transform_prefix_of(Transform* transform, const Uuid& id) noexcept {
  using Prefix = std::remove_reference_t<decltype(transform->prefixes.front())>;
  if (!transform) return static_cast<Prefix*>(nullptr);
  const auto found = std::ranges::find(transform->prefixes, id, &TransformPrefix::id);
  return found == transform->prefixes.end() ? nullptr : &*found;
}
#define VECTO_TRANSFORM_PREFIX_CHANNEL(CHANNEL, FIELD)                                   \
  with_store(AuthoredProperty{"transform.prefix.*." CHANNEL, AnimationValueType::number,  \
      std::numeric_limits<double>::lowest(), std::numeric_limits<double>::max(), false, false, \
      [](const PropertyBinding& binding, const Document& document, const Uuid& owner) noexcept \
          -> std::optional<AnimationValue> {                                               \
        const auto* prefix = transform_prefix_of(document.transform_of(owner), binding.ids[0]); \
        if (!prefix) return std::nullopt;                                                  \
        return prefix->FIELD;                                                              \
      },                                                                                   \
      [](const PropertyBinding& binding, Document& document, const Uuid& owner, const AnimationValue& value) { \
        auto* prefix = transform_prefix_of(document.mutable_transform(owner), binding.ids[0]); \
        if (!prefix || !retain_transform_prefix_affine(*prefix)) return false;             \
        prefix->FIELD = std::get<double>(value);                                           \
        return true;                                                                       \
      }},                                                                                  \
      [](const PropertyBinding& binding, Document& document, const Uuid& owner, const AnimationValue& value) { \
        auto* prefix = transform_prefix_of(document.mutable_transform(owner), binding.ids[0]); \
        if (!prefix) return false;                                                         \
        prefix->FIELD = std::get<double>(value);                                           \
        return true;                                                                       \
      })
constexpr AuthoredProperty kTransformPrefixProperties[]{
    VECTO_TRANSFORM_PREFIX_CHANNEL("position.x", position.x),
    VECTO_TRANSFORM_PREFIX_CHANNEL("position.y", position.y),
    VECTO_TRANSFORM_PREFIX_CHANNEL("rotation", rotation),
    VECTO_TRANSFORM_PREFIX_CHANNEL("scale.x", scale.x),
    VECTO_TRANSFORM_PREFIX_CHANNEL("scale.y", scale.y),
    VECTO_TRANSFORM_PREFIX_CHANNEL("origin.x", origin.x),
    VECTO_TRANSFORM_PREFIX_CHANNEL("origin.y", origin.y),
};
#undef VECTO_TRANSFORM_PREFIX_CHANNEL
