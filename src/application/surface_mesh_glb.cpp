#include "surface_mesh_glb.hpp"

#include "vecto/core/gltf_spatial.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <limits>
#include <stdexcept>
#include <string>

namespace vecto::core {
namespace {

void put_u32(std::string& bytes, std::uint32_t value) {
  // glTF is little-endian.
  for (int shift = 0; shift < 32; shift += 8) bytes.push_back(static_cast<char>((value >> shift) & 0xFF));
}

void put_float(std::string& bytes, float value) {
  std::uint32_t bits{};
  std::memcpy(&bits, &value, sizeof(bits));
  put_u32(bytes, bits);
}

float linear_from_srgb(float value) {
  value = std::clamp(value, 0.f, 1.f);
  return value <= 0.04045f ? value / 12.92f : std::pow((value + 0.055f) / 1.055f, 2.4f);
}

std::string number(double value) {
  char text[40]{};
  std::snprintf(text, sizeof(text), "%.9g", value);
  return text;
}

}  // namespace

std::filesystem::path write_surface_glb(const std::filesystem::path& folder, const SurfaceMesh& mesh, bool srgb) {
  const std::size_t vertices = mesh.vertex_count();
  const std::size_t indices = mesh.triangles.size();
  if (vertices == 0 || indices == 0 || mesh.normals.size() != vertices * 3 || mesh.colors.size() != vertices * 3) {
    throw std::runtime_error("The mesh is empty");
  }

  // Native pixels, Y down, +Z forward -> glTF metres, Y up, -Z forward: the inverse of the
  // conversion every glTF reference is drawn through. Two axes turn, so triangles keep their side.
  const double units = gltf_source_to_spatial().m[0];
  const float scale[3]{static_cast<float>(1 / units), static_cast<float>(-1 / units), static_cast<float>(-1 / units)};
  const float sign[3]{1, -1, -1};

  std::string buffer;
  buffer.reserve(vertices * 36 + indices * 4);
  float low[3]{std::numeric_limits<float>::infinity(), std::numeric_limits<float>::infinity(),
               std::numeric_limits<float>::infinity()};
  float high[3]{-std::numeric_limits<float>::infinity(), -std::numeric_limits<float>::infinity(),
                -std::numeric_limits<float>::infinity()};
  for (std::size_t vertex = 0; vertex < vertices; ++vertex) {
    for (std::size_t axis = 0; axis < 3; ++axis) {
      const float value = mesh.positions[vertex * 3 + axis] * scale[axis];
      low[axis] = std::min(low[axis], value);
      high[axis] = std::max(high[axis], value);
      put_float(buffer, value);
    }
  }
  for (std::size_t vertex = 0; vertex < vertices; ++vertex) {
    for (std::size_t axis = 0; axis < 3; ++axis) put_float(buffer, mesh.normals[vertex * 3 + axis] * sign[axis]);
  }
  for (std::size_t value = 0; value < vertices * 3; ++value) {
    put_float(buffer, srgb ? linear_from_srgb(mesh.colors[value]) : std::clamp(mesh.colors[value], 0.f, 1.f));
  }
  for (const auto index : mesh.triangles) put_u32(buffer, index);

  const std::size_t attribute_bytes = vertices * 12;
  std::string json = "{\"asset\":{\"version\":\"2.0\",\"generator\":\"Vecto\"},"
                     "\"extensionsUsed\":[\"KHR_materials_unlit\"],"
                     "\"scene\":0,\"scenes\":[{\"nodes\":[0]}],"
                     "\"nodes\":[{\"name\":\"Mesh\",\"mesh\":0}],"
                     "\"meshes\":[{\"name\":\"Mesh\",\"primitives\":[{\"attributes\":{\"POSITION\":0,\"NORMAL\":1,"
                     "\"COLOR_0\":2},\"indices\":3,\"material\":0,\"mode\":4}]}],"
                     "\"materials\":[{\"name\":\"Surface\",\"doubleSided\":true,\"pbrMetallicRoughness\":{"
                     "\"baseColorFactor\":[1,1,1,1],\"metallicFactor\":0,\"roughnessFactor\":1},"
                     "\"extensions\":{\"KHR_materials_unlit\":{}}}],";
  json += "\"buffers\":[{\"byteLength\":" + std::to_string(buffer.size()) + "}],\"bufferViews\":[";
  for (int view = 0; view < 3; ++view) {
    json += "{\"buffer\":0,\"byteOffset\":" + std::to_string(attribute_bytes * static_cast<std::size_t>(view)) +
            ",\"byteLength\":" + std::to_string(attribute_bytes) + ",\"target\":34962},";
  }
  json += "{\"buffer\":0,\"byteOffset\":" + std::to_string(attribute_bytes * 3) + ",\"byteLength\":" +
          std::to_string(indices * 4) + ",\"target\":34963}],\"accessors\":[";
  json += "{\"bufferView\":0,\"componentType\":5126,\"count\":" + std::to_string(vertices) + ",\"type\":\"VEC3\",\"min\":[" +
          number(low[0]) + "," + number(low[1]) + "," + number(low[2]) + "],\"max\":[" + number(high[0]) + "," +
          number(high[1]) + "," + number(high[2]) + "]},";
  json += "{\"bufferView\":1,\"componentType\":5126,\"count\":" + std::to_string(vertices) + ",\"type\":\"VEC3\"},";
  json += "{\"bufferView\":2,\"componentType\":5126,\"count\":" + std::to_string(vertices) + ",\"type\":\"VEC3\"},";
  json += "{\"bufferView\":3,\"componentType\":5125,\"count\":" + std::to_string(indices) + ",\"type\":\"SCALAR\"}]}";
  // Chunks are padded to four bytes: JSON with spaces, binary with zeros.
  while (json.size() % 4 != 0) json.push_back(' ');
  while (buffer.size() % 4 != 0) buffer.push_back('\0');

  const std::size_t total = 12 + 8 + json.size() + 8 + buffer.size();
  if (total > std::numeric_limits<std::uint32_t>::max()) throw std::runtime_error("The mesh is too large for one file");
  std::string bytes;
  bytes.reserve(total);
  put_u32(bytes, 0x46546C67);  // "glTF"
  put_u32(bytes, 2);
  put_u32(bytes, static_cast<std::uint32_t>(total));
  put_u32(bytes, static_cast<std::uint32_t>(json.size()));
  put_u32(bytes, 0x4E4F534A);  // "JSON"
  bytes += json;
  put_u32(bytes, static_cast<std::uint32_t>(buffer.size()));
  put_u32(bytes, 0x004E4942);  // "BIN"
  bytes += buffer;

  // FNV-1a over the content: equal meshes share one file name.
  std::uint64_t digest = 0xCBF29CE484222325ull;
  for (const char byte : bytes) digest = (digest ^ static_cast<std::uint8_t>(byte)) * 0x100000001B3ull;
  char text[17]{};
  std::snprintf(text, sizeof(text), "%016llx", static_cast<unsigned long long>(digest));

  std::filesystem::create_directories(folder);
  const auto file = folder / (std::string("mesh-") + text + ".glb");
  auto partial = file;
  partial += ".partial";
  {
    std::ofstream stream(partial, std::ios::binary | std::ios::trunc);
    stream.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
    if (!stream) throw std::runtime_error("Could not write the mesh file");
  }
  std::filesystem::rename(partial, file);
  return file;
}

}  // namespace vecto::core
