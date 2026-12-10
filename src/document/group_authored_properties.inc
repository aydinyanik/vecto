// Included by authored_properties.cpp: group components. Artboard instance timing
// (composition.*), perspective grids, planes and assemblies (perspective.*),
// cursor and click recording overlays (recording.*) and the Filter Layer
// application. Instance timing and recording numbers clamp to their ranges;
// perspective numbers reject out-of-range samples.
template <auto Target>
constexpr AuthoredProperty group_value_property(std::string_view id, AnimationValueType type,
                                                double minimum = std::numeric_limits<double>::lowest(),
                                                double maximum = std::numeric_limits<double>::max(),
                                                bool clamp = false) {
  AuthoredProperty property{id, type, minimum, maximum, clamp};
  property.read = [](const PropertyBinding&, const Document& document,
                     const Uuid& owner) noexcept -> std::optional<AnimationValue> {
    const auto* target = Target(document, owner);
    if (!target) return std::nullopt;
    return *target;
  };
  property.write = [](const PropertyBinding&, Document& document, const Uuid& owner,
                      const AnimationValue& value) {
    auto* target = Target(document, owner);
    if (!target) return false;
    *target = std::get<std::remove_pointer_t<decltype(target)>>(value);
    return true;
  };
  return property;
}
// Mode names: Name(value) gives the authored name, Parse(name) an optional value.
template <auto Target, auto Name, auto Parse>
constexpr AuthoredProperty group_name_property(std::string_view id) {
  AuthoredProperty property{id, AnimationValueType::text};
  property.read = [](const PropertyBinding&, const Document& document,
                     const Uuid& owner) noexcept -> std::optional<AnimationValue> {
    const auto* target = Target(document, owner);
    if (!target) return std::nullopt;
    return std::string(Name(*target));
  };
  property.write = [](const PropertyBinding&, Document& document, const Uuid& owner,
                      const AnimationValue& value) {
    auto* target = Target(document, owner);
    const auto parsed = Parse(std::get<std::string>(value));
    if (!target || !parsed) return false;
    *target = *parsed;
    return true;
  };
  return property;
}

template <class D>
auto* composition_of(D& document, const Uuid& owner) noexcept {
  auto* group = find_in<GroupIntent>(document, owner);
  return group && group->composition ? &*group->composition : nullptr;
}
template <class D>
auto* perspective_of(D& document, const Uuid& owner) noexcept {
  auto* group = find_in<GroupIntent>(document, owner);
  return group && group->perspective ? &*group->perspective : nullptr;
}
template <class D>
auto* recording_of(D& document, const Uuid& owner, RecordingOverlayKind kind) noexcept {
  auto* group = find_in<GroupIntent>(document, owner);
  return group && group->recording && group->recording->kind == kind ? &*group->recording : nullptr;
}

template <class D>
auto* live_paint_of(D& document, const Uuid& owner) noexcept {
  auto* group = find_in<GroupIntent>(document, owner);
  return group && group->live_paint ? &*group->live_paint : nullptr;
}
template <double LivePaintIntent::* Member>
constexpr auto live_paint_number = [](auto& document, const Uuid& owner) noexcept {
  auto* paint = live_paint_of(document, owner);
  return paint ? &(paint->*Member) : nullptr;
};
// One Live Paint fill's color, addressed by the fill id.
template <class D>
auto* live_paint_fill(D& document, const PropertyBinding& binding, const Uuid& owner) noexcept {
  auto* paint = live_paint_of(document, owner);
  using Pointer = decltype(&paint->fills.front());
  if (!paint) return Pointer{};
  const auto found = std::ranges::find(paint->fills, binding.ids[0], &LivePaintFillIntent::id);
  return found == paint->fills.end() ? Pointer{} : &*found;
}
constexpr AuthoredProperty kLivePaintFillProperties[]{
    {"live_paint.fill.*.color", AnimationValueType::color, 0.0, 0.0, false, false,
        [](const PropertyBinding& binding, const Document& document, const Uuid& owner) noexcept
            -> std::optional<AnimationValue> {
          const auto* fill = live_paint_fill(document, binding, owner);
          if (!fill) return std::nullopt;
          return fill->color;
        },
        [](const PropertyBinding& binding, Document& document, const Uuid& owner, const AnimationValue& value) {
          auto* fill = live_paint_fill(document, binding, owner);
          if (!fill) return false;
          fill->color = std::get<Color>(value);
          return true;
        }}};

