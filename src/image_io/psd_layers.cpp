#include "vecto/image_io/psd_layers.hpp"
#include "psd_format.hpp"

#include <algorithm>
#include <cstdlib>
#include <stdexcept>
#include <string_view>
#include <vector>

namespace vecto::image_io {
namespace {
// Bounds-checked big-endian cursor over the source, read through a small window so a document
// on disk is parsed with a few reads instead of loaded.
class Reader final {
 public:
  explicit Reader(const detail::ByteSource& source) : source_(source), memory_(source.memory()) {}
  [[noreturn]] static void fail() { throw std::runtime_error("Malformed Photoshop layer records"); }
  std::uint64_t tell() const noexcept { return at_; }
  std::uint64_t size() const noexcept { return source_.size(); }
  void seek(std::uint64_t at) { if (at > size()) fail(); at_ = at; }
  void skip(std::uint64_t count) { if (count > size() - at_) fail(); at_ += count; }
  std::uint64_t big(int count) {
    if (std::uint64_t(count) > size() - at_) fail();
    const auto* bytes = view(std::size_t(count));
    std::uint64_t value{};
    for (int i = 0; i < count; ++i) value = value << 8 | bytes[i];
    at_ += std::uint64_t(count);
    return value;
  }
  std::int32_t signed32() { return static_cast<std::int32_t>(static_cast<std::uint32_t>(big(4))); }
  std::array<char, 4> key() {
    std::array<char, 4> value{};
    for (auto& c : value) c = static_cast<char>(big(1));
    return value;
  }
  std::string text(std::uint64_t count) {
    if (count > size() - at_) fail();
    std::string value(static_cast<std::size_t>(count), '\0');
    source_.read_exact(at_, {reinterpret_cast<std::uint8_t*>(value.data()), value.size()});
    at_ += count;
    return value;
  }
  std::vector<std::uint8_t> bytes(std::uint64_t count) {
    if (count > size() - at_) fail();
    auto value = source_.bytes(at_, static_cast<std::size_t>(count));
    at_ += count;
    return value;
  }

