// Included by authored_properties.cpp: Layout container settings (layout.<key>),
// variant conditions (layout.variant.*.<key>) and overrides (layout.variant.*.override.<key>),
// column and row tracks (layout.column.#.size) and child items (layout_item.<key>).
// Every channel comes from the kLayout*Fields tables the layout visitors use.
// A sampled container setting also overrides each variant's copy of it, so variant
// channels apply in an earlier pass.
enum class LayoutOwner : std::uint8_t { settings, variant_settings, variant, item };

template <class T>
constexpr AnimationValueType layout_value_type() noexcept {
  if constexpr (std::is_enum_v<T>) return AnimationValueType::text;
  else if constexpr (std::is_same_v<T, bool>) return AnimationValueType::boolean;
  else if constexpr (std::is_same_v<T, std::int64_t>) return AnimationValueType::integer;
  else return AnimationValueType::number;
}

template <class D>
auto* bound_layout_variant(D& document, const Uuid& owner, const PropertyBinding& binding) {
  using Variant = match_const_t<D, LayoutVariant>;
  auto* layout = [&] {
    if constexpr (std::is_const_v<D>) return layout_of(document, owner);
    else return mutable_layout_of(document, owner);
  }();
  if (!layout) return static_cast<Variant*>(nullptr);
  const auto found = std::ranges::find(layout->variants, binding.ids[0].text(), &LayoutVariant::id);
  return found == layout->variants.end() ? static_cast<Variant*>(nullptr) : &*found;
}

// The struct a channel's member belongs to: settings, a variant or an item.
template <LayoutOwner Kind, class D>
auto* layout_owner(D& document, const Uuid& owner, const PropertyBinding& binding) {
  if constexpr (Kind == LayoutOwner::item) {
    auto* object = object_in(document, owner);
    return object ? &object->layout_item : nullptr;
  } else if constexpr (Kind == LayoutOwner::variant) {
    return bound_layout_variant(document, owner, binding);
  } else if constexpr (Kind == LayoutOwner::variant_settings) {
    auto* variant = bound_layout_variant(document, owner, binding);
    return variant ? &variant->settings : nullptr;
  } else if constexpr (std::is_const_v<D>) {
    const auto* layout = layout_of(document, owner);
    return layout ? &layout->settings : nullptr;
  } else {
    auto* layout = mutable_layout_of(document, owner);
    return layout ? &layout->settings : nullptr;
  }
}

// Text values name an enum label; the descriptor accepted every other type.
template <class T>
std::optional<T> layout_field_value(const AnimationValue& value, std::string_view choices, double maximum) {
  if constexpr (std::is_enum_v<T>) {
    const auto& text = std::get<std::string>(value);
    for (std::size_t i = 0; i <= static_cast<std::size_t>(maximum); ++i)
      if (text == layout_choice(choices, i)) return static_cast<T>(i);
    return std::nullopt;
  } else {
    return std::get<T>(value);
  }
}

template <LayoutOwner Kind, auto& Fields, std::size_t I>
struct LayoutAddress final {
  static constexpr std::string_view prefix = Kind == LayoutOwner::item ? "layout_item."
      : Kind == LayoutOwner::variant ? "layout.variant.*."
      : Kind == LayoutOwner::variant_settings ? "layout.variant.*.override." : "layout.";
  static constexpr auto text = [] {
    constexpr auto key = std::get<I>(Fields).key;
    std::array<char, prefix.size() + key.size()> result{};
    std::ranges::copy(key, std::ranges::copy(prefix, result.begin()).out);
    return result;
  }();
  static constexpr std::string_view value{text.data(), text.size()};
};

template <class Field> struct LayoutFieldValue;
template <class Owner, class T> struct LayoutFieldValue<LayoutField<Owner, T>> { using type = T; };

// Writes the channel; a sampled container setting (`Propagate`) also overrides
// each variant's copy, while decoding stores the container's own value.
template <LayoutOwner Kind, auto& Fields, std::size_t I, bool Propagate>
bool write_layout_field(const PropertyBinding& binding, Document& document, const Uuid& owner,
                        const AnimationValue& value) {
  constexpr auto spec = std::get<I>(Fields);
  using T = typename LayoutFieldValue<std::remove_cvref_t<decltype(spec)>>::type;
  const auto typed = layout_field_value<T>(value, spec.choices, spec.maximum);
  if (!typed || !layout_owner<Kind>(std::as_const(document), owner, binding)) return false;
  auto* target = layout_owner<Kind>(document, owner, binding);
  target->*spec.member = *typed;
  if constexpr (Kind == LayoutOwner::item) target->initialized = true;
  if constexpr (Propagate)
    for (auto& variant : mutable_layout_of(document, owner)->variants) variant.settings.*spec.member = *typed;
  return true;
}

