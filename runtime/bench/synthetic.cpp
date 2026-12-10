// GAME-061: the benchmark's characters built in code (synthetic.hpp).

#include "synthetic.hpp"

#include "vecto_runtime/constraint_format.hpp"
#include "vecto_runtime/corrections_format.hpp"
#include "vecto_runtime/mesh_format.hpp"

#include <array>
#include <string>

namespace vecto_runtime::bench {

namespace {

constexpr std::uint32_t kGridColumns = 50;
constexpr std::uint32_t kGridRows = 30;  // 1,500 vertices
constexpr float kGridSpacing = 4.0f;

class Builder final {
 public:
  explicit Builder(tools::CharacterData& data) : data_(data) {}

  std::uint32_t group(const char* name, std::uint32_t parent, float x, float y) {
    return node(name, parent, NodeKind::group, x, y, 0.0f, 0.0f);
  }

  std::uint32_t bone(const char* name, std::uint32_t parent, float x, float y, float rotate, float length) {
    return node(name, parent, NodeKind::bone, x, y, rotate, length);
  }

  void region_slot(std::uint32_t node_index, float length) {
    const auto index = static_cast<std::uint32_t>(data_.slots.size());
    const std::string name = "slot " + std::to_string(index);
    RegionRecord region{};
    region.id = data_.intern("region " + std::to_string(index));
    region.name = region.id;
    region.page = 0;
    region.x = 3 + (index % 10) * 50;
    region.y = 3 + (index / 10) * 60;
    region.width = 24;
    region.height = 48;
    region.original_width = 24;
    region.original_height = 48;
    region.pivot_x = 12;
    region.pivot_y = 24;
    data_.regions.push_back(region);

    RegionAttachmentRecord placed{};
    placed.region = static_cast<std::uint32_t>(data_.regions.size() - 1);
    placed.x = length * 0.5f;
    placed.scale_x = 1;
    placed.scale_y = 1;
    placed.color_r = 1;
    placed.color_g = 1;
    placed.color_b = 1;
    placed.color_a = 1;
    data_.region_attachments.push_back(placed);
    attachment(name, AttachmentKind::region, static_cast<std::uint32_t>(data_.region_attachments.size() - 1));
    slot(name, node_index);
  }

  std::uint32_t attachment(const std::string& name, AttachmentKind kind, std::uint32_t data_index) {
    AttachmentRecord record{};
    record.id = data_.intern("attachment " + name);
    record.name = data_.intern(name);
    record.kind = static_cast<std::uint32_t>(kind);
    record.data = data_index;
    data_.attachments.push_back(record);
    return static_cast<std::uint32_t>(data_.attachments.size() - 1);
  }

  void slot(const std::string& name, std::uint32_t node_index) {
    SlotRecord record{};
    record.id = data_.intern("slot id " + name);
    record.name = data_.intern(name);
    record.node = node_index;
    record.attachment = static_cast<std::uint32_t>(data_.attachments.size() - 1);
    record.color_r = 1;
    record.color_g = 1;
    record.color_b = 1;
    record.color_a = 1;
    record.blend = static_cast<std::uint32_t>(BlendMode::normal);
    data_.slots.push_back(record);
  }

  // Five keys at frames 0, 6, 12, 18 and 24: base + amplitude * {0, 1, 0, -1, 0}, alternately
  // linear and bezier.
  void track(TargetKind kind, std::uint32_t target, Channel channel, float base, float amplitude) {
    TrackRecord record{};
    record.target_kind = static_cast<std::uint32_t>(kind);
    record.target = target;
    record.channel = static_cast<std::uint32_t>(channel);
    record.first_key = static_cast<std::uint32_t>(data_.keys.size());
    record.key_count = 5;
    data_.tracks.push_back(record);
    constexpr std::array<float, 5> kShape{0.0f, 1.0f, 0.0f, -1.0f, 0.0f};
    for (std::uint32_t key = 0; key < 5; ++key) {
      KeyRecord entry{};
      entry.frame = static_cast<float>(key * 6);
      entry.value = base + amplitude * kShape[key];
      const bool bezier = (data_.keys.size() % 2) == 1;
      entry.interpolation = static_cast<std::uint32_t>(bezier ? Interpolation::bezier : Interpolation::linear);
      if (bezier) {
        entry.curve_x1 = 0.33f;
        entry.curve_y1 = 0.0f;
        entry.curve_x2 = 0.67f;
        entry.curve_y2 = 1.0f;
      }
      data_.keys.push_back(entry);
    }
  }

