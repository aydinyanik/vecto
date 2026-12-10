// Included by authored_properties.cpp: object-level state and compositing.
template <class Enum>
bool store_node_mode(Enum& target, std::optional<Enum> parsed) {
  if (parsed) target = *parsed;
  return parsed.has_value();
}
// Pass Through is a group-only compositing mode, as for static edits.
bool store_node_blend_mode(const Document& document, const Uuid& owner, VectoObjectIntent& object,
                           std::string_view name) {
  const auto mode = parse_blend_mode(name);
  if (!mode || !supports_object_blend_mode(document, owner, *mode)) return false;
  object.blend_mode = *mode;
  return true;
}

// Paper Cleanup of a scanned Drawing Layer (drawing_scan.hpp, Stage 12a).
#define VECTO_SCAN_FIELD(ID, TYPE, LOW, HIGH, MEMBER)                                       \
  AuthoredProperty{ID, TYPE, LOW, HIGH, true, TYPE == AnimationValueType::boolean,           \
      [](const PropertyBinding&, const Document& document, const Uuid& owner) noexcept        \
          -> std::optional<AnimationValue> {                                                  \
        const auto* group = document.find_group(owner);                                       \
        if (!group || !group->drawing_sheet || !group->drawing_sheet->scan_cleanup) return std::nullopt; \
        return group->drawing_sheet->scan_cleanup->MEMBER;                                    \
      },                                                                                      \
      [](const PropertyBinding&, Document& document, const Uuid& owner, const AnimationValue& value) { \
        const auto* group = document.find_group(owner);                                       \
        if (!group || !group->drawing_sheet || !group->drawing_sheet->scan_cleanup) return false; \
        auto& cleanup = *document.mutable_find<GroupIntent>(owner)->drawing_sheet->scan_cleanup; \
        cleanup.MEMBER = std::get<decltype(ScanCleanup::MEMBER)>(value);                     \
        return true;                                                                          \
      }}
#define VECTO_NODE_FIELD(ID, TYPE, LOW, HIGH, CLAMP, READ, WRITE)                      \
  AuthoredProperty{ID, TYPE, LOW, HIGH, CLAMP, false,                                 \
      [](const PropertyBinding&, const Document& document, const Uuid& owner) noexcept                          \
          -> std::optional<AnimationValue> {                                             \
        const auto* object = document.object_of(owner);                                  \
        if (!object) return std::nullopt;                                                \
        return READ;                                                                     \
      },                                                                                 \
      [](const PropertyBinding&, Document& document, const Uuid& owner, const AnimationValue& value) {           \
        auto* object = document.mutable_object_of(owner);                                \
        return object && WRITE;                                                          \
      }}
