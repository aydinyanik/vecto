#include "vecto_runtime/format.hpp"
#include "vecto_runtime/skin_format.hpp"  // GAME-032

#include <array>
#include <cstring>

namespace vecto_runtime {

namespace {

constexpr std::array<std::uint32_t, 256> make_crc_table() noexcept {
  std::array<std::uint32_t, 256> table{};
  for (std::uint32_t index = 0; index < 256; ++index) {
    std::uint32_t value = index;
    for (int bit = 0; bit < 8; ++bit) {
      value = (value & 1u) != 0 ? (value >> 1) ^ 0xEDB88320u : value >> 1;
    }
    table[index] = value;
  }
  return table;
}

constexpr std::array<std::uint32_t, 256> kCrcTable = make_crc_table();

// GAME-061: slicing by eight. Table k advances a byte through k more zero bytes, so eight
// bytes are folded in with eight independent lookups instead of a chain of eight; the result
// is the same CRC as the byte-by-byte loop (which still handles the tail).
using CrcSlices = std::array<std::array<std::uint32_t, 256>, 8>;

constexpr CrcSlices make_crc_slices() noexcept {
  CrcSlices slices{};
  slices[0] = make_crc_table();
  for (std::size_t slice = 1; slice < slices.size(); ++slice) {
    for (std::size_t index = 0; index < 256; ++index) {
      const std::uint32_t previous = slices[slice - 1][index];
      slices[slice][index] = (previous >> 8) ^ slices[0][previous & 0xFFu];
    }
  }
  return slices;
}

constexpr CrcSlices kCrcSlices = make_crc_slices();

std::uint32_t load_le32(const std::uint8_t* data) noexcept {
  std::uint32_t value = 0;
  std::memcpy(&value, data, sizeof(value));  // the format is little-endian; so is the host (format.hpp)
  return value;
}

}  // namespace

std::uint32_t crc32(const std::uint8_t* data, std::size_t size) noexcept {
  std::uint32_t crc = 0xFFFFFFFFu;
  std::size_t index = 0;
  for (; index + 8 <= size; index += 8) {  // GAME-061
    const std::uint32_t one = load_le32(data + index) ^ crc;
    const std::uint32_t two = load_le32(data + index + 4);
    crc = kCrcSlices[7][one & 0xFFu] ^ kCrcSlices[6][(one >> 8) & 0xFFu] ^ kCrcSlices[5][(one >> 16) & 0xFFu] ^
          kCrcSlices[4][one >> 24] ^ kCrcSlices[3][two & 0xFFu] ^ kCrcSlices[2][(two >> 8) & 0xFFu] ^
          kCrcSlices[1][(two >> 16) & 0xFFu] ^ kCrcSlices[0][two >> 24];
  }
  for (; index < size; ++index) {
    crc = kCrcTable[(crc ^ data[index]) & 0xFFu] ^ (crc >> 8);
  }
  return crc ^ 0xFFFFFFFFu;
}

std::string_view feature_name(unsigned bit) noexcept {
  switch (bit) {
    case 0:
      return "region_attachments";
    case 1:
      return "bezier_keys";
    case 2:
      return "slot_tracks";
    case 3:
      return "events";
    // GAME-010.
    case 4:
      return "mesh_attachments";
    case 5:
      return "weights";
    case 6:  // GAME-020
      return "constraints";
    case 9:  // GAME-022
      return "controls";
    case 8:  // GAME-021
      return "stateful_constraints";
    // GAME-011.
    case 12:
      return "solve_mesh";
    // GAME-013.
    case 13:
      return "corrections";
    // GAME-014.
    case 14:
      return "curve_follow";
    case 15:  // GAME-032
      return "skins";
    // GAME-033.
    case 16:
      return "sequences";
    // GAME-034.
    case 17:
      return "clips_and_bounds";
    case 18:
      return "attach_points";
    case 19:  // GAME-044
      return "atlas_variants";
    case 20:  // GAME-035
      return "draw_order";
    default:
      return {};
  }
}

std::string_view node_kind_name(NodeKind kind) noexcept {
  switch (kind) {
    case NodeKind::bone:
      return "bone";
    case NodeKind::group:
      return "group";
    case NodeKind::external_target:
      return "external_target";
    case NodeKind::control:
      return "control";
  }
  return {};
}

std::string_view blend_mode_name(BlendMode mode) noexcept {
  switch (mode) {
    case BlendMode::normal:
      return "normal";
    case BlendMode::add:
      return "add";
    case BlendMode::multiply:
      return "multiply";
    case BlendMode::screen:
      return "screen";
  }
  return {};
}

std::string_view alpha_mode_name(AlphaMode mode) noexcept {
  switch (mode) {
    case AlphaMode::premultiplied:
      return "premultiplied";
    case AlphaMode::straight:
      return "straight";
  }
  return {};
}

std::string_view export_mode_name(ExportMode mode) noexcept {
  switch (mode) {
    case ExportMode::cutout:
      return "cutout";
    case ExportMode::live_mesh:
      return "live_mesh";
    case ExportMode::corrections:
      return "corrections";
    case ExportMode::both:
      return "both";
  }
  return {};
}

std::string_view texture_filter_name(TextureFilter filter) noexcept {
  switch (filter) {
    case TextureFilter::linear:
      return "linear";
    case TextureFilter::nearest:
      return "nearest";
  }
  return {};
}

std::string_view attachment_kind_name(AttachmentKind kind) noexcept {
  switch (kind) {
    case AttachmentKind::region:
      return "region";
    case AttachmentKind::mesh:
      return "mesh";
    case AttachmentKind::sequence:
      return "sequence";
    case AttachmentKind::clip:
      return "clip";
    case AttachmentKind::bounds:
      return "bounds";
    case AttachmentKind::point:
      return "point";
    case AttachmentKind::path:
      return "path";
    case AttachmentKind::vector:
      return "vector";
  }
  return {};
}

std::string_view interpolation_name(Interpolation interpolation) noexcept {
  switch (interpolation) {
    case Interpolation::step:
      return "step";
    case Interpolation::linear:
      return "linear";
    case Interpolation::bezier:
      return "bezier";
  }
  return {};
}

std::string_view channel_name(Channel channel) noexcept {
  switch (channel) {
    case Channel::translate_x:
      return "translate_x";
    case Channel::translate_y:
      return "translate_y";
    case Channel::rotate:
      return "rotate";
    case Channel::scale_x:
      return "scale_x";
    case Channel::scale_y:
      return "scale_y";
    case Channel::stretch:
      return "stretch";
    case Channel::in_front:
      return "in_front";
    case Channel::attachment:
      return "attachment";
    case Channel::color_r:
      return "color_r";
    case Channel::color_g:
      return "color_g";
    case Channel::color_b:
      return "color_b";
    case Channel::color_a:
      return "color_a";
    case Channel::visible:
      return "visible";
    // GAME-033.
    case Channel::sequence_frame:
      return "sequence_frame";
    case Channel::draw_order:  // GAME-035
      return "draw_order";
  }
  return {};
}

bool is_node_channel(Channel channel) noexcept {
  if (channel == Channel::draw_order) {
    return true;  // GAME-035: a Group's or Bone's block of slots
  }
  return static_cast<std::uint32_t>(channel) <= static_cast<std::uint32_t>(Channel::in_front);
}

bool is_slot_channel(Channel channel) noexcept {
  const auto value = static_cast<std::uint32_t>(channel);
  if (channel == Channel::sequence_frame || channel == Channel::draw_order) {
    return true;  // GAME-033, GAME-035
  }
  return value >= static_cast<std::uint32_t>(Channel::attachment) &&
         value <= static_cast<std::uint32_t>(Channel::visible);
}

bool is_step_channel(Channel channel) noexcept {
  if (channel == Channel::sequence_frame || channel == Channel::draw_order) {
    return true;  // GAME-033, GAME-035
  }
  if (static_cast<std::uint32_t>(channel) == kSkinChannelActive) {
    return true;  // GAME-032: Active Skin
  }
  return channel == Channel::attachment || channel == Channel::visible;
}

}  // namespace vecto_runtime
