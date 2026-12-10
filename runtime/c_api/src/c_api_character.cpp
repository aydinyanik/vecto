// GAME-070: loading characters and reading what they contain.

#include "c_api_internal.hpp"

#include <span>

namespace {

using vecto_runtime::Character;
using vecto_runtime::kNone;
using vecto_runtime::LoadError;

vrt_result load_result(LoadError error) noexcept {
  switch (error) {
    case LoadError::none:
      return VRT_OK;
    case LoadError::truncated:
      return VRT_ERROR_TRUNCATED;
    case LoadError::bad_magic:
      return VRT_ERROR_BAD_MAGIC;
    case LoadError::unsupported_version:
      return VRT_ERROR_UNSUPPORTED_VERSION;
    case LoadError::unsupported_feature:
      return VRT_ERROR_UNSUPPORTED_FEATURE;
    case LoadError::corrupt:
      return VRT_ERROR_CORRUPT;
    case LoadError::checksum_mismatch:
      return VRT_ERROR_CHECKSUM_MISMATCH;
    case LoadError::missing_chunk:
      return VRT_ERROR_MISSING_CHUNK;
    case LoadError::invalid_data:
      return VRT_ERROR_INVALID_DATA;
  }
  return VRT_ERROR_INVALID_DATA;
}

// The nodes constraints follow: external targets and every constraint target, in node
// order (as the Godot binding lists them).
void collect_targets(vrt_character& character) {
  const Character& core = character.core;
  std::vector<std::uint8_t> used(core.node_count(), 0);
  for (std::uint32_t index = 0; index < core.node_count(); ++index) {
    used[index] = core.node(index).kind == static_cast<std::uint32_t>(vecto_runtime::NodeKind::external_target);
  }
  for (std::uint32_t index = 0; index < core.constraint_count(); ++index) {
    const vecto_runtime::ConstraintRecord record = core.constraint(index);
    if (record.end_target != kNone) {
      used[record.end_target] = 1;
    }
    if (record.bend_target != kNone) {
      used[record.bend_target] = 1;
    }
    for (std::uint32_t target = 0; target < record.target_count; ++target) {
      used[core.constraint_target(record.first_target + target).node] = 1;
    }
  }
  for (std::uint32_t index = 0; index < core.node_count(); ++index) {
    if (used[index] != 0) {
      character.targets.push_back(index);
    }
  }
}

bool element_count(const vrt_character& character, std::uint32_t element, std::uint32_t& count) noexcept {
  const Character& core = character.core;
  switch (element) {
    case VRT_ELEMENT_NODE:
      count = core.node_count();
      return true;
    case VRT_ELEMENT_SLOT:
      count = core.slot_count();
      return true;
    case VRT_ELEMENT_ACTION:
      count = core.action_count();
      return true;
    case VRT_ELEMENT_EVENT:
      count = core.event_count();
      return true;
    case VRT_ELEMENT_CONTROL:
      count = core.control_count();
      return true;
    case VRT_ELEMENT_TARGET:
      count = static_cast<std::uint32_t>(character.targets.size());
      return true;
    case VRT_ELEMENT_PAGE:
      count = core.page_count();
      return true;
    case VRT_ELEMENT_ATTACHMENT:
      count = core.attachment_count();
      return true;
    // GAME-034.
    case VRT_ELEMENT_CLIP:
      count = vrt_detail::clip_count(core);
      return true;
    case VRT_ELEMENT_BOUNDS:
      count = core.shape_count() - vrt_detail::clip_count(core);
      return true;
    case VRT_ELEMENT_ATTACH_POINT:
      count = core.attach_point_count();
      return true;
    default:
      return false;
  }
}

// The name of an element; `index` is below its count.
std::string_view element_name(const vrt_character& character, std::uint32_t element, std::uint32_t index) noexcept {
  const Character& core = character.core;
  switch (element) {
    case VRT_ELEMENT_NODE:
      return core.string(core.node(index).name);
    case VRT_ELEMENT_SLOT:
      return core.string(core.slot(index).name);
    case VRT_ELEMENT_ACTION:
      return core.string(core.action(index).name);
    case VRT_ELEMENT_EVENT:
      return core.string(core.event(index).name);
    case VRT_ELEMENT_CONTROL:
      return core.string(core.control(index).name);
    case VRT_ELEMENT_TARGET:
      return core.string(core.node(character.targets[index]).name);
    case VRT_ELEMENT_PAGE:
      return core.string(core.page(index).path);
    // GAME-034.
    case VRT_ELEMENT_CLIP:
    case VRT_ELEMENT_BOUNDS:
      return core.string(core.shape(vrt_detail::shape_index(core, element == VRT_ELEMENT_BOUNDS, index)).name);
    case VRT_ELEMENT_ATTACH_POINT:
      return core.string(core.attach_point(index).name);
    default:
      return core.string(core.attachment(index).name);
  }
}

}  // namespace

