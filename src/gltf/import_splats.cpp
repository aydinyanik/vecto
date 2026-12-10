// glTF `KHR_gaussian_splatting` primitives in a glTF reference (gaussian-splats.md
// section 11, GS-002). The reference records them and leaves their data unread: each one
// becomes a Gaussian Splat object that streams its own accessors (gltf_splat_decode.cpp).
#include "import_context.hpp"

#include <algorithm>
#include <array>
#include <cstring>
#include <fstream>
#include <memory>
#include <set>
#include <string>

namespace vecto::core::gltf_detail {
namespace {

constexpr std::size_t kJsonLimit = 64U << 20;
constexpr std::uint32_t kGlbMagic = 0x46546C67U;  // "glTF"
constexpr std::uint32_t kJsonChunk = 0x4E4F534AU;
constexpr std::uint32_t kBinChunk = 0x004E4942U;

std::uint32_t le32(const std::uint8_t* bytes) {
  return static_cast<std::uint32_t>(bytes[0]) | (static_cast<std::uint32_t>(bytes[1]) << 8) |
         (static_cast<std::uint32_t>(bytes[2]) << 16) | (static_cast<std::uint32_t>(bytes[3]) << 24);
}

}  // namespace

bool is_splat_primitive(const cgltf_primitive& primitive) {
  for (std::size_t i = 0; i < primitive.extensions_count; ++i) {
    const char* name = primitive.extensions[i].name;
    if (name && std::strcmp(name, "KHR_gaussian_splatting") == 0) return true;
  }
  return false;
}

GltfJson read_gltf_json(const std::filesystem::path& path) {
  std::ifstream stream(path, std::ios::binary);
  require(bool(stream), "Cannot open the glTF file");
  std::array<std::uint8_t, 20> head{};
  stream.read(reinterpret_cast<char*>(head.data()), head.size());
  const auto got = static_cast<std::size_t>(stream.gcount());
  GltfJson result;
  if (got >= 12 && le32(head.data()) == kGlbMagic) {
    require(got == 20 && le32(head.data() + 16) == kJsonChunk, "The GLB file has no JSON chunk");
    const std::uint32_t length = le32(head.data() + 12);
    require(length <= kJsonLimit, "The glTF JSON is too large");
    result.json.resize(length);
    stream.read(reinterpret_cast<char*>(result.json.data()), length);
    require(static_cast<std::size_t>(stream.gcount()) == length, "The GLB file ends early");
    std::array<std::uint8_t, 8> chunk{};
    stream.read(reinterpret_cast<char*>(chunk.data()), chunk.size());
    if (stream.gcount() == 8 && le32(chunk.data() + 4) == kBinChunk) {
      result.bin_offset = 20 + static_cast<std::uint64_t>(length) + 8;
      result.bin_size = le32(chunk.data());
    }
    return result;
  }
  stream.clear();
  stream.seekg(0, std::ios::end);
  const auto size = static_cast<std::size_t>(stream.tellg());
  require(size <= kJsonLimit, "The glTF JSON is too large");
  result.json.resize(size);
  stream.seekg(0);
  stream.read(reinterpret_cast<char*>(result.json.data()), static_cast<std::streamsize>(size));
  return result;
}

std::vector<SkippedRanges> splat_buffer_ranges(const std::filesystem::path& path) {
  const auto json = read_gltf_json(path);
  constexpr std::string_view marker = "KHR_gaussian_splatting";
  if (std::search(json.json.begin(), json.json.end(), marker.begin(), marker.end()) == json.json.end()) return {};
  cgltf_options options{};
  cgltf_data* raw{};
  if (cgltf_parse(&options, json.json.data(), json.json.size(), &raw) != cgltf_result_success) return {};
  std::unique_ptr<cgltf_data, decltype(&cgltf_free)> data(raw, cgltf_free);

  // Accessors read by anything but a splat primitive's attributes keep their views.
  std::set<const cgltf_accessor*> splat_accessors;
  std::set<const cgltf_accessor*> other_accessors;
  for (std::size_t m = 0; m < data->meshes_count; ++m) {
    for (std::size_t p = 0; p < data->meshes[m].primitives_count; ++p) {
      const auto& primitive = data->meshes[m].primitives[p];
      auto& owner = is_splat_primitive(primitive) ? splat_accessors : other_accessors;
      for (std::size_t a = 0; a < primitive.attributes_count; ++a) owner.insert(primitive.attributes[a].data);
      other_accessors.insert(primitive.indices);
      for (std::size_t t = 0; t < primitive.targets_count; ++t) {
        for (std::size_t a = 0; a < primitive.targets[t].attributes_count; ++a) {
          other_accessors.insert(primitive.targets[t].attributes[a].data);
        }
      }
    }
  }
  for (std::size_t s = 0; s < data->skins_count; ++s) other_accessors.insert(data->skins[s].inverse_bind_matrices);
  for (std::size_t a = 0; a < data->animations_count; ++a) {
    for (std::size_t s = 0; s < data->animations[a].samplers_count; ++s) {
      other_accessors.insert(data->animations[a].samplers[s].input);
      other_accessors.insert(data->animations[a].samplers[s].output);
    }
  }
  std::set<const cgltf_buffer_view*> splat_views;
  std::set<const cgltf_buffer_view*> other_views;
  for (std::size_t i = 0; i < data->accessors_count; ++i) {
    const auto& accessor = data->accessors[i];
    const bool splat_only = splat_accessors.contains(&accessor) && !other_accessors.contains(&accessor);
    if (accessor.buffer_view) (splat_only ? splat_views : other_views).insert(accessor.buffer_view);
    if (accessor.is_sparse) {
      other_views.insert(accessor.sparse.indices_buffer_view);
      other_views.insert(accessor.sparse.values_buffer_view);
    }
  }
  for (std::size_t i = 0; i < data->images_count; ++i) other_views.insert(data->images[i].buffer_view);

  std::vector<SkippedRanges> result;
  for (const auto* view : splat_views) {
    if (!view->buffer) continue;
    const bool overlaps_other = std::ranges::any_of(
        other_views, [view](const cgltf_buffer_view* other) {
          if (!other || other->buffer != view->buffer ||
              !other->size || !view->size) {
            return false;
          }
          return view->offset <= other->offset
              ? other->offset - view->offset < view->size
              : view->offset - other->offset < other->size;
        });
    if (overlaps_other) continue;
    std::filesystem::path file;
    std::uint64_t base = 0;
    if (!view->buffer->uri) {
      if (!json.bin_offset) continue;
      file = path;
      base = *json.bin_offset;
    } else {
      std::string uri(view->buffer->uri);
      if (uri.starts_with("data:") || uri.find("://") != std::string::npos) continue;
      cgltf_decode_uri(uri.data());
      uri.resize(std::strlen(uri.c_str()));
      file = path.parent_path() / std::filesystem::path(std::u8string(uri.begin(), uri.end()));
    }
    file = file.lexically_normal();
    auto found = std::ranges::find(result, file, &SkippedRanges::file);
    if (found == result.end()) found = result.insert(result.end(), SkippedRanges{file, {}});
    found->ranges.emplace_back(base + view->offset, view->size);
  }
  for (auto& entry : result) std::ranges::sort(entry.ranges);
  return result;
}

}  // namespace vecto::core::gltf_detail
