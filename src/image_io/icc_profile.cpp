#include "icc_profile.hpp"
#include <array>
#include <cmath>
#include <cstring>
#include <string>
#include <string_view>
#include <vector>

namespace vecto::image_io::detail {
namespace {
using core::color_math::ColorMatrix;
// s15.16 storage is exact to 1.5e-5; published profiles differ from each other by
// rounded adaptation matrices and sampled curves, well inside these bounds, while
// sRGB/P3/Adobe RGB colorants and sRGB/gamma-2.2 curves differ by far more.
constexpr double kColorantTolerance = 1e-3, kCurveTolerance = 1e-3;

struct Reader {
  std::span<const std::uint8_t> bytes;
  [[nodiscard]] bool has(std::size_t offset, std::size_t size) const noexcept {
    return offset <= bytes.size() && size <= bytes.size() - offset;
  }
  [[nodiscard]] std::uint32_t u32(std::size_t o) const noexcept {
    return std::uint32_t(bytes[o]) << 24 | std::uint32_t(bytes[o + 1]) << 16 |
        std::uint32_t(bytes[o + 2]) << 8 | bytes[o + 3];
  }
  [[nodiscard]] std::uint16_t u16(std::size_t o) const noexcept {
    return static_cast<std::uint16_t>(bytes[o] << 8 | bytes[o + 1]);
  }
  [[nodiscard]] double s15(std::size_t o) const noexcept {
    return static_cast<std::int32_t>(u32(o)) / 65536.0;
  }
  [[nodiscard]] bool sig(std::size_t o, std::string_view s) const noexcept {
    return has(o, 4) && std::memcmp(bytes.data() + o, s.data(), 4) == 0;
  }
};
struct Tag { std::size_t offset{}, size{}; };

using core::color_math::d65_to_d50;
constexpr std::array kProfileToXyz{core::color_math::kSrgbToXyz, core::color_math::kAdobeRgbToXyz,
                                   core::color_math::kDisplayP3ToXyz};

// Evaluates a curv/para tone curve at x in [0,1]; nullopt for unsupported forms.
std::optional<double> curve(const Reader& r, Tag tag, double x) noexcept {
  if (tag.size < 12) return std::nullopt;
  if (r.sig(tag.offset, "curv")) {
    const auto count = r.u32(tag.offset + 8);
    if (count == 0) return x;
    if (count > (tag.size - 12) / 2) return std::nullopt;
    if (count == 1) return std::pow(x, r.u16(tag.offset + 12) / 256.0);
    const double position = x * (count - 1);
    const auto i = std::min<std::size_t>(static_cast<std::size_t>(position), count - 2);
    const double a = r.u16(tag.offset + 12 + i * 2) / 65535.0, b = r.u16(tag.offset + 14 + i * 2) / 65535.0;
    return a + (b - a) * (position - static_cast<double>(i));
  }
  if (!r.sig(tag.offset, "para")) return std::nullopt;
  constexpr std::array<std::size_t, 5> counts{1, 3, 4, 5, 7};
  const auto type = r.u16(tag.offset + 8);
  if (type >= counts.size() || tag.size < 12 + counts[type] * 4) return std::nullopt;
  double p[7]{0, 1, 0, 0, 0, 0, 0};
  for (std::size_t i = 0; i < counts[type]; ++i) p[i] = r.s15(tag.offset + 12 + i * 4);
  const double g = p[0], a = p[1], b = p[2], c = p[3], d = p[4], e = p[5], f = p[6];
  const auto power = [&](double v) { return v > 0 ? std::pow(v, g) : 0.0; };
  switch (type) {
    case 0: return power(x);
    case 1: return a != 0 && x >= -b / a ? power(a * x + b) : 0.0;
    case 2: return a != 0 && x >= -b / a ? power(a * x + b) + c : c;
    case 3: return x >= d ? power(a * x + b) : c * x;
    default: return x >= d ? power(a * x + b) + e : c * x + f;
  }
}
}  // namespace

std::optional<core::ColorProfile> identify_icc_profile(std::span<const std::uint8_t> icc) noexcept {
  const Reader r{icc};
  if (!r.has(0, 132) || r.u32(0) < 132 || r.u32(0) > icc.size() || !r.sig(36, "acsp") ||
      !r.sig(16, "RGB ") || !r.sig(20, "XYZ ") ||
      !(r.sig(12, "mntr") || r.sig(12, "scnr") || r.sig(12, "spac")))
    return std::nullopt;
  const std::size_t size = r.u32(0), count = r.u32(128);
  if (count > (size - 132) / 12) return std::nullopt;
  std::array<Tag, 6> tags{};
  constexpr std::array<std::string_view, 6> names{"rXYZ", "gXYZ", "bXYZ", "rTRC", "gTRC", "bTRC"};
  for (std::size_t i = 0; i < count; ++i) {
    const std::size_t entry = 132 + i * 12;
    const Tag tag{r.u32(entry + 4), r.u32(entry + 8)};
    if (tag.offset > size || tag.size > size - tag.offset) return std::nullopt;
    // A CMM prefers LUT transforms over the matrix/TRC model; do not guess them.
    for (auto lut : {"A2B0", "A2B1", "A2B2", "D2B0", "D2B1", "D2B2"})
      if (r.sig(entry, lut)) return std::nullopt;
    for (std::size_t n = 0; n < names.size(); ++n) if (r.sig(entry, names[n])) tags[n] = tag;
  }
  ColorMatrix colorants{};
  for (int column = 0; column < 3; ++column) {
    const auto tag = tags[column];
    if (tag.size < 20 || !r.sig(tag.offset, "XYZ ")) return std::nullopt;
    for (int row = 0; row < 3; ++row) colorants[row * 3 + column] = r.s15(tag.offset + 8 + row * 4);
  }
  constexpr auto adapt = d65_to_d50();
  for (const auto profile : core::kColorProfiles) {
    const auto expected = core::color_math::color_multiply(adapt, kProfileToXyz[static_cast<std::size_t>(profile)]);
    bool match = true;
    for (std::size_t i = 0; i < 9 && match; ++i) match = std::abs(colorants[i] - expected[i]) <= kColorantTolerance;
    for (int channel = 3; channel < 6 && match; ++channel)
      for (int step = 0; step <= 256 && match; ++step) {
        const double x = step / 256.0;
        const auto value = curve(r, tags[channel], x);
        match = value && std::abs(*value - core::color_math::decode_transfer(profile, x)) <= kCurveTolerance;
      }
    if (match) return profile;
  }
  return std::nullopt;
}

std::vector<std::uint8_t> built_in_icc_profile(core::ColorProfile profile) {
  std::vector<std::uint8_t> out(128);
  const auto u32 = [](std::vector<std::uint8_t>& v, std::uint32_t x) {
    for (int shift = 24; shift >= 0; shift -= 8) v.push_back(static_cast<std::uint8_t>(x >> shift));
  };
  const auto s15 = [&](std::vector<std::uint8_t>& v, double x) {
    u32(v, static_cast<std::uint32_t>(static_cast<std::int32_t>(std::lround(x * 65536))));
  };
  const auto sig = [](std::vector<std::uint8_t>& v, std::string_view s) { v.insert(v.end(), s.begin(), s.end()); };
  const auto text = [&](std::string_view value) {  // multiLocalizedUnicodeType, en-US
    std::vector<std::uint8_t> v;
    sig(v, "mluc"); u32(v, 0); u32(v, 1); u32(v, 12); sig(v, "enUS");
    u32(v, static_cast<std::uint32_t>(value.size() * 2)); u32(v, 28);
    for (const char c : value) { v.push_back(0); v.push_back(static_cast<std::uint8_t>(c)); }
    return v;
  };
  const auto xyz = [&](double x, double y, double z) {
    std::vector<std::uint8_t> v; sig(v, "XYZ "); u32(v, 0); s15(v, x); s15(v, y); s15(v, z); return v;
  };
  constexpr auto adapt = d65_to_d50();
  const auto colorants = core::color_math::color_multiply(adapt, kProfileToXyz[static_cast<std::size_t>(profile)]);
  std::vector<std::uint8_t> chad, trc;
  sig(chad, "sf32"); u32(chad, 0); for (const double value : adapt) s15(chad, value);
  if (profile == core::ColorProfile::adobe_rgb) {  // Pure 563/256 power law, as Adobe's u8Fixed8 curve.
    sig(trc, "curv"); u32(trc, 0); u32(trc, 1); trc.push_back(0x02); trc.push_back(0x33); trc.push_back(0); trc.push_back(0);
  } else {  // IEC 61966-2.1 piecewise curve, shared by sRGB and Display P3.
    sig(trc, "para"); u32(trc, 0); trc.insert(trc.end(), {0, 3, 0, 0});
    for (const double value : {2.4, 1 / 1.055, .055 / 1.055, 1 / 12.92, .04045}) s15(trc, value);
  }
  const auto label = core::color_profile_label(profile);
  const std::vector<std::pair<std::string_view, std::vector<std::uint8_t>>> tags{
      {"desc", text(label)}, {"cprt", text("No copyright, use freely")},
      {"wtpt", xyz(.9642, 1, .8249)}, {"chad", chad},
      {"rXYZ", xyz(colorants[0], colorants[3], colorants[6])},
      {"gXYZ", xyz(colorants[1], colorants[4], colorants[7])},
      {"bXYZ", xyz(colorants[2], colorants[5], colorants[8])},
      {"rTRC", trc}, {"gTRC", trc}, {"bTRC", trc}};
  std::vector<std::uint8_t> table, data;
  u32(table, static_cast<std::uint32_t>(tags.size()));
  const std::size_t base = 128 + 4 + tags.size() * 12;
  std::size_t shared_trc = 0;
  for (const auto& [name, bytes] : tags) {
    const bool reuse = name[1] == 'T' && name[0] != 'r';  // gTRC/bTRC share rTRC's data.
    if (!reuse) {
      if (name == "rTRC") shared_trc = base + data.size();
      data.insert(data.end(), bytes.begin(), bytes.end());
      while (data.size() % 4) data.push_back(0);
    }
    sig(table, name);
    u32(table, static_cast<std::uint32_t>(reuse ? shared_trc : base + data.size() - ((bytes.size() + 3) & ~std::size_t{3})));
    u32(table, static_cast<std::uint32_t>(bytes.size()));
  }
  out.insert(out.end(), table.begin(), table.end());
  out.insert(out.end(), data.begin(), data.end());
  std::vector<std::uint8_t> header;
  u32(header, static_cast<std::uint32_t>(out.size())); u32(header, 0); u32(header, 0x04300000);
  sig(header, "mntr"); sig(header, "RGB "); sig(header, "XYZ ");
  for (const std::uint16_t part : {2026, 1, 1, 0, 0, 0})
    { header.push_back(static_cast<std::uint8_t>(part >> 8)); header.push_back(static_cast<std::uint8_t>(part)); }
  sig(header, "acsp"); u32(header, 0); u32(header, 0); u32(header, 0); u32(header, 0);
  u32(header, 0); u32(header, 0); u32(header, 0);  // attributes (8 bytes), rendering intent
  s15(header, .9642); s15(header, 1); s15(header, .8249);
  u32(header, 0);  // creator; the zero profile ID below means "not calculated"
  header.resize(128, 0);
  std::copy(header.begin(), header.end(), out.begin());
  return out;
}
}  // namespace vecto::image_io::detail

namespace vecto::image_io {
std::vector<std::uint8_t> built_in_icc_profile(core::ColorProfile profile) {
  return detail::built_in_icc_profile(profile);
}
}  // namespace vecto::image_io
