// Decoder for one glTF `KHR_gaussian_splatting` primitive (gaussian-splats.md section 11,
// GS-002). cgltf parses only the JSON; the primitive's accessors are then read in blocks
// straight from the GLB binary chunk or the external buffer files, so neither the whole
// file nor any whole attribute is held in memory. Written from the extension's text:
// linear SCALE and OPACITY, x, y, z, w ROTATION, SH bands from the lowest m upwards.
#include "splat_pack.hpp"

#include "vecto/color/icc.hpp"

#include <cgltf.h>

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstring>
#include <fstream>
#include <memory>
#include <optional>

namespace vecto::core {
namespace {

constexpr std::size_t kBlockSplats = 65536;
constexpr std::size_t kJsonLimit = 64U << 20;
constexpr std::uint32_t kGlbMagic = 0x46546C67U;  // "glTF"
constexpr std::uint32_t kJsonChunk = 0x4E4F534AU;
constexpr std::uint32_t kBinChunk = 0x004E4942U;
constexpr std::string_view kExtension = "KHR_gaussian_splatting";

[[noreturn]] void refuse(const std::string& message) {
  throw GaussianSplatRefused(message);
}

std::uint32_t le32(const std::uint8_t* bytes) {
  return static_cast<std::uint32_t>(bytes[0]) | (static_cast<std::uint32_t>(bytes[1]) << 8) |
         (static_cast<std::uint32_t>(bytes[2]) << 16) | (static_cast<std::uint32_t>(bytes[3]) << 24);
}

// The string value of `"key"` in a JSON object's text, or nothing.
std::optional<std::string> json_string(std::string_view json, std::string_view key) {
  const auto at = json.find("\"" + std::string(key) + "\"");
  if (at == std::string_view::npos) return std::nullopt;
  auto colon = json.find(':', at);
  if (colon == std::string_view::npos) return std::nullopt;
  const auto open = json.find('"', colon);
  if (open == std::string_view::npos) return std::nullopt;
  const auto close = json.find('"', open + 1);
  if (close == std::string_view::npos) return std::nullopt;
  return std::string(json.substr(open + 1, close - open - 1));
}

// Where an accessor's elements live: a file, the first element's offset and the stride.
struct Column final {
  const cgltf_accessor* accessor{};
  std::size_t file{};
  std::uint64_t offset{};
  std::size_t stride{};
  std::size_t element{};
  std::vector<std::uint8_t> block;
};

float component(const cgltf_accessor& accessor, const std::uint8_t* bytes) {
  const bool normalized = accessor.normalized;
  switch (accessor.component_type) {
    case cgltf_component_type_r_32f: return std::bit_cast<float>(le32(bytes));
    case cgltf_component_type_r_8: {
      const auto value = static_cast<float>(static_cast<std::int8_t>(bytes[0]));
      return normalized ? std::max(value / 127.0F, -1.0F) : value;
    }
    case cgltf_component_type_r_8u: {
      const auto value = static_cast<float>(bytes[0]);
      return normalized ? value / 255.0F : value;
    }
    case cgltf_component_type_r_16: {
      const auto value = static_cast<float>(static_cast<std::int16_t>(bytes[0] | (bytes[1] << 8)));
      return normalized ? std::max(value / 32767.0F, -1.0F) : value;
    }
    case cgltf_component_type_r_16u: {
      const auto value = static_cast<float>(bytes[0] | (bytes[1] << 8));
      return normalized ? value / 65535.0F : value;
    }
    default: break;
  }
  refuse("A glTF splat attribute uses an unsupported component type");
}

class GltfSplatReader final {
 public:
  GltfSplatReader(const std::filesystem::path& path, std::stop_token stop) : path_(path), stop_(stop) {}

