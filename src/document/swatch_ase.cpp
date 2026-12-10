// SWATCH-003 Adobe Swatch Exchange codec. Big-endian: "ASEF", version 1.0, block
// count, then blocks {u16 type, u32 length, payload}. Group start 0xC001 and color
// entries 0x0001 carry a UTF-16BE null-terminated name (u16 length in code units,
// terminator included); color entries add a 4-byte model ("RGB ", "LAB ", "CMYK",
// "Gray"), float32 components and a u16 type (0 Global, 1 Spot, 2 Process).
#include "vecto/core/swatch_exchange.hpp"
#include "vecto/core/document_algorithms.hpp"
#include "vecto/core/swatch.hpp"

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstring>

namespace vecto::core {
namespace {
constexpr std::uint16_t kGroupStart = 0xC001, kGroupEnd = 0xC002, kColorEntry = 0x0001;

struct Reader {
  std::span<const std::uint8_t> bytes;
  bool failed{};
  bool need(std::size_t size) {
    if (failed || size > bytes.size()) { failed = true; return false; }
    return true;
  }
  std::uint16_t u16() {
    if (!need(2)) return 0;
    const auto value = static_cast<std::uint16_t>((bytes[0] << 8) | bytes[1]);
    bytes = bytes.subspan(2);
    return value;
  }
  std::uint32_t u32() {
    const std::uint32_t high = u16();
    return (high << 16) | u16();
  }
  float f32() { return std::bit_cast<float>(u32()); }
  std::string ascii(std::size_t size) {
    if (!need(size)) return {};
    std::string value(bytes.begin(), bytes.begin() + static_cast<std::ptrdiff_t>(size));
    bytes = bytes.subspan(size);
    return value;
  }
  // UTF-16BE -> UTF-8, dropping the terminator.
  std::string name() {
    const auto units = u16();
    std::u16string text;
    for (std::uint16_t index = 0; index < units && !failed; ++index) text.push_back(static_cast<char16_t>(u16()));
    while (!text.empty() && text.back() == u'\0') text.pop_back();
    std::string utf8;
    for (std::size_t index = 0; index < text.size(); ++index) {
      std::uint32_t code = text[index];
      if (code >= 0xD800 && code < 0xDC00 && index + 1 < text.size() && text[index + 1] >= 0xDC00 &&
          text[index + 1] < 0xE000)
        code = 0x10000 + ((code - 0xD800) << 10) + (text[++index] - 0xDC00);
      if (code < 0x80) utf8 += static_cast<char>(code);
      else if (code < 0x800) { utf8 += static_cast<char>(0xC0 | (code >> 6)); utf8 += static_cast<char>(0x80 | (code & 0x3F)); }
      else if (code < 0x10000) {
        utf8 += static_cast<char>(0xE0 | (code >> 12));
        utf8 += static_cast<char>(0x80 | ((code >> 6) & 0x3F));
        utf8 += static_cast<char>(0x80 | (code & 0x3F));
      } else {
        utf8 += static_cast<char>(0xF0 | (code >> 18));
        utf8 += static_cast<char>(0x80 | ((code >> 12) & 0x3F));
        utf8 += static_cast<char>(0x80 | ((code >> 6) & 0x3F));
        utf8 += static_cast<char>(0x80 | (code & 0x3F));
      }
    }
    return utf8;
  }
};

std::u16string utf16(std::string_view utf8) {
  std::u16string result;
  for (std::size_t index = 0; index < utf8.size();) {
    const auto lead = static_cast<unsigned char>(utf8[index]);
    const std::size_t length = lead < 0x80 ? 1 : lead < 0xE0 ? 2 : lead < 0xF0 ? 3 : 4;
    std::uint32_t code = length == 1 ? lead : length == 2 ? lead & 0x1F : length == 3 ? lead & 0x0F : lead & 0x07;
    for (std::size_t k = 1; k < length && index + k < utf8.size(); ++k)
      code = (code << 6) | (static_cast<unsigned char>(utf8[index + k]) & 0x3F);
    index += length;
    if (code >= 0x10000) {
      code -= 0x10000;
      result.push_back(static_cast<char16_t>(0xD800 + (code >> 10)));
      result.push_back(static_cast<char16_t>(0xDC00 + (code & 0x3FF)));
    } else {
      result.push_back(static_cast<char16_t>(code));
    }
  }
  return result;
}

struct Writer {
  std::vector<std::uint8_t> bytes;
  bool name_too_long{};
  void u16(std::uint16_t value) { bytes.push_back(value >> 8); bytes.push_back(value & 0xFF); }
  void u32(std::uint32_t value) { u16(value >> 16); u16(value & 0xFFFF); }
  void f32(double value) { u32(std::bit_cast<std::uint32_t>(static_cast<float>(value))); }
  void name(std::string_view text) {
    const auto units = utf16(text);
    if (units.size() >= 65535) {
      name_too_long = true;
      return;
    }
    u16(static_cast<std::uint16_t>(units.size() + 1));
    for (const auto unit : units) u16(static_cast<std::uint16_t>(unit));
    u16(0);
  }
  // Block with a length patched after the payload.
  template<class Payload> void block(std::uint16_t type, Payload payload) {
    u16(type);
    const auto at = bytes.size();
    u32(0);
    payload();
    const auto length = static_cast<std::uint32_t>(bytes.size() - at - 4);
    for (int k = 0; k < 4; ++k) bytes[at + k] = static_cast<std::uint8_t>(length >> (24 - 8 * k));
  }
};

std::optional<Color> read_color(Reader& reader, const std::string& model, bool& gray) {
  const auto finite = [](double v) { return std::isfinite(v); };
  if (model == "RGB ") {
    const double r = reader.f32(), g = reader.f32(), b = reader.f32();
    if (!finite(r) || !finite(g) || !finite(b)) return std::nullopt;
    return Color{std::clamp(r, 0.0, 1.0), std::clamp(g, 0.0, 1.0), std::clamp(b, 0.0, 1.0), 1.0, ColorSpace::srgb};
  }
  if (model == "LAB ") {
    const double l = reader.f32() * 100.0, a = reader.f32(), b = reader.f32();
    if (!finite(l) || !finite(a) || !finite(b)) return std::nullopt;
    return Color{std::clamp(l, 0.0, 100.0), a, b, 1.0, ColorSpace::cie_lab_d50};
  }
  if (model == "CMYK") {
    const auto ink = [&] { return std::clamp(static_cast<double>(reader.f32()), 0.0, 1.0); };
    const double c = ink(), m = ink(), y = ink(), k = ink();
    return cmyk_color(c, m, y, k);
  }
  if (model == "Gray") {
    const double v = std::clamp(static_cast<double>(reader.f32()), 0.0, 1.0);
    gray = true;
    return Color{v, v, v, 1.0, ColorSpace::srgb};
  }
  return std::nullopt;
}
}  // namespace

std::optional<AseImport> decode_ase(std::span<const std::uint8_t> bytes, std::string& error) {
  Reader reader{bytes};
  if (reader.ascii(4) != "ASEF") { error = "Not an Adobe Swatch Exchange file"; return std::nullopt; }
  const auto major = reader.u16();
  (void)reader.u16();
  const auto blocks = reader.u32();
  if (reader.failed || major != 1) { error = "Unsupported ASE version"; return std::nullopt; }
  AseImport result{Document::make_new(), 0};
  Uuid group;
  for (std::uint32_t index = 0; index < blocks; ++index) {
    const auto type = reader.u16();
    const auto length = reader.u32();
    if (reader.failed || length > reader.bytes.size()) { error = "Truncated ASE block"; return std::nullopt; }
    Reader payload{reader.bytes.first(length)};
    reader.bytes = reader.bytes.subspan(length);
    if (type == kGroupEnd) { group = {}; continue; }
    if (type == kGroupStart) {
      auto name = payload.name();
      if (payload.failed) { error = "Invalid ASE group"; return std::nullopt; }
      if (name.empty()) name = "Group";
      group = result.swatches.swatches.create_swatch_group(std::move(name));
      continue;
    }
    if (type != kColorEntry) continue;  // Unknown blocks are skipped by length.
    auto name = payload.name();
    const auto model = payload.ascii(4);
    bool gray = false;
    const auto color = read_color(payload, model, gray);
    const auto kind = payload.u16();
    if (payload.failed || !color) { error = "Invalid ASE color entry"; return std::nullopt; }
    const auto swatch_type = kind == 0 ? SwatchType::global : kind == 1 ? SwatchType::spot : SwatchType::plain;
    if (name.empty()) name = color_hex(color_in_space(*color, ColorSpace::srgb));
    if (result.swatches.swatches.create_swatch({{}, std::move(name), swatch_type, SwatchKind::color, group, *color}).empty()) {
      error = "Invalid ASE color value";
      return std::nullopt;
    }
    if (gray) ++result.gray_converted;
  }
  return result;
}

AseExport encode_ase(const Document& document) {
  AseExport result;
  Writer writer;
  std::uint32_t blocks = 0;
  const auto& state = document.swatches.swatches();
  const auto entry = [&](const SwatchIntent& swatch) {
    if (swatch.kind != SwatchKind::color) { ++result.skipped_gradients; return; }
    if (std::ranges::any_of(document.base_animation_tracks(), [&](const AnimationTrack& track) {
          return track.owner == swatch.id;
        }))
      ++result.animated;
    if (swatch.color.alpha < 1.0) ++result.translucent;
    writer.block(kColorEntry, [&] {
      writer.name(swatch.name);
      const auto& c = swatch.color;
      if (color_space_lab(c.space)) {
        writer.bytes.insert(writer.bytes.end(), {'L', 'A', 'B', ' '});
        writer.f32(c.red / 100.0); writer.f32(c.green); writer.f32(c.blue);
      } else if (color_space_cmyk(c.space)) {
        writer.bytes.insert(writer.bytes.end(), {'C', 'M', 'Y', 'K'});
        writer.f32(c.red); writer.f32(c.green); writer.f32(c.blue); writer.f32(c.black);
      } else {
        const auto s = color_in_space(c, ColorSpace::srgb);
        writer.bytes.insert(writer.bytes.end(), {'R', 'G', 'B', ' '});
        writer.f32(std::clamp(s.red, 0.0, 1.0)); writer.f32(std::clamp(s.green, 0.0, 1.0));
        writer.f32(std::clamp(s.blue, 0.0, 1.0));
      }
      writer.u16(swatch.type == SwatchType::global ? 0 : swatch.type == SwatchType::spot ? 1 : 2);
    });
    ++blocks;
    ++result.exported;
  };
  for (const auto& swatch : state.swatches)
    if (swatch.group.empty()) entry(swatch);
  for (const auto& group : state.groups) {
    const bool any = std::ranges::any_of(state.swatches, [&](const SwatchIntent& swatch) {
      return swatch.group == group.id && swatch.kind == SwatchKind::color;
    });
    if (!any) {
      for (const auto& swatch : state.swatches) if (swatch.group == group.id) entry(swatch);
      continue;
    }
    writer.block(kGroupStart, [&] { writer.name(group.name); });
    for (const auto& swatch : state.swatches) if (swatch.group == group.id) entry(swatch);
    writer.block(kGroupEnd, [] {});
    blocks += 2;
  }
  if (writer.name_too_long) {
    result.error = "ASE names cannot exceed 65534 UTF-16 code units";
    return result;
  }
  Writer header;
  header.bytes = {'A', 'S', 'E', 'F'};
  header.u16(1); header.u16(0); header.u32(blocks);
  result.bytes = std::move(header.bytes);
  result.bytes.insert(result.bytes.end(), writer.bytes.begin(), writer.bytes.end());
  return result;
}

std::string ase_export_summary(const AseExport& result, std::size_t spot_count) {
  std::string text = "Exported " + std::to_string(result.exported) + " swatch" + (result.exported == 1 ? "" : "es");
  if (result.skipped_gradients)
    text += " · skipped " + std::to_string(result.skipped_gradients) + " gradient swatch" +
        (result.skipped_gradients == 1 ? "" : "es") + " (not representable in ASE)";
  if (result.animated)
    text += " · " + std::to_string(result.animated) + " animated (animation skipped; base value written)";
  if (result.translucent) text += " · alpha skipped on " + std::to_string(result.translucent);
  if (spot_count)
    text += " · " + std::to_string(spot_count) + " spot (display-only; no separations)";
  return text;
}

}  // namespace vecto::core