extern "C" {

vrt_result VRT_CALL vrt_character_create(const void* bytes, size_t size, vrt_character** out) {
  constexpr const char* kFunction = "vrt_character_create";
  VRT_REQUIRE(out != nullptr, kFunction, "out is NULL");
  VRT_REQUIRE(bytes != nullptr || size == 0, kFunction, "bytes is NULL");
  vrt_character* character = vrt_detail::create<vrt_character>();
  if (character == nullptr) {
    return vrt_detail::fail(VRT_ERROR_OUT_OF_MEMORY, kFunction, "the allocator returned NULL");
  }
  const std::span<const std::uint8_t> view(static_cast<const std::uint8_t*>(bytes), bytes == nullptr ? 0 : size);
  const vecto_runtime::LoadStatus status = Character::load(view, character->core);
  if (!status.ok()) {
    vrt_detail::destroy(character);
    return vrt_detail::fail(load_result(status.error), kFunction, status.message);
  }
  collect_targets(*character);
  *out = character;
  return VRT_OK;
}

vrt_result VRT_CALL vrt_character_destroy(vrt_character* character) {
  VRT_REQUIRE(character != nullptr, "vrt_character_destroy", "character is NULL");
  if (character->instances.load() != 0) {
    return vrt_detail::fail(VRT_ERROR_STATE, "vrt_character_destroy", "instances of the character still exist");
  }
  vrt_detail::destroy(character);
  return VRT_OK;
}

vrt_result VRT_CALL vrt_character_prepare(const vrt_character* character) {
  VRT_REQUIRE(character != nullptr, "vrt_character_prepare", "character is NULL");
  character->core.prepare_solve();
  return VRT_OK;
}

vrt_result VRT_CALL vrt_character_get_info(const vrt_character* character, vrt_character_info* out) {
  constexpr const char* kFunction = "vrt_character_get_info";
  VRT_REQUIRE(character != nullptr && out != nullptr, kFunction, "character or out is NULL");
  const Character& core = character->core;
  const vecto_runtime::InfoRecord info = core.info();
  vrt_character_info value{};
  value.format_major = core.format_major();
  value.format_minor = core.format_minor();
  value.alpha_mode = info.alpha_mode;
  value.required_features = core.required_features();
  value.optional_features = core.optional_features();
  value.name = vrt_detail::string_of(core.string(info.name));
  value.frame_rate = info.frame_rate;
  value.rest_bounds.min_x = info.bounds_x;
  value.rest_bounds.min_y = info.bounds_y;
  value.rest_bounds.max_x = info.bounds_x + info.bounds_width;
  value.rest_bounds.max_y = info.bounds_y + info.bounds_height;
  value.rest_bounds.empty = 0;
  value.export_mode = info.export_mode;
  VRT_REQUIRE(vrt_detail::write_sized(out, value), kFunction, "struct_size is too small");
  return VRT_OK;
}

vrt_result VRT_CALL vrt_character_count(const vrt_character* character, uint32_t element, uint32_t* count) {
  constexpr const char* kFunction = "vrt_character_count";
  VRT_REQUIRE(character != nullptr && count != nullptr, kFunction, "character or count is NULL");
  std::uint32_t value = 0;
  VRT_REQUIRE(element_count(*character, element, value), kFunction, "unknown element kind");
  *count = value;
  return VRT_OK;
}

vrt_result VRT_CALL vrt_character_name(const vrt_character* character, uint32_t element, uint32_t index,
                                       vrt_string* name) {
  constexpr const char* kFunction = "vrt_character_name";
  VRT_REQUIRE(character != nullptr && name != nullptr, kFunction, "character or name is NULL");
  std::uint32_t count = 0;
  VRT_REQUIRE(element_count(*character, element, count), kFunction, "unknown element kind");
  VRT_REQUIRE_INDEX(index, count, kFunction, "element");
  *name = vrt_detail::string_of(element_name(*character, element, index));
  return VRT_OK;
}

vrt_result VRT_CALL vrt_character_find(const vrt_character* character, uint32_t element, const char* name,
                                       uint32_t* index) {
  constexpr const char* kFunction = "vrt_character_find";
  VRT_REQUIRE(character != nullptr && name != nullptr && index != nullptr, kFunction,
              "character, name or index is NULL");
  std::uint32_t count = 0;
  VRT_REQUIRE(element_count(*character, element, count), kFunction, "unknown element kind");
  const std::string_view wanted(name);
  for (std::uint32_t candidate = 0; candidate < count; ++candidate) {
    if (element_name(*character, element, candidate) == wanted) {
      *index = candidate;
      return VRT_OK;
    }
  }
  return vrt_detail::fail(VRT_ERROR_NOT_FOUND, kFunction, wanted);
}

vrt_result VRT_CALL vrt_character_target_node(const vrt_character* character, uint32_t target, uint32_t* node) {
  constexpr const char* kFunction = "vrt_character_target_node";
  VRT_REQUIRE(character != nullptr && node != nullptr, kFunction, "character or node is NULL");
  VRT_REQUIRE_INDEX(target, character->targets.size(), kFunction, "target");
  *node = character->targets[target];
  return VRT_OK;
}

vrt_result VRT_CALL vrt_character_node(const vrt_character* character, uint32_t node, vrt_node_info* out) {
  constexpr const char* kFunction = "vrt_character_node";
  VRT_REQUIRE(character != nullptr && out != nullptr, kFunction, "character or out is NULL");
  const Character& core = character->core;
  VRT_REQUIRE_INDEX(node, core.node_count(), kFunction, "node");
  const vecto_runtime::NodeRecord record = core.node(node);
  vrt_node_info value{};
  value.kind = record.kind;
  value.parent = record.parent;
  value.name = vrt_detail::string_of(core.string(record.name));
  value.length = record.length;
  VRT_REQUIRE(vrt_detail::write_sized(out, value), kFunction, "struct_size is too small");
  return VRT_OK;
}

vrt_result VRT_CALL vrt_character_action(const vrt_character* character, uint32_t action, vrt_action_info* out) {
  constexpr const char* kFunction = "vrt_character_action";
  VRT_REQUIRE(character != nullptr && out != nullptr, kFunction, "character or out is NULL");
  const Character& core = character->core;
  VRT_REQUIRE_INDEX(action, core.action_count(), kFunction, "action");
  const vecto_runtime::ActionRecord record = core.action(action);
  vrt_action_info value{};
  value.loop = record.loop != 0 ? 1 : 0;
  value.name = vrt_detail::string_of(core.string(record.name));
  value.frame_rate = record.frame_rate;
  value.duration_frames = record.duration;
  value.duration_seconds = static_cast<double>(record.duration) / static_cast<double>(record.frame_rate);
  VRT_REQUIRE(vrt_detail::write_sized(out, value), kFunction, "struct_size is too small");
  return VRT_OK;
}

vrt_result VRT_CALL vrt_character_control(const vrt_character* character, uint32_t control,
                                          vrt_control_info* out) {
  constexpr const char* kFunction = "vrt_character_control";
  VRT_REQUIRE(character != nullptr && out != nullptr, kFunction, "character or out is NULL");
  const Character& core = character->core;
  VRT_REQUIRE_INDEX(control, core.control_count(), kFunction, "control");
  const vecto_runtime::ControlRecord record = core.control(control);
  vrt_control_info value{};
  value.kind = record.kind;
  value.node = record.node;
  value.name = vrt_detail::string_of(core.string(record.name));
  value.rest_x = record.value_x;
  value.rest_y = record.value_y;
  value.min_x = record.minimum_x;
  value.max_x = record.maximum_x;
  value.min_y = record.minimum_y;
  value.max_y = record.maximum_y;
  value.neutral_x = record.neutral_x;
  value.neutral_y = record.neutral_y;
  value.step = record.step;
  VRT_REQUIRE(vrt_detail::write_sized(out, value), kFunction, "struct_size is too small");
  return VRT_OK;
}

vrt_result VRT_CALL vrt_character_event(const vrt_character* character, uint32_t event, vrt_event_info* out) {
  constexpr const char* kFunction = "vrt_character_event";
  VRT_REQUIRE(character != nullptr && out != nullptr, kFunction, "character or out is NULL");
  const Character& core = character->core;
  VRT_REQUIRE_INDEX(event, core.event_count(), kFunction, "event");
  const vecto_runtime::EventRecord record = core.event(event);
  vrt_event_info value{};
  value.integer = record.integer;
  value.name = vrt_detail::string_of(core.string(record.name));
  value.number = record.number;
  value.text = record.text == kNone ? vrt_string{nullptr, 0} : vrt_detail::string_of(core.string(record.text));
  VRT_REQUIRE(vrt_detail::write_sized(out, value), kFunction, "struct_size is too small");
  return VRT_OK;
}

vrt_result VRT_CALL vrt_character_page(const vrt_character* character, uint32_t page, vrt_page_info* out) {
  constexpr const char* kFunction = "vrt_character_page";
  VRT_REQUIRE(character != nullptr && out != nullptr, kFunction, "character or out is NULL");
  const Character& core = character->core;
  VRT_REQUIRE_INDEX(page, core.page_count(), kFunction, "page");
  const vecto_runtime::PageRecord record = core.page(page);
  vrt_page_info value{};
  value.width = record.width;
  value.height = record.height;
  value.filter = record.filter;
  value.path = vrt_detail::string_of(core.string(record.path));
  value.scale = record.scale;
  VRT_REQUIRE(vrt_detail::write_sized(out, value), kFunction, "struct_size is too small");
  return VRT_OK;
}

}  // extern "C"