 private:
  // `count` (at most 8) bytes at the cursor, which the caller checked are in the source.
  const std::uint8_t* view(std::size_t count) {
    if (!memory_.empty()) return memory_.data() + at_;
    if (at_ < window_at_ || at_ + count > window_at_ + window_.size()) {
      window_at_ = at_;
      window_.resize(static_cast<std::size_t>(std::min<std::uint64_t>(64 * 1024, size() - at_)));
      source_.read_exact(window_at_, window_);
    }
    return window_.data() + (at_ - window_at_);
  }
  const detail::ByteSource& source_;
  std::span<const std::uint8_t> memory_;
  std::vector<std::uint8_t> window_;
  std::uint64_t window_at_{}, at_{};
};

bool is(const std::array<char, 4>& key, std::string_view name) noexcept {
  return std::string_view(key.data(), key.size()) == name;
}
// PSB widens these additional-information lengths to eight bytes.
bool wide_length(const std::array<char, 4>& key) noexcept {
  constexpr std::string_view keys[]{"LMsk", "Lr16", "Lr32", "Layr", "Mt16", "Mt32", "Mtrn", "Alph",
                                    "FMsk", "lnk2", "FEid", "FXid", "PxSD", "cinf", "lnkE", "pths"};
  return std::ranges::any_of(keys, [&](std::string_view name) { return is(key, name); });
}
// Adjustment and fill layers carry no raster content of their own.
bool adjustment_key(const std::array<char, 4>& key) noexcept {
  constexpr std::string_view keys[]{"SoCo", "GdFl", "PtFl", "brit", "levl", "curv", "expA", "vibA", "hue ",
                                    "hue2", "blnc", "blwh", "phfl", "mixr", "clrL", "nvrt", "post", "thrs",
                                    "grdm", "selc"};
  return std::ranges::any_of(keys, [&](std::string_view name) { return is(key, name); });
}
void append_utf8(std::string& out, std::uint32_t code) {
  if (code < 0x80) out += char(code);
  else if (code < 0x800) { out += char(0xC0 | code >> 6); out += char(0x80 | (code & 0x3F)); }
  else if (code < 0x10000) {
    out += char(0xE0 | code >> 12); out += char(0x80 | (code >> 6 & 0x3F)); out += char(0x80 | (code & 0x3F));
  } else {
    out += char(0xF0 | code >> 18); out += char(0x80 | (code >> 12 & 0x3F));
    out += char(0x80 | (code >> 6 & 0x3F)); out += char(0x80 | (code & 0x3F));
  }
}
std::string unicode_name(Reader& r) {
  const auto count = r.big(4);
  if (count > (r.size() - r.tell()) / 2) Reader::fail();
  std::string name;
  for (std::uint64_t i = 0; i < count; ++i) {
    std::uint32_t unit = static_cast<std::uint32_t>(r.big(2));
    if (unit >= 0xD800 && unit < 0xDC00 && i + 1 < count) {
      const auto low = static_cast<std::uint32_t>(r.big(2)); ++i;
      unit = low >= 0xDC00 && low < 0xE000 ? 0x10000 + ((unit - 0xD800) << 10) + (low - 0xDC00) : 0xFFFD;
    } else if (unit >= 0xD800 && unit < 0xE000) unit = 0xFFFD;
    if (unit == 0) break;
    append_utf8(name, unit);
  }
  return name;
}

// Layer records in subimage order, then the offsets of their channel image data,
// which follows every record channel by channel.
void read_records(Reader& r, bool psb, std::uint32_t color_channels, std::vector<detail::PsdRecord>& records) {
  auto count = static_cast<std::int16_t>(r.big(2));
  if (count == -32768) Reader::fail();
  count = static_cast<std::int16_t>(std::abs(count));
  records.reserve(static_cast<std::size_t>(count));
  for (std::int16_t index = 0; index < count; ++index) {
    detail::PsdRecord record;
    auto& layer = record.layer;
    layer.subimage = static_cast<std::uint32_t>(index) + 1;
    const auto top = r.signed32(), left = r.signed32(), bottom = r.signed32(), right = r.signed32();
    layer.left = std::min(left, right); layer.top = std::min(top, bottom);
    layer.width = static_cast<std::uint32_t>(std::llabs(std::int64_t(right) - left));
    layer.height = static_cast<std::uint32_t>(std::llabs(std::int64_t(bottom) - top));
    std::uint32_t present{};
    for (auto channels = r.big(2); channels > 0; --channels) {
      const auto id = static_cast<std::int16_t>(r.big(2));
      record.channels.push_back({id, 0, r.big(psb ? 8 : 4)});
      if (id == -2) layer.masked = true;
      else if (id >= 0 && id < 16) present |= 1U << id;
    }
    layer.color_channels = color_channels > 0 && (present & ((1U << color_channels) - 1)) == (1U << color_channels) - 1;
    if (!is(r.key(), "8BIM")) Reader::fail();
    layer.blend = r.key();
    layer.opacity = static_cast<std::uint8_t>(r.big(1));
    layer.clipped = r.big(1) != 0;
    layer.hidden = (r.big(1) & 0x02) != 0;
    r.skip(1);
    const auto extra_end = r.tell() + r.big(4) + 4;
    if (extra_end > r.size()) Reader::fail();
    r.skip(r.big(4));  // Layer mask data; channel -2 reports a raster mask.
    r.skip(r.big(4));  // Blending ranges.
    const auto name = r.big(1);
    layer.name = r.text(name);
    r.skip((4 - (name + 1) % 4) % 4);
    while (extra_end - r.tell() >= 12) {
      const auto signature = r.key();
      if (!is(signature, "8BIM") && !is(signature, "8B64")) Reader::fail();
      const auto key = r.key();
      const auto length = r.big(psb && wide_length(key) ? 8 : 4);
      const auto begin = r.tell();
      if (length > extra_end - begin) Reader::fail();
      if (is(key, "luni") && length >= 4) {
        auto unicode = unicode_name(r);
        if (!unicode.empty()) layer.name = std::move(unicode);
      } else if ((is(key, "lsct") || is(key, "lsdk")) && length >= 4) {
        const auto type = r.big(4);
        layer.section = type == 1 ? PsdSection::group_open : type == 2 ? PsdSection::group_closed :
            type == 3 ? PsdSection::group_end : PsdSection::layer;
        if (length >= 12) { r.skip(4); layer.blend = r.key(); }
      } else if (is(key, "iOpa") && length >= 1) {
        layer.fill_opacity = static_cast<std::uint8_t>(r.big(1));
      } else if (is(key, "lfx2") || is(key, "lrFX") || is(key, "lmfx")) {
        layer.effects = true;
      } else if (is(key, "vmsk") || is(key, "vsms")) {
        layer.masked = true;
      } else if (adjustment_key(key)) {
        layer.adjustment = true;
      }
      r.seek(begin + length);
    }
    r.seek(extra_end);
    records.push_back(std::move(record));
  }
  for (auto& record : records)
    for (auto& channel : record.channels) {
      channel.offset = r.tell();
      r.skip(channel.length);
    }
}
}  // namespace

namespace detail {
PsdFile parse_psd(const ByteSource& source) {
  Reader r(source);
  if (source.size() < 26 || !is(r.key(), "8BPS")) throw std::runtime_error("Not a Photoshop document");
  const auto version = r.big(2);
  if (version != 1 && version != 2) throw std::runtime_error("Unsupported Photoshop document version");
  PsdFile file;
  file.psb = version == 2;
  r.skip(6);
  file.channels = static_cast<std::uint16_t>(r.big(2));
  file.height = static_cast<std::uint32_t>(r.big(4));
  file.width = static_cast<std::uint32_t>(r.big(4));
  file.depth = static_cast<std::uint16_t>(r.big(2));
  file.mode = static_cast<std::uint16_t>(r.big(2));
  // Bitmap, grayscale, indexed, RGB and CMYK color channels.
  constexpr std::uint32_t mode_channels[]{1, 1, 1, 3, 4};
  const auto color_channels = file.mode < 5 ? mode_channels[file.mode] : 0;
  r.skip(r.big(4));  // Color mode data.
  const auto resources_end = r.tell() + r.big(4) + 4;
  if (resources_end > r.size()) Reader::fail();
  while (resources_end - r.tell() >= 12) {
    if (!is(r.key(), "8BIM")) Reader::fail();
    const auto id = r.big(2);
    const auto name = r.big(1);
    r.skip(name + (name + 1) % 2);
    const auto length = r.big(4);
    if (length > resources_end - r.tell()) Reader::fail();
    if (id == 1039) { file.icc = r.bytes(length); r.skip(length % 2); }
    else r.skip(length + length % 2);
  }
  r.seek(resources_end);
  const auto section = r.big(file.psb ? 8 : 4);
  const auto section_end = r.tell() + section;
  if (section_end > r.size()) Reader::fail();
  file.image_data = section_end;
  if (!section) return file;
  const auto info = r.big(file.psb ? 8 : 4);
  const auto info_end = r.tell() + info;
  if (info_end > section_end) Reader::fail();
  if (info) {
    file.merged_alpha = static_cast<std::int16_t>(r.big(2)) < 0;
    r.seek(r.tell() - 2);
    read_records(r, file.psb, color_channels, file.records);
  }
  r.seek(info_end);
  // 16- and 32-bit documents keep their records in a global Lr16/Lr32 block.
  if (!file.records.empty() || section_end - r.tell() < 17) return file;
  r.skip(r.big(4));  // Global layer mask information.
  while (section_end - r.tell() >= 12) {
    const auto signature = r.key();
    if (!is(signature, "8BIM") && !is(signature, "8B64")) Reader::fail();
    const auto key = r.key();
    const auto length = r.big(file.psb && wide_length(key) ? 8 : 4);
    if (length > section_end - r.tell()) Reader::fail();
    if (is(key, "Lr16") || is(key, "Lr32")) {
      file.merged_alpha = static_cast<std::int16_t>(r.big(2)) < 0;
      r.seek(r.tell() - 2);
      read_records(r, file.psb, color_channels, file.records);
      break;
    }
    r.skip((length + 3) & ~std::uint64_t{3});
  }
  return file;
}
}  // namespace detail

namespace {
PsdDocument layers_of(const detail::ByteSource& source) {
  const auto file = detail::parse_psd(source);
  PsdDocument document;
  document.width = file.width; document.height = file.height; document.color_mode = file.mode;
  for (const auto& record : file.records) document.layers.push_back(record.layer);
  return document;
}
}  // namespace

PsdDocument read_psd_layers(std::span<const std::uint8_t> bytes) { return layers_of(detail::MemorySource(bytes)); }
PsdDocument read_psd_layers(const std::filesystem::path& path) { return layers_of(detail::FileSource(path)); }

}  // namespace vecto::image_io