  std::shared_ptr<const GaussianSplatSource> decode(std::size_t mesh_index, std::size_t primitive_index,
                                                    const ResourceBudget& budget, GaussianSplatLimits limits,
                                                    const std::function<void(float)>& progress) {
    read_json();
    cgltf_options options{};
    cgltf_data* raw{};
    if (cgltf_parse(&options, json_.data(), json_.size(), &raw) != cgltf_result_success) {
      refuse("Cannot parse the glTF file");
    }
    std::unique_ptr<cgltf_data, decltype(&cgltf_free)> data(raw, cgltf_free);
    if (mesh_index >= data->meshes_count || primitive_index >= data->meshes[mesh_index].primitives_count) {
      refuse("The glTF file no longer has this Gaussian Splat primitive");
    }
    const auto& primitive = data->meshes[mesh_index].primitives[primitive_index];
    const cgltf_extension* extension = nullptr;
    for (std::size_t i = 0; i < primitive.extensions_count; ++i) {
      if (primitive.extensions[i].name && kExtension == primitive.extensions[i].name) extension = &primitive.extensions[i];
    }
    if (!extension || primitive.type != cgltf_primitive_type_points) {
      refuse("The glTF primitive is not a KHR_gaussian_splatting point primitive");
    }
    const std::string_view settings = extension->data ? extension->data : "";
    if (settings.find("\"extensions\"") != std::string_view::npos) {
      refuse("Compressed glTF splats (a KHR_gaussian_splatting extension) are not supported yet");
    }
    if (const auto kernel = json_string(settings, "kernel"); kernel && *kernel != "ellipse") {
      refuse("The glTF splat kernel \"" + *kernel + "\" is not supported; only \"ellipse\" is");
    }
    auto result = std::make_shared<GaussianSplatSource>();
    const auto space = json_string(settings, "colorSpace").value_or("srgb_rec709_display");
    if (space == "srgb_rec709_display") {
      result->color_space = GaussianSplatColorSpace::srgb;
    } else if (space == "lin_rec709_display") {
      result->color_space = GaussianSplatColorSpace::linear;
    } else {
      refuse("The glTF splat colour space \"" + space + "\" is not supported yet; sRGB and Linear sRGB are");
    }

    const auto find = [&](std::string_view name) -> const cgltf_accessor* {
      for (std::size_t i = 0; i < primitive.attributes_count; ++i) {
        const auto& attribute = primitive.attributes[i];
        if (attribute.name && name == attribute.name) return attribute.data;
      }
      return nullptr;
    };
    const auto require = [&](std::string_view name, cgltf_type type) {
      const auto* accessor = find(name);
      if (!accessor) refuse("The glTF splat primitive is missing " + std::string(name));
      if (accessor->type != type) refuse("The glTF splat attribute " + std::string(name) + " has the wrong type");
      return accessor;
    };
    const std::string prefix = std::string(kExtension) + ":";
    std::vector<const cgltf_accessor*> accessors{
        require("POSITION", cgltf_type_vec3), require(prefix + "ROTATION", cgltf_type_vec4),
        require(prefix + "SCALE", cgltf_type_vec3), require(prefix + "OPACITY", cgltf_type_scalar),
        require(prefix + "SH_DEGREE_0_COEF_0", cgltf_type_vec3)};
    unsigned degree = 0;
    for (unsigned band = 1; band <= 4; ++band) {
      std::vector<const cgltf_accessor*> coefficients;
      for (unsigned m = 0; m < 2 * band + 1; ++m) {
        coefficients.push_back(find(prefix + "SH_DEGREE_" + std::to_string(band) + "_COEF_" + std::to_string(m)));
      }
      const auto present = std::ranges::count_if(coefficients, [](const auto* a) { return a != nullptr; });
      if (present == 0) break;
      if (present != static_cast<std::ptrdiff_t>(coefficients.size())) {
        refuse("The glTF splat primitive has an incomplete SH degree " + std::to_string(band));
      }
      for (const auto* accessor : coefficients) {
        if (accessor->type != cgltf_type_vec3) refuse("A glTF splat SH attribute has the wrong type");
        accessors.push_back(accessor);
      }
      degree = band;
    }

    const std::size_t count = accessors.front()->count;
    if (count == 0) refuse("The glTF splat primitive contains no splats");
    if (count > limits.splats) {
      refuse("The capture has " + std::to_string(count) + " splats; the limit is " + std::to_string(limits.splats));
    }
    for (const auto* accessor : accessors) {
      if (accessor->count != count) refuse("The glTF splat attributes have different counts");
      columns_.push_back(locate(*accessor));
    }

    result->reservation = splat_pack::allocate(*result, count, degree, 0, budget);
    splat_pack::Bounds bounds(count);
    const std::size_t coefficients = splat_rest_coefficients(degree);
    std::vector<float> rest(coefficients * 3);
    std::size_t next_report = 0;
    for (std::size_t first = 0; first < count; first += kBlockSplats) {
      if (stop_.stop_requested()) throw GaussianSplatCancelled();
      const std::size_t n = std::min(kBlockSplats, count - first);
      for (auto& column : columns_) read_block(column, first, n);
      for (std::size_t j = 0; j < n; ++j) {
        const auto value = [&](std::size_t attribute, std::size_t c) {
          const auto& column = columns_[attribute];
          const auto bytes = cgltf_component_size(column.accessor->component_type);
          return component(*column.accessor, column.block.data() + j * column.stride + c * bytes);
        };
        splat_pack::SplatValues splat;
        for (std::size_t axis = 0; axis < 3; ++axis) {
          splat.centre[axis] = value(0, axis);
          const float scale = std::abs(value(2, axis));
          splat.log_scale[axis] = std::isfinite(scale) ? std::log(std::max(scale, 1e-12F)) : scale;
          splat.dc[axis] = value(4, axis);
        }
        splat.rotation = {value(1, 3), value(1, 0), value(1, 1), value(1, 2)};
        splat.opacity = std::clamp(value(3, 0), 0.0F, 1.0F);
        splat_pack::write_base(*result, first + j, splat);
        bounds.add(splat.centre);
        for (std::size_t k = 0; k < coefficients; ++k) {
          for (std::size_t channel = 0; channel < 3; ++channel) rest[k * 3 + channel] = value(5 + k, channel);
        }
        if (coefficients > 0) splat_pack::write_rest(*result, first + j, rest);
      }
      splat_stream_report(progress, first + n, count, next_report);
    }
    bounds.finish(*result);
    result->fingerprint = hash_.hex();
    if (progress) progress(1.0F);
    return result;
  }