constexpr AuthoredProperty kNodeProperties[]{
    VECTO_NODE_FIELD(kNodeEnabled, AnimationValueType::boolean, 0.0, 0.0, false,
        object->enabled, (object->enabled = std::get<bool>(value), true)),
    VECTO_NODE_FIELD(kNodeVisibility, AnimationValueType::integer, 0.0, 2.0, false,
        static_cast<std::int64_t>(object->visibility),
        (object->visibility = static_cast<Visibility>(std::get<std::int64_t>(value)), true)),
    VECTO_NODE_FIELD(kNodeIgnoreClip, AnimationValueType::text, 0.0, 0.0, false,
        std::string(ignore_clip_name(object->ignore_clip)),
        store_node_mode(object->ignore_clip, parse_ignore_clip(std::get<std::string>(value)))),
    VECTO_NODE_FIELD(kNodeOpacity, AnimationValueType::number, 0.0, 1.0, true,
        object->opacity, (object->opacity = std::get<double>(value), true)),
    VECTO_NODE_FIELD(kNodeBlendMode, AnimationValueType::text, 0.0, 0.0, false,
        std::string(blend_mode_name(object->blend_mode)),
        store_node_blend_mode(document, owner, *object, std::get<std::string>(value))),
    VECTO_NODE_FIELD(kNodeClipChildren, AnimationValueType::boolean, 0.0, 0.0, false,
        document.supports_child_clipping(owner) ? std::optional<AnimationValue>{object->clip_children}
                                                : std::nullopt,
        document.supports_child_clipping(owner) &&
            (object->clip_children = std::get<bool>(value), true)),
    // GAME-035: Draw Order, carried by the objects inside a defined character (and kept by
    // any object that still holds a non-zero value, so a move out of the character loses nothing).
    AuthoredProperty{kNodeDrawOrder, AnimationValueType::integer, kDrawOrderMinimum, kDrawOrderMaximum, false, true,
        [](const PropertyBinding&, const Document& document, const Uuid& owner) noexcept -> std::optional<AnimationValue> {
          const auto* object = document.object_of(owner);
          if (!object || (object->draw_order == 0 && !draw_order_character(document, owner))) return std::nullopt;
          return static_cast<std::int64_t>(object->draw_order);
        },
        [](const PropertyBinding&, Document& document, const Uuid& owner, const AnimationValue& value) {
          auto* object = document.mutable_object_of(owner);
          const auto* number = std::get_if<std::int64_t>(&value);
          if (!object || !number || *number < kDrawOrderMinimum || *number > kDrawOrderMaximum) return false;
          object->draw_order = static_cast<std::int32_t>(*number);
          return true;
        }},
    // Show Drawing (Drawing Layers): one of the layer's drawings, or empty for the exposures.
    AuthoredProperty{kDrawingShow, AnimationValueType::optional_reference, 0.0, 0.0, false, true,
        [](const PropertyBinding&, const Document& document, const Uuid& owner) noexcept -> std::optional<AnimationValue> {
          const auto* group = document.find_group(owner);
          if (!group || !group->drawing_sheet) return std::nullopt;
          return group->drawing_sheet->show.text();
        },
        [](const PropertyBinding&, Document& document, const Uuid& owner, const AnimationValue& value) {
          const auto& id = std::get<std::string>(value);
          const auto* children = document.children_of(owner);
          if (!document.find_group(owner) || !document.find_group(owner)->drawing_sheet ||
              (!id.empty() && (!children || std::ranges::find(*children, Uuid{id}) == children->end())))
            return false;
          document.mutable_find<GroupIntent>(owner)->drawing_sheet->show = id.empty() ? Uuid{} : Uuid{id};
          return true;
        }},
    // GAME-032: Active Skin of a defined character's root: one of its Skins, or empty for None.
    // The Character Definition serializes the base value (alias); keys hold Skin ids (Step).
    as_alias(AuthoredProperty{kGameCharacterActiveSkin, AnimationValueType::optional_reference, 0.0, 0.0, false, true,
        [](const PropertyBinding&, const Document& document, const Uuid& owner) noexcept -> std::optional<AnimationValue> {
          const auto* definition = document.characters.find(owner);
          if (!definition) return std::nullopt;
          return definition->game_export.active_skin.text();
        },
        [](const PropertyBinding&, Document& document, const Uuid& owner, const AnimationValue& value) {
          const auto& id = std::get<std::string>(value);
          return document.characters.set_active_skin(owner, id.empty() ? Uuid{} : Uuid{id});
        }}),
    VECTO_SCAN_FIELD(kScanCleanup, AnimationValueType::boolean, 0.0, 0.0, enabled),
    VECTO_SCAN_FIELD(kScanPaper, AnimationValueType::number, 0.0, 1.0, paper),
    VECTO_SCAN_FIELD(kScanInk, AnimationValueType::number, 0.0, 1.0, ink),
    VECTO_SCAN_FIELD(kScanRemovePaper, AnimationValueType::boolean, 0.0, 0.0, remove_paper),
};
#undef VECTO_NODE_FIELD
#undef VECTO_SCAN_FIELD
