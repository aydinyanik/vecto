#include "vecto/core/preset_default_codec.hpp"
#include "vecto/core/image_intent.hpp"
#include "vecto/core/paint_layer.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/document_codec.hpp"
#include "project_paint.hpp"
#include "project_storage.hpp"
#include <algorithm>
#include <iomanip>
#include <sstream>
#include <stdexcept>
#include <unordered_set>
#include <vector>

namespace vecto::core {
namespace {
constexpr std::size_t limit = 64U << 20;
void require(bool value) { if (!value) throw std::runtime_error("Invalid or oversized preset default resources"); }
std::string hex(std::string_view bytes) {
  require(bytes.size() <= limit / 2);
  constexpr char digits[] = "0123456789abcdef";
  std::string result; result.reserve(bytes.size() * 2);
  for (unsigned char byte : bytes) { result += digits[byte >> 4]; result += digits[byte & 15]; }
  return result;
}
std::string unhex(std::string_view value) {
  require(value.size() % 2 == 0 && value.size() <= limit);
  const auto digit = [](char c) -> unsigned { require((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f')); return c <= '9' ? unsigned(c - '0') : unsigned(c - 'a' + 10); };
  std::string result; result.reserve(value.size() / 2);
  for (std::size_t i = 0; i < value.size(); i += 2) result += static_cast<char>((digit(value[i]) << 4) | digit(value[i + 1]));
  return result;
}
}
std::string encode_preset_default(const Document& document) {
  std::ostringstream out;
  out << "VECTO-PRESET-DEFAULT-1\n" << std::quoted(DocumentCodec::encode(document)) << '\n';
  const auto resource = [&](char kind, const Uuid& id, std::string_view bytes) {
    require(static_cast<std::size_t>(out.tellp()) + bytes.size() * 2 + 128 <= limit);
    out << kind << ' ' << id.text() << ' ' << std::quoted(hex(bytes)) << '\n';
  };
  for (const auto& image : document.raster.images()) if (image.embedded) {
    require(bool(image.original));
    const auto& bytes = image.original->bytes;
    resource('I', image.id, {reinterpret_cast<const char*>(bytes.data()), bytes.size()});
  }
  for (const auto& layer : document.raster.paint_layers()) resource('P', layer.id, project_storage::encode_paint(layer));
  auto result = out.str(); require(result.size() <= limit); return result;
}
ActionResult decode_preset_default(std::string_view text, Document& output) {
  try {
    require(text.size() <= limit);
    std::istringstream in{std::string(text)};
    std::string magic, scene;
    require(bool(std::getline(in, magic)) && magic == "VECTO-PRESET-DEFAULT-1");
    require(bool(in >> std::quoted(scene)));
    Document staged;
    const auto decoded = DocumentCodec::decode(scene, staged);
    if (!decoded.ok) return decoded;
    std::unordered_set<std::string> restored;
    struct Resource final {
      char kind{};
      std::string id;
      std::string bytes;
    };
    std::vector<Resource> resources;
    char kind{}; std::string id, encoded;
    while (in >> kind) {
      require(bool(in >> id >> std::quoted(encoded)) && restored.insert(id).second);
      resources.push_back({kind, id, unhex(encoded)});
    }
    require(in.eof());
    // Every Paint layer's decoded size from headers alone, before any resource
    // decompresses: a layer holds its inline tiles until its resource replaces
    // them. The total, with any enclosing retained documents, must fit the budget.
    std::uint64_t paint_bytes{};
    for (const auto& layer : staged.paint_layers_) {
      std::uint64_t layer_bytes = project_storage::decoded_paint_bytes(layer);
      const auto resource = std::ranges::find_if(resources, [&](const Resource& candidate) {
        return candidate.kind == 'P' && candidate.id == layer.id.text();
      });
      if (resource != resources.end())
        layer_bytes = std::max(layer_bytes, project_storage::decoded_paint_bytes(resource->bytes, layer.format));
      paint_bytes += layer_bytes;
    }
    require(project_storage::decoded_paint_fits(paint_bytes));
    for (const auto& resource : resources) {
      if (resource.kind == 'I') {
        auto found = std::ranges::find(staged.images_, Uuid{resource.id}, &ImageIntent::id);
        require(found != staged.images_.end() && found->embedded &&
                project_storage::digest(resource.bytes) == found->digest);
        auto original = std::make_shared<ImageOriginal>();
        original->bytes.assign(resource.bytes.begin(), resource.bytes.end());
        found->original = std::move(original);
      } else {
        require(resource.kind == 'P');
        auto found = std::ranges::find(staged.paint_layers_, Uuid{resource.id}, &PaintLayerIntent::id);
        require(found != staged.paint_layers_.end());
        project_storage::decode_paint(resource.bytes, *found);
      }
    }
    for (const auto& image : staged.raster.images()) if (image.embedded) require(restored.contains(image.id.text()));
    for (const auto& layer : staged.raster.paint_layers()) require(restored.contains(layer.id.text()));
    require(staged.finite()); output = std::move(staged); return {true, {}};
  } catch (const std::exception& error) { return {false, error.what()}; }
}
}