 private:
  static void splat_stream_report(const std::function<void(float)>& progress, std::size_t decoded,
                                  std::size_t count, std::size_t& next_report) {
    if (!progress || decoded < next_report) return;
    progress(static_cast<float>(decoded) / static_cast<float>(count));
    next_report = decoded + std::max<std::size_t>(count / 100, 1);
  }

  std::ifstream& open(std::size_t file) { return *streams_.at(file); }

  void read_json() {
    auto stream = std::make_unique<std::ifstream>(path_, std::ios::binary);
    if (!*stream) refuse("Cannot open the glTF file");
    std::array<std::uint8_t, 20> head{};
    stream->read(reinterpret_cast<char*>(head.data()), head.size());
    const auto got = static_cast<std::size_t>(stream->gcount());
    if (got >= 12 && le32(head.data()) == kGlbMagic) {
      if (got < 20 || le32(head.data() + 16) != kJsonChunk) refuse("The GLB file has no JSON chunk");
      const std::uint32_t length = le32(head.data() + 12);
      if (length > kJsonLimit) refuse("The glTF JSON is too large");
      json_.resize(length);
      stream->read(reinterpret_cast<char*>(json_.data()), length);
      if (static_cast<std::size_t>(stream->gcount()) != length) refuse("The GLB file ends early");
      std::array<std::uint8_t, 8> chunk{};
      stream->read(reinterpret_cast<char*>(chunk.data()), chunk.size());
      if (stream->gcount() == 8 && le32(chunk.data() + 4) == kBinChunk) {
        bin_offset_ = 20 + static_cast<std::uint64_t>(length) + 8;
        bin_size_ = le32(chunk.data());
      }
    } else {
      stream->seekg(0, std::ios::end);
      const auto size = static_cast<std::size_t>(stream->tellg());
      if (size > kJsonLimit) refuse("The glTF JSON is too large");
      json_.resize(size);
      stream->seekg(0);
      stream->read(reinterpret_cast<char*>(json_.data()), static_cast<std::streamsize>(size));
    }
    stream->clear();
    hash_.update({json_.data(), json_.size()});
    files_.push_back(path_);
    streams_.push_back(std::move(stream));
  }