template <std::size_t I>
constexpr auto composition_number = [](auto& document, const Uuid& owner) noexcept {
  auto* composition = composition_of(document, owner);
  return composition ? &(composition->*kCompositionNumbers[I].member) : nullptr;
};
template <auto Member>
constexpr auto composition_flag = [](auto& document, const Uuid& owner) noexcept {
  auto* composition = composition_of(document, owner);
  return composition ? &(composition->*Member) : nullptr;
};
constexpr auto composition_playback = [](auto& document, const Uuid& owner) noexcept {
  auto* composition = composition_of(document, owner);
  return composition ? &composition->playback : nullptr;
};
constexpr auto composition_playback_name = [](CompositionPlayback value) noexcept {
  return kCompositionPlaybackNames[static_cast<unsigned>(value)];
};
constexpr auto parse_composition_playback = [](std::string_view name) noexcept -> std::optional<CompositionPlayback> {
  const auto at = std::ranges::find(kCompositionPlaybackNames, name);
  if (at == kCompositionPlaybackNames.end()) return std::nullopt;
  return static_cast<CompositionPlayback>(at - kCompositionPlaybackNames.begin());
};

template <std::size_t I>
constexpr auto perspective_number = [](auto& document, const Uuid& owner) noexcept {
  auto* perspective = perspective_of(document, owner);
  return perspective && perspective_number_eligible(*perspective, kPerspectiveNumbers[I])
      ? &(perspective->*kPerspectiveNumbers[I].member) : nullptr;
};
// Grids carry the mode; planes without a face carry orientation and facing.
constexpr auto perspective_mode = [](auto& document, const Uuid& owner) noexcept {
  auto* perspective = perspective_of(document, owner);
  return perspective && perspective->role == PerspectiveRole::grid ? &perspective->mode : nullptr;
};
template <auto Member>
constexpr auto perspective_plane = [](auto& document, const Uuid& owner) noexcept {
  auto* perspective = perspective_of(document, owner);
  return perspective && perspective->role == PerspectiveRole::plane && perspective->face == PerspectiveFace::none
      ? &(perspective->*Member) : nullptr;
};
constexpr auto parse_perspective_mode = [](std::string_view name) noexcept -> std::optional<PerspectiveMode> {
  for (const auto mode : {PerspectiveMode::one_point, PerspectiveMode::two_point, PerspectiveMode::three_point})
    if (name == perspective_mode_name(mode)) return mode;
  return std::nullopt;
};
constexpr auto parse_perspective_orientation = [](std::string_view name) noexcept
    -> std::optional<PerspectiveOrientation> {
  for (const auto orientation : {PerspectiveOrientation::xy, PerspectiveOrientation::zy, PerspectiveOrientation::xz})
    if (name == perspective_orientation_name(orientation)) return orientation;
  return std::nullopt;
};

// Cursor overlays carry the hotspot and cleanup; click overlays the click duration.
template <bool Y>
constexpr auto recording_hotspot = [](auto& document, const Uuid& owner) noexcept {
  auto* recording = recording_of(document, owner, RecordingOverlayKind::cursor);
  return recording ? &(Y ? recording->hotspot.y : recording->hotspot.x) : nullptr;
};
constexpr auto recording_click_duration = [](auto& document, const Uuid& owner) noexcept {
  auto* recording = recording_of(document, owner, RecordingOverlayKind::clicks);
  return recording ? &recording->click_duration : nullptr;
};
// Cleanup numbers and operation switches exist while their operation is in the stack.
template <std::size_t I>
constexpr auto recording_cleanup_number = [](auto& document, const Uuid& owner) noexcept {
  constexpr auto& spec = recording_cleanup_numbers[I];
  auto* recording = recording_of(document, owner, RecordingOverlayKind::cursor);
  return recording && recording_has_operation(recording->cleanup, spec.operation)
      ? &(recording->cleanup.*spec.member) : nullptr;
};
template <auto Member, RecordingCleanupKind... Operation>
constexpr auto recording_cleanup_flag = [](auto& document, const Uuid& owner) noexcept {
  auto* recording = recording_of(document, owner, RecordingOverlayKind::cursor);
  return recording && (recording_has_operation(recording->cleanup, Operation) && ...)
      ? &(recording->cleanup.*Member) : nullptr;
};

constexpr auto filter_layer_application = [](auto& document, const Uuid& owner) noexcept {
  auto* group = find_in<GroupIntent>(document, owner);
  return group && group->filter_layer ? &*group->filter_layer : nullptr;
};
constexpr auto filter_layer_reach = [](auto& document, const Uuid& owner) noexcept {
  auto* group = find_in<GroupIntent>(document, owner);
  return group && group->filter_layer ? &group->filter_layer_reach : nullptr;
};