template <LayoutOwner Kind, auto& Fields, std::size_t I>
constexpr AuthoredProperty layout_property() {
  constexpr auto field = std::get<I>(Fields);
  using T = typename LayoutFieldValue<std::remove_cvref_t<decltype(field)>>::type;
  constexpr bool settings = Kind == LayoutOwner::settings;
  AuthoredProperty property{LayoutAddress<Kind, Fields, I>::value, layout_value_type<T>(), field.minimum, field.maximum,
      false, false,
      [](const PropertyBinding& binding, const Document& document, const Uuid& owner) noexcept -> std::optional<AnimationValue> {
        constexpr auto spec = std::get<I>(Fields);
        const auto* target = layout_owner<Kind>(document, owner, binding);
        if (!target) return std::nullopt;
        const auto& value = target->*spec.member;
        if constexpr (std::is_enum_v<T>)
          return std::string(layout_choice(spec.choices, static_cast<std::size_t>(value)));
        else return value;
      },
      write_layout_field<Kind, Fields, I, settings>,
      false, settings || Kind == LayoutOwner::item ? SamplePass::ordinary : SamplePass::layout_variants};
  if constexpr (settings) property.store = write_layout_field<Kind, Fields, I, false>;
  return property;
}

// Writing past the stored tracks adds default tracks up to the index.
template <bool Column, bool Weight>
void set_layout_track(LayoutSettings& settings, std::size_t index, double value) {
  auto& tracks = Column ? settings.column_tracks : settings.row_tracks;
  if (tracks.size() <= index) tracks.resize(index + 1);
  (Weight ? tracks[index].weight : tracks[index].size) = value;
}

// A sampled container track also overrides each variant's copy (`Propagate`).
template <bool Variant, bool Column, bool Weight, bool Propagate>
bool write_layout_track(const PropertyBinding& binding, Document& document, const Uuid& owner,
                        const AnimationValue& value) {
  constexpr auto kind = Variant ? LayoutOwner::variant_settings : LayoutOwner::settings;
  if (binding.index >= kMaxLayoutTracks || !layout_owner<kind>(std::as_const(document), owner, binding)) return false;
  const double number = std::get<double>(value);
  set_layout_track<Column, Weight>(*layout_owner<kind>(document, owner, binding), binding.index, number);
  if constexpr (Propagate)
    for (auto& variant : mutable_layout_of(document, owner)->variants)
      set_layout_track<Column, Weight>(variant.settings, binding.index, number);
  return true;
}

template <bool Variant, bool Column, bool Weight>
constexpr AuthoredProperty layout_track_property() {
  constexpr auto kind = Variant ? LayoutOwner::variant_settings : LayoutOwner::settings;
  constexpr std::string_view id = Variant
      ? (Column ? (Weight ? "layout.variant.*.override.column.#.weight" : "layout.variant.*.override.column.#.size")
                : (Weight ? "layout.variant.*.override.row.#.weight" : "layout.variant.*.override.row.#.size"))
      : (Column ? (Weight ? "layout.column.#.weight" : "layout.column.#.size")
                : (Weight ? "layout.row.#.weight" : "layout.row.#.size"));
  AuthoredProperty property{id, AnimationValueType::number, 0.0, 1000000.0, false, false,
      [](const PropertyBinding& binding, const Document& document, const Uuid& owner) noexcept -> std::optional<AnimationValue> {
        const auto* settings = layout_owner<kind>(document, owner, binding);
        if (!settings || binding.index >= kMaxLayoutTracks) return std::nullopt;
        const auto& tracks = Column ? settings->column_tracks : settings->row_tracks;
        const auto track = binding.index < tracks.size() ? tracks[binding.index] : LayoutTrack{};
        return Weight ? track.weight : track.size;
      },
      write_layout_track<Variant, Column, Weight, !Variant>,
      false, Variant ? SamplePass::layout_variants : SamplePass::ordinary};
  if constexpr (!Variant) property.store = write_layout_track<Variant, Column, Weight, false>;
  return property;
}

template <LayoutOwner Kind, auto& Fields, std::size_t... I>
constexpr auto layout_properties_of(std::index_sequence<I...>) {
  return std::array{layout_property<Kind, Fields, I>()...};
}
template <LayoutOwner Kind, auto& Fields>
constexpr auto layout_properties_of() {
  return layout_properties_of<Kind, Fields>(std::make_index_sequence<std::tuple_size_v<std::remove_cvref_t<decltype(Fields)>>>{});
}

template <class... Families>
constexpr auto join_layout_properties(const Families&... families) {
  std::array<AuthoredProperty, (std::tuple_size_v<Families> + ...)> result{};
  auto out = result.begin();
  ((out = std::ranges::copy(families, out).out), ...);
  return result;
}

constexpr auto kLayoutProperties = join_layout_properties(
    layout_properties_of<LayoutOwner::settings, kLayoutSettingsFields>(),
    layout_properties_of<LayoutOwner::settings, kLayoutSettingsTailFields>(),
    layout_properties_of<LayoutOwner::variant, kLayoutVariantFields>(),
    layout_properties_of<LayoutOwner::variant_settings, kLayoutSettingsFields>(),
    layout_properties_of<LayoutOwner::variant_settings, kLayoutSettingsTailFields>(),
    layout_properties_of<LayoutOwner::item, kLayoutItemFields>(),
    std::array{layout_track_property<false, true, false>(), layout_track_property<false, true, true>(),
               layout_track_property<false, false, false>(), layout_track_property<false, false, true>(),
               layout_track_property<true, true, false>(), layout_track_property<true, true, true>(),
               layout_track_property<true, false, false>(), layout_track_property<true, false, true>()});
