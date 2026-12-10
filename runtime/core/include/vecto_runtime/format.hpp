#pragma once

// Binary layout of the Vecto Character format, version 0.1.
// runtime/spec/format.md is normative; this header mirrors it. Every record is a flat
// sequence of 4-byte little-endian fields, read in place with memcpy.

#include <bit>
#include <cstddef>
#include <cstdint>
#include <string_view>

namespace vecto_runtime {

static_assert(std::endian::native == std::endian::little,
              "the runtime reads the little-endian format in place");

// Index value meaning "no element" for optional references.
inline constexpr std::uint32_t kNone = 0xFFFFFFFFu;

inline constexpr std::uint16_t kFormatMajor = 0;
inline constexpr std::uint16_t kFormatMinor = 1;

inline constexpr std::uint32_t kHeaderSize = 40;
inline constexpr std::uint32_t kDirectoryEntrySize = 24;
inline constexpr std::uint32_t kChunkHeaderSize = 8;
inline constexpr std::uint32_t kTableDescriptorSize = 16;
inline constexpr std::uint32_t kAlignment = 8;

constexpr std::uint32_t make_tag(char a, char b, char c, char d) noexcept {
  return static_cast<std::uint32_t>(static_cast<unsigned char>(a)) |
         (static_cast<std::uint32_t>(static_cast<unsigned char>(b)) << 8) |
         (static_cast<std::uint32_t>(static_cast<unsigned char>(c)) << 16) |
         (static_cast<std::uint32_t>(static_cast<unsigned char>(d)) << 24);
}

inline constexpr std::uint32_t kMagic = make_tag('V', 'C', 'H', 'R');

namespace tag {
inline constexpr std::uint32_t strs = make_tag('S', 'T', 'R', 'S');
inline constexpr std::uint32_t info = make_tag('I', 'N', 'F', 'O');
inline constexpr std::uint32_t node = make_tag('N', 'O', 'D', 'E');
inline constexpr std::uint32_t slot = make_tag('S', 'L', 'O', 'T');
inline constexpr std::uint32_t regn = make_tag('R', 'E', 'G', 'N');
inline constexpr std::uint32_t atch = make_tag('A', 'T', 'C', 'H');
inline constexpr std::uint32_t evnt = make_tag('E', 'V', 'N', 'T');
inline constexpr std::uint32_t actn = make_tag('A', 'C', 'T', 'N');
// GAME-010: mesh attachments and their weights.
inline constexpr std::uint32_t mesh = make_tag('M', 'E', 'S', 'H');
inline constexpr std::uint32_t wght = make_tag('W', 'G', 'H', 'T');
// GAME-033: sequence attachments (drawing swaps).
inline constexpr std::uint32_t seqn = make_tag('S', 'E', 'Q', 'N');
// GAME-011: Live Mesh solve meshes.
inline constexpr std::uint32_t solv = make_tag('S', 'O', 'L', 'V');
// GAME-013: pose-driven corrections.
inline constexpr std::uint32_t corr = make_tag('C', 'O', 'R', 'R');
// GAME-014: Curve Follow bindings.
inline constexpr std::uint32_t cfol = make_tag('C', 'F', 'O', 'L');
// GAME-035: Draw Order entries.
inline constexpr std::uint32_t dord = make_tag('D', 'O', 'R', 'D');
}  // namespace tag

// Feature bits (section "Feature bits" of the specification).
namespace feature {
inline constexpr std::uint64_t region_attachments = 1ull << 0;  // required, 0.1
inline constexpr std::uint64_t bezier_keys = 1ull << 1;         // required, 0.1
inline constexpr std::uint64_t slot_tracks = 1ull << 2;         // required, 0.1
inline constexpr std::uint64_t events = 1ull << 3;              // optional, 0.1
// GAME-010.
inline constexpr std::uint64_t mesh_attachments = 1ull << 4;  // required
inline constexpr std::uint64_t weights = 1ull << 5;           // required
inline constexpr std::uint64_t constraints = 1ull << 6;         // required, 0.1 (GAME-020)
inline constexpr std::uint64_t stateful_constraints = 1ull << 8;  // required, 0.1 (GAME-021)
inline constexpr std::uint64_t controls = 1ull << 9;            // required, 0.1 (GAME-022)
// GAME-011.
inline constexpr std::uint64_t solve_mesh = 1ull << 12;  // required
// GAME-013.
inline constexpr std::uint64_t corrections = 1ull << 13;  // required
// GAME-014.
inline constexpr std::uint64_t curve_follow = 1ull << 14;  // required
// GAME-032.
inline constexpr std::uint64_t skins = 1ull << 15;  // required
// GAME-033.
inline constexpr std::uint64_t sequences = 1ull << 16;  // required
// GAME-034 (clip_format.hpp, chunks CLIP and PNTS).
inline constexpr std::uint64_t clips_and_bounds = 1ull << 17;  // required with a clip, else optional
inline constexpr std::uint64_t attach_points = 1ull << 18;     // optional
// GAME-044.
inline constexpr std::uint64_t atlas_variants = 1ull << 19;  // optional
// GAME-035.
inline constexpr std::uint64_t draw_order = 1ull << 20;  // required
}  // namespace feature

inline constexpr std::uint64_t kKnownFeatures =
    feature::region_attachments | feature::bezier_keys | feature::slot_tracks | feature::events |
    feature::mesh_attachments | feature::weights |  // GAME-010: mesh_attachments, weights
    feature::constraints |                          // GAME-020
    feature::stateful_constraints |                 // GAME-021
    feature::solve_mesh |                           // GAME-011
    feature::corrections |                          // GAME-013
    feature::curve_follow |                         // GAME-014
    feature::sequences |                            // GAME-033
    feature::skins |                                // GAME-032
    feature::atlas_variants |                       // GAME-044
    feature::clips_and_bounds | feature::attach_points |  // GAME-034
    feature::draw_order |                           // GAME-035
    feature::controls;                              // GAME-022

// Name of a feature bit, or an empty view for an unassigned bit.
std::string_view feature_name(unsigned bit) noexcept;

enum class NodeKind : std::uint32_t { bone = 0, group = 1, external_target = 2, control = 3 };
enum class BlendMode : std::uint32_t { normal = 0, add = 1, multiply = 2, screen = 3 };
enum class AlphaMode : std::uint32_t { premultiplied = 0, straight = 1 };
enum class ExportMode : std::uint32_t { cutout = 0, live_mesh = 1, corrections = 2, both = 3 };
enum class TextureFilter : std::uint32_t { linear = 0, nearest = 1 };
enum class TargetKind : std::uint32_t { node = 0, slot = 1 };
enum class Interpolation : std::uint32_t { step = 0, linear = 1, bezier = 2 };

// Values 1 to 7 are reserved for later slices (spec section "Reserved").
enum class AttachmentKind : std::uint32_t {
  region = 0,
  mesh = 1,
  sequence = 2,
  clip = 3,
  bounds = 4,
  point = 5,
  path = 6,
  vector = 7,
};

enum class Channel : std::uint32_t {
  translate_x = 0,
  translate_y = 1,
  rotate = 2,
  scale_x = 3,
  scale_y = 4,
  stretch = 5,   // bones only
  in_front = 6,  // bones only
  attachment = 16,
  color_r = 17,
  color_g = 18,
  color_b = 19,
  color_a = 20,
  visible = 21,
  // GAME-035: whole parts a slot (or a node's slots) moves in the draw order; step only.
  draw_order = 22,
  // GAME-033: the frame a slot's sequence attachment shows; step only.
  sequence_frame = 23,
};

// Text names used by the JSON form and by tools; empty view for an unknown value.
std::string_view node_kind_name(NodeKind kind) noexcept;
std::string_view blend_mode_name(BlendMode mode) noexcept;
std::string_view alpha_mode_name(AlphaMode mode) noexcept;
std::string_view export_mode_name(ExportMode mode) noexcept;
std::string_view texture_filter_name(TextureFilter filter) noexcept;
std::string_view attachment_kind_name(AttachmentKind kind) noexcept;
std::string_view interpolation_name(Interpolation interpolation) noexcept;
std::string_view channel_name(Channel channel) noexcept;
bool is_node_channel(Channel channel) noexcept;
bool is_slot_channel(Channel channel) noexcept;
bool is_step_channel(Channel channel) noexcept;

inline constexpr std::uint32_t kNodeFlagLimit = 1u << 0;

inline constexpr std::uint32_t kEventKeyInteger = 1u << 0;
inline constexpr std::uint32_t kEventKeyNumber = 1u << 1;
inline constexpr std::uint32_t kEventKeyText = 1u << 2;

// Defaults of the bone fields; non-bone nodes store exactly these values.
namespace bone_default {
inline constexpr float length = 0.0f;
inline constexpr float stretch = 1.0f;
inline constexpr float preserve_area = 0.0f;
inline constexpr float max_width_change = 1.0f;
inline constexpr float joint_sharpness = 0.5f;
inline constexpr float joint_bias = 0.0f;
inline constexpr float limit_min = -180.0f;
inline constexpr float limit_max = 180.0f;
inline constexpr float in_front = 0.0f;
}  // namespace bone_default

// Records. "str" fields are string-table indices; "ref" fields are element indices or
// kNone. Field order and sizes are normative.

struct StringEntry {
  std::uint32_t offset;
  std::uint32_t length;
};

struct InfoRecord {
  std::uint32_t name;              // str
  std::uint32_t exporter;          // str
  std::uint32_t exporter_version;  // str
  std::uint32_t source_hash;       // str
  float frame_rate;
  float bounds_x;
  float bounds_y;
  float bounds_width;
  float bounds_height;
  std::uint32_t alpha_mode;   // AlphaMode
  std::uint32_t export_mode;  // ExportMode
};

struct NodeRecord {
  std::uint32_t id;      // str
  std::uint32_t name;    // str
  std::uint32_t parent;  // ref node
  std::uint32_t kind;    // NodeKind
  float translate_x;
  float translate_y;
  float rotate;
  float scale_x;
  float scale_y;
  float length;
  float stretch;
  float preserve_area;
  float max_width_change;
  float joint_sharpness;
  float joint_bias;
  float limit_min;
  float limit_max;
  float in_front;
  std::uint32_t flags;  // kNodeFlag*
};

struct SlotRecord {
  std::uint32_t id;          // str
  std::uint32_t name;        // str
  std::uint32_t node;        // ref node
  std::uint32_t attachment;  // ref attachment
  float color_r;
  float color_g;
  float color_b;
  float color_a;
  std::uint32_t blend;  // BlendMode
};

struct PageRecord {
  std::uint32_t path;  // str
  std::uint32_t width;
  std::uint32_t height;
  float scale;
  std::uint32_t filter;  // TextureFilter
};

struct RegionRecord {
  std::uint32_t id;    // str
  std::uint32_t name;  // str
  std::uint32_t page;  // ref page
  std::uint32_t x;
  std::uint32_t y;
  std::uint32_t width;
  std::uint32_t height;
  std::uint32_t rotated;
  std::uint32_t offset_x;
  std::uint32_t offset_y;
  std::uint32_t original_width;
  std::uint32_t original_height;
  float pivot_x;
  float pivot_y;
};

struct AttachmentRecord {
  std::uint32_t id;    // str
  std::uint32_t name;  // str
  std::uint32_t kind;  // AttachmentKind
  std::uint32_t data;  // index into the kind's table
};

struct RegionAttachmentRecord {
  std::uint32_t region;  // ref region
  float x;
  float y;
  float rotate;
  float scale_x;
  float scale_y;
  float color_r;
  float color_g;
  float color_b;
  float color_a;
};

struct EventRecord {
  std::uint32_t id;    // str
  std::uint32_t name;  // str
  std::int32_t integer;
  float number;
  std::uint32_t text;  // str
};

struct ActionRecord {
  std::uint32_t id;    // str
  std::uint32_t name;  // str
  float frame_rate;
  float duration;
  std::uint32_t loop;
  std::uint32_t root_motion_node;  // ref node
  std::uint32_t first_track;
  std::uint32_t track_count;
  std::uint32_t first_event_key;
  std::uint32_t event_key_count;
};

struct TrackRecord {
  std::uint32_t target_kind;  // TargetKind
  std::uint32_t target;       // ref node or slot
  std::uint32_t channel;      // Channel
  std::uint32_t first_key;
  std::uint32_t key_count;
};

struct KeyRecord {
  float frame;
  float value;
  std::uint32_t interpolation;  // Interpolation of the interval to the next key
  float curve_x1;
  float curve_y1;
  float curve_x2;
  float curve_y2;
};

struct EventKeyRecord {
  float frame;
  std::uint32_t event;  // ref event
  std::uint32_t flags;  // kEventKey*
  std::int32_t integer;
  float number;
  std::uint32_t text;  // str
};

static_assert(sizeof(StringEntry) == 8);
static_assert(sizeof(InfoRecord) == 44);
static_assert(sizeof(NodeRecord) == 76);
static_assert(sizeof(SlotRecord) == 36);
static_assert(sizeof(PageRecord) == 20);
static_assert(sizeof(RegionRecord) == 56);
static_assert(sizeof(AttachmentRecord) == 16);
static_assert(sizeof(RegionAttachmentRecord) == 40);
static_assert(sizeof(EventRecord) == 20);
static_assert(sizeof(ActionRecord) == 40);
static_assert(sizeof(TrackRecord) == 20);
static_assert(sizeof(KeyRecord) == 28);
static_assert(sizeof(EventKeyRecord) == 24);

// CRC-32 (IEEE 802.3, reflected polynomial 0xEDB88320), as used by zlib.
std::uint32_t crc32(const std::uint8_t* data, std::size_t size) noexcept;

}  // namespace vecto_runtime