  std::size_t buffer_file(const cgltf_buffer& buffer, std::uint64_t& base, std::uint64_t& size) {
    if (!buffer.uri) {
      if (!bin_offset_) refuse("The glTF buffer has no data");
      base = *bin_offset_;
      size = bin_size_;
      return 0;
    }
    std::string uri(buffer.uri);
    if (uri.starts_with("data:")) refuse("glTF splats in embedded base64 buffers are not supported; use .glb or .bin");
    if (uri.find("://") != std::string::npos) refuse("glTF network buffers are unsupported");
    cgltf_decode_uri(uri.data());
    uri.resize(std::strlen(uri.c_str()));
    const auto file = path_.parent_path() / std::filesystem::path(std::u8string(uri.begin(), uri.end()));
    std::error_code error;
    size = std::filesystem::file_size(file, error);
    if (error) refuse("The glTF buffer file \"" + uri + "\" is missing");
    base = 0;
    for (std::size_t i = 0; i < files_.size(); ++i) {
      if (files_[i] == file) return i;
    }
    auto stream = std::make_unique<std::ifstream>(file, std::ios::binary);
    if (!*stream) refuse("Cannot open the glTF buffer file \"" + uri + "\"");
    files_.push_back(file);
    streams_.push_back(std::move(stream));
    return files_.size() - 1;
  }

  Column locate(const cgltf_accessor& accessor) {
    if (accessor.is_sparse) refuse("Sparse glTF splat attributes are not supported");
    if (!accessor.buffer_view || !accessor.buffer_view->buffer) refuse("A glTF splat attribute has no data");
    const auto& view = *accessor.buffer_view;
    Column column;
    column.accessor = &accessor;
    column.element = cgltf_calc_size(accessor.type, accessor.component_type);
    column.stride = view.stride ? view.stride : column.element;
    std::uint64_t base{};
    std::uint64_t size{};
    column.file = buffer_file(*view.buffer, base, size);
    const std::uint64_t start = static_cast<std::uint64_t>(view.offset) + accessor.offset;
    const std::uint64_t span = static_cast<std::uint64_t>(accessor.count - 1) * column.stride + column.element;
    if (accessor.offset + span > view.size || start + span > size) refuse("A glTF splat attribute lies outside its buffer");
    column.offset = base + start;
    return column;
  }

  void read_block(Column& column, std::size_t first, std::size_t n) {
    const std::size_t bytes = (n - 1) * column.stride + column.element;
    column.block.resize(n * column.stride + column.element);
    auto& stream = open(column.file);
    stream.seekg(static_cast<std::streamoff>(column.offset + first * column.stride));
    stream.read(reinterpret_cast<char*>(column.block.data()), static_cast<std::streamsize>(bytes));
    if (static_cast<std::size_t>(stream.gcount()) != bytes) refuse("The glTF splat data ends early");
    hash_.update({column.block.data(), bytes});
  }

  std::filesystem::path path_;
  std::stop_token stop_;
  std::vector<std::uint8_t> json_;
  std::optional<std::uint64_t> bin_offset_;
  std::uint64_t bin_size_{};
  std::vector<std::filesystem::path> files_;
  std::vector<std::unique_ptr<std::ifstream>> streams_;
  std::vector<Column> columns_;
  color::icc::Sha256 hash_;
};

}  // namespace

std::shared_ptr<const GaussianSplatSource> load_gaussian_splat_gltf(
    const std::filesystem::path& path, std::size_t mesh, std::size_t primitive, const ResourceBudget& budget,
    std::stop_token stop, GaussianSplatLimits limits, const std::function<void(float)>& progress) {
  GltfSplatReader reader(path, stop);
  // The reader created the source and nothing else holds it yet.
  auto source = std::const_pointer_cast<GaussianSplatSource>(reader.decode(mesh, primitive, budget, limits, progress));
  derive_splat_relighting(*source, budget, stop);
  return source;
}

}  // namespace vecto::core