 private:
  std::uint32_t node(const char* name, std::uint32_t parent, NodeKind kind, float x, float y, float rotate,
                     float length) {
    NodeRecord record{};
    record.id = data_.intern(std::string("node ") + name);
    record.name = data_.intern(name);
    record.parent = parent;
    record.kind = static_cast<std::uint32_t>(kind);
    record.translate_x = x;
    record.translate_y = y;
    record.rotate = rotate;
    record.scale_x = 1;
    record.scale_y = 1;
    record.length = kind == NodeKind::bone ? length : bone_default::length;
    record.stretch = bone_default::stretch;
    record.preserve_area = bone_default::preserve_area;
    record.max_width_change = bone_default::max_width_change;
    record.joint_sharpness = bone_default::joint_sharpness;
    record.joint_bias = bone_default::joint_bias;
    record.limit_min = bone_default::limit_min;
    record.limit_max = bone_default::limit_max;
    record.in_front = bone_default::in_front;
    record.flags = 0;
    data_.nodes.push_back(record);
    return static_cast<std::uint32_t>(data_.nodes.size() - 1);
  }

  tools::CharacterData& data_;
};

ConstraintRecord ik_chain(tools::CharacterData& data, const char* name, std::uint32_t owner, std::uint32_t end_bone,
                          std::uint32_t end_target) {
  ConstraintRecord record{};
  record.id = data.intern(std::string("constraint ") + name);
  record.name = data.intern(name);
  record.kind = static_cast<std::uint32_t>(ConstraintKind::ik_chain);
  record.owner = owner;
  record.flags = kConstraintStretch;
  record.strength = 1;
  record.first_target = static_cast<std::uint32_t>(data.constraint_targets.size());
  record.target_count = 0;
  record.end_bone = end_bone;
  record.end_target = end_target;
  record.bend_target = kNone;
  record.axis = 0;
  const float params[6] = {0.2f, 1.4f, 0.25f, 1.0f, 0.5f, 35.0f};
  for (std::uint32_t index = 0; index < 6; ++index) {
    record.params[index] = params[index];
  }
  return record;
}

ConstraintRecord spring_chain(tools::CharacterData& data, std::uint32_t owner, std::uint32_t end_bone) {
  ConstraintRecord record{};
  record.id = data.intern("constraint tail");
  record.name = data.intern("Spring Chain");
  record.kind = static_cast<std::uint32_t>(ConstraintKind::spring_chain);
  record.owner = owner;
  record.flags = 0;
  record.strength = 1;
  record.first_target = static_cast<std::uint32_t>(data.constraint_targets.size());
  record.target_count = 0;
  record.end_bone = end_bone;
  record.end_target = kNone;
  record.bend_target = kNone;
  record.axis = 0;
  const float params[12] = {3, 1.5f, 0.5f, 0.25f, 300, 600, 60, 45, 90, 0.5f, 0.25f, 0.5f};
  for (std::uint32_t index = 0; index < 12; ++index) {
    record.params[index] = params[index];
  }
  return record;
}

// A 50 x 30 grid mesh on the hips, skinned by eight bones with four weights per vertex, and
// six correction sets of five shapes (300 vertex offsets each) driven by six bone rotations.
void add_corrected_mesh(tools::CharacterData& data, Builder& builder) {
  RegionRecord region{};
  region.id = data.intern("region body");
  region.name = region.id;
  region.page = 0;
  region.x = 3;
  region.y = 130;
  region.width = 200;
  region.height = 120;
  region.original_width = 200;
  region.original_height = 120;
  region.pivot_x = 100;
  region.pivot_y = 60;
  data.regions.push_back(region);

  MeshRecord mesh{};
  mesh.region = static_cast<std::uint32_t>(data.regions.size() - 1);
  mesh.node = 1;  // hips
  mesh.first_vertex = 0;
  mesh.vertex_count = kGridColumns * kGridRows;
  mesh.first_triangle = 0;
  mesh.triangle_count = (kGridColumns - 1) * (kGridRows - 1) * 2;
  mesh.color_r = 1;
  mesh.color_g = 1;
  mesh.color_b = 1;
  mesh.color_a = 1;
  data.meshes.push_back(mesh);
  for (std::uint32_t row = 0; row < kGridRows; ++row) {
    for (std::uint32_t column = 0; column < kGridColumns; ++column) {
      MeshVertexRecord vertex{};
      vertex.x = -100.0f + static_cast<float>(column) * kGridSpacing;
      vertex.y = -60.0f + static_cast<float>(row) * kGridSpacing;
      vertex.u = static_cast<float>(column) * kGridSpacing;
      vertex.v = static_cast<float>(row) * kGridSpacing;
      data.mesh_vertices.push_back(vertex);
    }
  }
  for (std::uint32_t row = 0; row + 1 < kGridRows; ++row) {
    for (std::uint32_t column = 0; column + 1 < kGridColumns; ++column) {
      const std::uint32_t top_left = row * kGridColumns + column;
      const std::uint32_t bottom_left = top_left + kGridColumns;
      // Top-left, bottom-left, bottom-right and top-left, bottom-right, top-right: counter-
      // clockwise in the Y-up sense, like the region quads.
      data.mesh_triangles.push_back({top_left, bottom_left, bottom_left + 1});
      data.mesh_triangles.push_back({top_left, bottom_left + 1, top_left + 1});
    }
  }
  builder.attachment("body", AttachmentKind::mesh, 0);
  builder.slot("body", 1);

  constexpr std::array<std::uint32_t, 8> kSkinBones{1, 2, 3, 4, 8, 12, 16, 19};
  SkinRecord skin{};
  skin.mesh = 0;
  skin.first_bone = 0;
  skin.bone_count = static_cast<std::uint32_t>(kSkinBones.size());
  skin.first_weight = 0;
  data.skins.push_back(skin);
  for (std::uint32_t bone = 0; bone < kSkinBones.size(); ++bone) {
    SkinBoneRecord record{};
    record.node = kSkinBones[bone];
    record.bind_a = 1;
    record.bind_d = 1;
    record.bind_tx = -10.0f * static_cast<float>(bone);
    record.bind_ty = 5.0f * static_cast<float>(bone % 3);
    data.skin_bones.push_back(record);
  }
  for (std::uint32_t vertex = 0; vertex < mesh.vertex_count; ++vertex) {
    VertexWeightRecord weights{};
    for (std::uint32_t influence = 0; influence < kInfluencesPerVertex; ++influence) {
      weights.bones |= ((vertex + influence) % kSkinBones.size()) << (8 * influence);
    }
    weights.weight[0] = 0.4f;
    weights.weight[1] = 0.3f;
    weights.weight[2] = 0.2f;
    weights.weight[3] = 0.1f;
    data.vertex_weights.push_back(weights);
  }

  constexpr std::array<std::uint32_t, 6> kDrivers{2, 3, 8, 12, 16, 19};
  CorrectedMeshRecord corrected{};
  corrected.mesh = 0;
  corrected.first_set = 0;
  corrected.set_count = static_cast<std::uint32_t>(kDrivers.size());
  corrected.tolerance = 0.1f;
  corrected.drift_max = 0.05f;
  corrected.drift_p95 = 0.03f;
  data.corrected_meshes.push_back(corrected);
  for (std::uint32_t set = 0; set < kDrivers.size(); ++set) {
    const NodeRecord& node = data.nodes[kDrivers[set]];
    CorrectionDriverRecord driver{};
    driver.kind = static_cast<std::uint32_t>(CorrectionDriverKind::rotation);
    driver.node = kDrivers[set];
    driver.reference = node.parent;
    driver.rest = node.rotate;
    data.correction_drivers.push_back(driver);

    CorrectionSetRecord record{};
    record.driver_0 = set;
    record.driver_1 = kNone;
    record.first_sample = static_cast<std::uint32_t>(data.correction_samples.size());
    record.count_0 = 5;
    record.count_1 = 0;
    record.first_shape = static_cast<std::uint32_t>(data.correction_shapes.size());
    data.correction_sets.push_back(record);
    for (const float sample : {-40.0f, -20.0f, 0.0f, 20.0f, 40.0f}) {
      data.correction_samples.push_back(sample);
    }
    for (std::uint32_t shape = 0; shape < 5; ++shape) {
      CorrectionShapeRecord entry{};
      entry.first_delta = static_cast<std::uint32_t>(data.correction_deltas.size());
      entry.delta_count = 300;
      entry.scale = 0.01f;
      data.correction_shapes.push_back(entry);
      const std::uint32_t start = (set * 7 + shape) % 5;
      for (std::uint32_t k = 0; k < 300; ++k) {
        CorrectionDeltaRecord delta{};
        delta.vertex = start + 5 * k;
        delta.dx = static_cast<std::int16_t>(static_cast<int>((k * 7 + shape) % 13) - 6);
        delta.dy = static_cast<std::int16_t>(static_cast<int>((k * 5 + set) % 11) - 5);
        data.correction_deltas.push_back(delta);
      }
    }
  }
}

void add_walk(tools::CharacterData& data, Builder& builder, const std::string& name) {
  ActionRecord action{};
  action.id = data.intern("action " + name);
  action.name = data.intern(name);
  action.frame_rate = 30;
  action.duration = 24;
  action.loop = 1;
  action.root_motion_node = kNone;
  action.first_track = static_cast<std::uint32_t>(data.tracks.size());
  action.first_event_key = static_cast<std::uint32_t>(data.event_keys.size());
  action.event_key_count = 0;

  builder.track(TargetKind::node, 0, Channel::translate_x, 0, 8);
  builder.track(TargetKind::node, 0, Channel::translate_y, 0, 3);
  constexpr std::array<std::uint32_t, 27> kTurned{1,  2,  3,  4,  5,  6,  7,  16, 17, 18, 19, 20, 21, 27,
                                                  28, 29, 30, 31, 32, 33, 34, 36, 37, 39, 22, 8,  12};
  for (const std::uint32_t node : kTurned) {
    builder.track(TargetKind::node, node, Channel::rotate, data.nodes[node].rotate, 6.0f + static_cast<float>(node % 5));
  }
  for (const std::uint32_t node : {11u, 15u}) {
    builder.track(TargetKind::node, node, Channel::translate_x, data.nodes[node].translate_x, 25);
    builder.track(TargetKind::node, node, Channel::translate_y, data.nodes[node].translate_y, 15);
  }
  for (const std::uint32_t node : {2u, 3u, 4u, 5u}) {
    builder.track(TargetKind::node, node, Channel::stretch, 1.0f, 0.08f);
  }
  for (const std::uint32_t node : {36u, 37u, 38u, 39u}) {
    builder.track(TargetKind::node, node, Channel::scale_x, 1.0f, 0.2f);
    builder.track(TargetKind::node, node, Channel::scale_y, 1.0f, 0.1f);
  }
  for (std::uint32_t slot = 0; slot < 15 && slot < data.slots.size(); ++slot) {
    builder.track(TargetKind::slot, slot, Channel::color_a, 0.8f, 0.2f);
  }
  action.track_count = static_cast<std::uint32_t>(data.tracks.size()) - action.first_track;
  data.actions.push_back(action);
}

}  // namespace

tools::CharacterData make_synthetic(const SyntheticOptions& options) {
  tools::CharacterData data;
  data.info.name = data.intern(options.corrections ? "synthetic_corrected" : "synthetic_rig");
  data.info.exporter = data.intern("vecto_runtime_bench");
  data.info.exporter_version = data.intern("0.1");
  data.info.source_hash = data.intern("0000000000000000");
  data.info.frame_rate = 30;
  data.info.bounds_x = -200;
  data.info.bounds_y = -200;
  data.info.bounds_width = 400;
  data.info.bounds_height = 400;
  data.info.alpha_mode = static_cast<std::uint32_t>(AlphaMode::premultiplied);
  data.info.export_mode = static_cast<std::uint32_t>(options.corrections ? ExportMode::corrections : ExportMode::cutout);

  PageRecord page{};
  page.path = data.intern("synthetic@1x_0.png");
  page.width = 512;
  page.height = 512;
  page.scale = 1;
  page.filter = static_cast<std::uint32_t>(TextureFilter::linear);
  data.pages.push_back(page);

  Builder builder(data);
  // 40 nodes: a spine, two IK arms with hands and fingers, two FK legs, a five-bone tail for
  // the Spring Chain, hair and a small group of props.
  const std::uint32_t root = builder.group("root", kNone, 0, 0);
  std::uint32_t spine = builder.bone("hips", root, 0, 0, -90, 30);
  for (int index = 0; index < 4; ++index) {
    spine = builder.bone(("spine " + std::to_string(index)).c_str(), spine, 30, 0, 2.0f * static_cast<float>(index), 25);
  }
  const std::uint32_t neck = builder.bone("neck", spine, 25, 0, 0, 12);
  const std::uint32_t head = builder.bone("head", neck, 12, 0, 0, 30);
  const std::uint32_t left_upper = builder.bone("left upper", spine, 20, -15, 100, 40);
  const std::uint32_t left_lower = builder.bone("left lower", left_upper, 40, 0, 10, 35);
  const std::uint32_t left_hand = builder.bone("left hand", left_lower, 35, 0, 0, 12);
  const std::uint32_t left_target = builder.group("left target", root, -60, -50);
  const std::uint32_t right_upper = builder.bone("right upper", spine, 20, 15, -100, 40);
  const std::uint32_t right_lower = builder.bone("right lower", right_upper, 40, 0, -10, 35);
  const std::uint32_t right_hand = builder.bone("right hand", right_lower, 35, 0, 0, 12);
  const std::uint32_t right_target = builder.group("right target", root, 60, -50);
  for (const float side : {-10.0f, 10.0f}) {
    const std::uint32_t thigh = builder.bone(side < 0 ? "left thigh" : "right thigh", 1, 0, side, 180, 45);
    const std::uint32_t shin = builder.bone(side < 0 ? "left shin" : "right shin", thigh, 45, 0, 0, 40);
    builder.bone(side < 0 ? "left foot" : "right foot", shin, 40, 0, -90, 15);
  }
  std::uint32_t tail = builder.bone("tail 0", 1, -5, 0, 180, 15);
  const std::uint32_t tail_root = tail;
  for (int index = 1; index < 5; ++index) {
    tail = builder.bone(("tail " + std::to_string(index)).c_str(), tail, 15, 0, 10, 15);
  }
  for (const std::uint32_t hand : {left_hand, right_hand}) {
    for (int finger = 0; finger < 3; ++finger) {
      builder.bone(("finger " + std::to_string(hand) + " " + std::to_string(finger)).c_str(), hand, 12,
                   -3.0f + 3.0f * static_cast<float>(finger), -10.0f + 10.0f * static_cast<float>(finger), 6);
    }
  }
  builder.bone("hair 0", head, 30, -5, 20, 10);
  builder.bone("hair 1", head, 30, 5, -20, 10);
  const std::uint32_t props = builder.group("props", root, 80, 0);
  const std::uint32_t prop = builder.bone("prop 0", props, 0, 0, 0, 20);
  builder.bone("prop 1", prop, 20, 0, 15, 20);
  const std::uint32_t prop_group = builder.group("prop group", props, 0, 30);
  builder.bone("prop 2", prop_group, 0, 0, 30, 10);

  for (const NodeRecord& node : data.nodes) {
    data.bone_rests.push_back(node.rotate);
  }
  if (options.constraints) {
    data.constraints.push_back(ik_chain(data, "left arm", left_upper, left_lower, left_target));
    data.constraints.push_back(ik_chain(data, "right arm", right_upper, right_lower, right_target));
    data.constraints.push_back(spring_chain(data, tail_root, tail));
  } else {
    data.bone_rests.clear();
  }

  constexpr std::array<std::uint32_t, 20> kSlotNodes{1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 12, 13, 14, 16, 17, 18, 19, 20, 21, 36};
  for (const std::uint32_t node : kSlotNodes) {
    if (options.slots || options.corrections) {
      builder.region_slot(node, data.nodes[node].length);
    }
  }
  if (options.corrections) {
    add_corrected_mesh(data, builder);
  }
  add_walk(data, builder, "walk");
  for (std::uint32_t copy = 0; copy < options.extra_actions; ++copy) {
    add_walk(data, builder, "walk " + std::to_string(copy + 1));
  }
  return data;
}

std::vector<std::uint8_t> synthetic_bytes(const SyntheticOptions& options) {
  return tools::encode_binary(make_synthetic(options));
}

}  // namespace vecto_runtime::bench
