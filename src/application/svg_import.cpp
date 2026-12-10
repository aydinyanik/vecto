#include "vecto/application/svg_import.hpp"
#include "vecto/core/evaluator.hpp"
#include "vecto/core/document_algorithms.hpp"
#include <bit>
#include <cctype>
#include <string>
#include <cmath>
#include <stdexcept>

extern "C" {
int vecto_svg_decode(const std::uint8_t*, std::size_t, const std::uint8_t*, std::size_t,
                     std::uint8_t**, std::size_t*);
int vecto_svg_thumbnail(const std::uint8_t*, std::size_t, const std::uint8_t*, std::size_t, std::uint32_t,
                        std::uint8_t**, std::size_t*, std::uint32_t*, std::uint32_t*);
void vecto_svg_free(std::uint8_t*, std::size_t);
}
namespace vecto::application {
namespace {
using namespace core;
struct Reader {
  std::span<const std::uint8_t> bytes;
  std::span<const std::uint8_t> take(std::size_t size) {
    if (size > bytes.size()) throw std::runtime_error("Truncated SVG codec result");
    auto result=bytes.first(size); bytes=bytes.subspan(size); return result;
  }
  std::uint32_t integer() {
    auto b=take(4); std::uint32_t v{};
    for (unsigned i=0;i<4;++i) v|=std::uint32_t(b[i])<<(i*8);
    return v;
  }
  double number() {
    auto b=take(8); std::uint64_t v{};
    for (unsigned i=0;i<8;++i) v|=std::uint64_t(b[i])<<(i*8);
    auto result=std::bit_cast<double>(v);
    if (!std::isfinite(result)) throw std::runtime_error("Nonfinite SVG coordinate");
    return result;
  }
  std::span<const std::uint8_t> blob() { return take(integer()); }
  std::string string() { auto v=blob(); return {v.begin(),v.end()}; }
  Point point() { return {number(),number()}; }
  Color color() { return {number(),number(),number(),number(),ColorSpace::srgb}; }
  AffineTransform matrix() { return {number(),number(),number(),number(),number(),number()}; }
  AppearanceEntry paint(const Rect& bounds) {
    AppearanceEntry p; p.id=make_uuid_v7();
    p.kind=integer()==0?AppearanceEntryKind::fill:AppearanceEntryKind::stroke;
    const auto kind=integer();
    if (!kind) p.color=color();
    else {
      p.opacity=number(); const auto mapping=matrix();
      p.material.type=kind==1?FillMaterialType::linear_gradient:FillMaterialType::radial_gradient;
      p.material.type_discriminator=std::string(fill_material_type_name(p.material.type));
      p.material.mapping_transform=compose(mapping,{std::max(bounds.width,1e-9),0,0,
          -std::max(bounds.height,1e-9),bounds.x,bounds.y+bounds.height});
      p.material.extend=static_cast<GradientExtendMode>(integer());
      const auto count=integer();
      for (std::uint32_t i=0;i<count;++i) {
        const auto offset=number(); p.material.stops.push_back({make_uuid_v7(),offset,color()});
      }
    }
    if (p.kind==AppearanceEntryKind::stroke) {
      p.stroke_width=number(); p.miter_limit=number();
      p.stroke_cap=static_cast<StrokeCap>(integer()); p.stroke_join=static_cast<StrokeJoin>(integer());
      p.dash_offset=number(); const auto count=integer();
      for (std::uint32_t i=0;i<count;++i) p.dash_pattern.push_back({number()});
    }
    return p;
  }
  void path(SvgImportNode& node) {
    node.even_odd=integer()!=0;
    const Rect bounds{number(),number(),number(),number()};
    CanonicalPath canonical;
    canonical.bounds=bounds; canonical.fill_rule=node.even_odd?FillRule::even_odd:FillRule::non_zero;
    const auto count=integer();
    for (std::uint32_t i=0;i<count;++i) {
      const auto verb=integer();
      if (verb>4) throw std::runtime_error("Invalid SVG path command");
      PathElement element; element.verb=static_cast<PathVerb>(verb);
      const auto points=verb==4?0:verb==3?3:verb==2?2:1;
      for (int p=0;p<points;++p) element.points[p]=point();
      canonical.elements.push_back(element);
    }
    node.contours=editable_path_from_canonical(canonical,{},node.name,{}, {}, {}).contours;
    const auto paints=integer();
    for (std::uint32_t i=0;i<paints;++i) node.paints.push_back(paint(bounds));
  }
  SvgImportNode node(unsigned depth=0) {
    if (depth>128) throw std::runtime_error("SVG hierarchy is too deep");
    SvgImportNode n; n.kind=static_cast<SvgImportNode::Kind>(integer()); n.name=string();
    const auto transform=decompose(matrix());
    if (!transform) throw std::runtime_error("Unsupported singular SVG transform");
    n.transform=*transform; n.opacity=number();
    const auto mode=string();
    n.blend=mode=="pass_through"?BlendMode::pass_through:parse_blend_mode(mode).value_or(BlendMode::normal);
    if (n.kind==SvgImportNode::Kind::group) {
      const auto count=integer(); for (std::uint32_t i=0;i<count;++i) n.children.push_back(node(depth+1));
    } else if (n.kind==SvgImportNode::Kind::path) path(n);
    else if (n.kind==SvgImportNode::Kind::image) {
      n.image.width=number(); n.image.height=number();
      auto original=std::make_shared<ImageOriginal>(); const auto data=blob();
      original->bytes.assign(data.begin(),data.end()); n.image.original=std::move(original);
      n.image.locator=data.size()>2 && data[0]==255 && data[1]==216?"SVG image.jpg":"SVG image.png";
      n.image.input_space=ImageInputSpace::srgb;
    } else throw std::runtime_error("Invalid SVG node");
    return n;
  }
};
}
namespace {
// SWATCH-003: `var(--name, fallback)` resolves to its fallback, else to the root
// declaration, before usvg parses paints (usvg has no custom property support).
std::string resolve_css_variables(std::string_view text) {
  std::string result;
  std::size_t at = 0;
  const auto declared = [&](std::string_view name) -> std::string {
    const auto key = std::string(name) + ":";
    const auto found = text.find(key);
    if (found == std::string_view::npos) return {};
    const auto end = text.find_first_of(";\"", found + key.size());
    return std::string(text.substr(found + key.size(), end - found - key.size()));
  };
  for (auto found = text.find("var(--"); found != std::string_view::npos; found = text.find("var(--", at)) {
    std::size_t depth = 0, close = found + 4;
    for (; close < text.size(); ++close) {
      if (text[close] == '(') ++depth;
      else if (text[close] == ')' && depth-- == 0) break;
    }
    if (close >= text.size()) break;
    const auto inner = text.substr(found + 4, close - found - 4);
    const auto comma = inner.find(',');
    auto value = comma == std::string_view::npos ? declared(inner) : std::string(inner.substr(comma + 1));
    while (!value.empty() && value.front() == ' ') value.erase(value.begin());
    result.append(text.substr(at, found - at));
    result += value.empty() ? std::string(text.substr(found, close + 1 - found)) : value;
    at = close + 1;
  }
  if (at == 0) return {};
  result.append(text.substr(at));
  return result;
}

std::string percent_decoded(std::string_view text) {
  std::string result;
  for (std::size_t i = 0; i < text.size(); ++i) {
    if (text[i] == '%' && i + 2 < text.size() && std::isxdigit(static_cast<unsigned char>(text[i + 1])) &&
        std::isxdigit(static_cast<unsigned char>(text[i + 2]))) {
      result += static_cast<char>(std::stoi(std::string(text.substr(i + 1, 2)), nullptr, 16));
      i += 2;
    } else {
      result += text[i];
    }
  }
  return result;
}

std::vector<SvgSwatch> vecto_swatches(std::string_view text) {
  std::vector<SvgSwatch> swatches;
  const auto root = text.find("<svg");
  const auto root_end = root == std::string_view::npos ? root : text.find('>', root);
  if (root_end == std::string_view::npos) return swatches;
  constexpr std::string_view key = "data-vecto-swatches=\"";
  const auto found = text.substr(root, root_end - root).find(key);
  if (found == std::string_view::npos) return swatches;
  const auto begin = root + found + key.size();
  auto data = text.substr(begin, text.find('"', begin) - begin);
  while (!data.empty()) {
    const auto end = data.find(';');
    const auto item = data.substr(0, end);
    data = end == std::string_view::npos ? std::string_view{} : data.substr(end + 1);
    const auto first = item.find('|'), second = item.find('|', first + 1);
    if (first == std::string_view::npos || second == std::string_view::npos) continue;
    auto name = percent_decoded(item.substr(first + 1, second - first - 1));
    const auto value = parse_color_serialized(percent_decoded(item.substr(second + 1)));
    if (!name.empty() && value) swatches.push_back({std::move(name), *value});
  }
  return swatches;
}
}  // namespace

SvgArtwork decode_svg(std::span<const std::uint8_t> input, std::string_view directory) {
  const std::string_view text(reinterpret_cast<const char*>(input.data()), input.size());
  const auto resolved = resolve_css_variables(text);
  const auto bytes = resolved.empty() ? input
      : std::span<const std::uint8_t>(reinterpret_cast<const std::uint8_t*>(resolved.data()), resolved.size());
  struct Buffer {
    std::uint8_t* data{}; std::size_t size{};
    ~Buffer() { vecto_svg_free(data,size); }
  } buffer;
  const auto* dir=reinterpret_cast<const std::uint8_t*>(directory.empty()?"":directory.data());
  if (!vecto_svg_decode(bytes.data(),bytes.size(),dir,directory.size(),&buffer.data,&buffer.size))
    throw std::runtime_error(buffer.data?std::string(reinterpret_cast<char*>(buffer.data),buffer.size):"Empty SVG input");
  Reader r{{buffer.data,buffer.size}};
  if (r.integer()!=0x31564753) throw std::runtime_error("Invalid SVG codec result");
  SvgArtwork result; result.width=r.number(); result.height=r.number(); result.root=r.node();
  result.rasterized_scopes=r.integer(); result.outlined_texts=r.integer();
  if (!r.bytes.empty()) throw std::runtime_error("Unexpected SVG codec data");
  result.swatches=vecto_swatches(text);
  return result;
}
SvgThumbnail render_svg_thumbnail(std::span<const std::uint8_t> bytes, std::string_view directory,
                                  std::uint32_t max_side) {
  struct Buffer {
    std::uint8_t* data{}; std::size_t size{};
    ~Buffer() { vecto_svg_free(data,size); }
  } buffer;
  SvgThumbnail result;
  const auto* dir=reinterpret_cast<const std::uint8_t*>(directory.empty()?"":directory.data());
  if (!vecto_svg_thumbnail(bytes.data(),bytes.size(),dir,directory.size(),max_side,&buffer.data,&buffer.size,
                           &result.width,&result.height))
    throw std::runtime_error(buffer.data?std::string(reinterpret_cast<char*>(buffer.data),buffer.size):"Empty SVG input");
  if (buffer.size!=std::size_t{result.width}*result.height*4) throw std::runtime_error("Invalid SVG thumbnail");
  result.rgba.assign(buffer.data,buffer.data+buffer.size);
  return result;
}
} // namespace vecto::application