// Containers that composite their children: not cameras, bones, rig/3D proxies or
// generated overlays.
constexpr auto group_blend_math_of = [](auto& document, const Uuid& owner) noexcept {
  auto* group = find_in<GroupIntent>(document, owner);
  const bool container = group && !group->camera && !group->bone && !group->particles_3d && !group->dimension &&
      !group->selection_object && !group->recording && !group->alembic_proxy && !group->gltf_proxy;
  return container ? &group->blend_math : nullptr;
};
constexpr AuthoredProperty group_blend_math_property() {
  auto property = group_name_property<group_blend_math_of, group_blend_math_name, parse_group_blend_math>(kGroupBlendMath);
  property.step = true;
  return property;
}

template <std::size_t... Composition, std::size_t... Perspective, std::size_t... Cleanup>
constexpr auto group_properties(std::index_sequence<Composition...>, std::index_sequence<Perspective...>,
                                std::index_sequence<Cleanup...>) {
  using enum AnimationValueType;
  constexpr double kHotspotLimit = 100000;
  return std::array{
      group_value_property<composition_number<Composition>>(kCompositionNumbers[Composition].id, number,
          kCompositionNumbers[Composition].low, kCompositionNumbers[Composition].high, true)...,
      group_value_property<composition_flag<&ArtboardCompositionIntent::ignore_background>>(
          "composition.ignore_background", boolean),
      group_value_property<composition_flag<&ArtboardCompositionIntent::preserve_frame_rate>>(
          "composition.preserve_frame_rate", boolean),
      group_name_property<composition_playback, composition_playback_name, parse_composition_playback>(
          "composition.playback"),
      // The mode and plane settings precede the numbers whose eligibility they
      // decide, so decoding stores them first.
      group_name_property<perspective_mode, perspective_mode_name, parse_perspective_mode>("perspective.mode"),
      group_name_property<perspective_plane<&PerspectiveIntent::orientation>, perspective_orientation_name,
                          parse_perspective_orientation>("perspective.orientation"),
      group_value_property<perspective_plane<&PerspectiveIntent::facing>>("perspective.facing", boolean),
      group_value_property<perspective_number<Perspective>>(kPerspectiveNumbers[Perspective].property, number,
          kPerspectiveNumbers[Perspective].low, kPerspectiveNumbers[Perspective].high)...,
      group_value_property<recording_hotspot<false>>("recording.hotspot_x", number, -kHotspotLimit, kHotspotLimit, true),
      group_value_property<recording_hotspot<true>>("recording.hotspot_y", number, -kHotspotLimit, kHotspotLimit, true),
      group_value_property<recording_click_duration>("recording.click_duration", number, 0.01, 5.0, true),
      group_value_property<recording_cleanup_number<Cleanup>>(recording_cleanup_numbers[Cleanup].property, number,
          recording_cleanup_numbers[Cleanup].low, recording_cleanup_numbers[Cleanup].high, true)...,
      group_value_property<recording_cleanup_flag<&RecordingCleanup::enabled>>(
          "recording.cleanup.enabled", boolean),
      group_value_property<recording_cleanup_flag<&RecordingCleanup::jitter_enabled, RecordingCleanupKind::jitter>>(
          "recording.jitter.enabled", boolean),
      group_value_property<recording_cleanup_flag<&RecordingCleanup::smooth_enabled, RecordingCleanupKind::smooth>>(
          "recording.smooth.enabled", boolean),
      group_name_property<filter_layer_application, filter_layer_application_name, parse_filter_layer_application>(
          "filter_layer.application"),
      group_value_property<filter_layer_reach>("filter_layer.reach", integer, -1, 9999),
      group_value_property<live_paint_number<&LivePaintIntent::gap>>(kLivePaintGap, number, 0, kLivePaintMaximumGap, true),
      group_value_property<live_paint_number<&LivePaintIntent::expand>>(kLivePaintExpand, number, 0,
          kLivePaintMaximumExpand, true),
      group_blend_math_property(),
  };
}
constexpr auto kGroupProperties = group_properties(std::make_index_sequence<kCompositionNumbers.size()>{},
                                                   std::make_index_sequence<kPerspectiveNumbers.size()>{},
                                                   std::make_index_sequence<std::size(recording_cleanup_numbers)>{});
