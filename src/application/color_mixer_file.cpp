#include "vecto/application/color_mixer.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <fstream>
#include <array>
#include <stdexcept>

// Mixer files: little-endian, versioned, surface pixels stored as the paint
// tiles' own rgba16f bytes. No compatibility with earlier development formats.
namespace vecto::application {
namespace {
constexpr char kMagic[4] = {'V', 'M', 'I', 'X'};
constexpr std::uint32_t kVersion = 2;
constexpr std::size_t kMaximumText = 4096, kMaximumColors = 64, kMaximumPins = 4096;
constexpr std::size_t kPixelBytes = 8;  // rgba16f
constexpr int kTile = core::kPaintTileSize;

class Writer final {
 public:
  void bytes(const void* data, std::size_t size) {
    const auto* begin = static_cast<const std::uint8_t*>(data);
    out_.insert(out_.end(), begin, begin + size);
  }
  template <typename T> void value(T v) {
    std::uint8_t raw[sizeof(T)];
    std::memcpy(raw, &v, sizeof(T));
    for (std::size_t i = 0; i < sizeof(T); ++i) out_.push_back(raw[i]);  // little-endian hosts only
  }
  void text(const std::string& s) {
    if (s.size() > kMaximumText) throw std::runtime_error("Mixer text is too long");
    value(static_cast<std::uint32_t>(s.size()));
    bytes(s.data(), s.size());
  }
  void color(const core::Color& c) {
    const auto srgb = core::color_in_space(c, core::ColorSpace::srgb);
    value(srgb.red); value(srgb.green); value(srgb.blue); value(srgb.alpha);
  }
  [[nodiscard]] const std::vector<std::uint8_t>& data() const noexcept { return out_; }

 private:
  std::vector<std::uint8_t> out_;
};

class Reader final {
 public:
  explicit Reader(std::vector<std::uint8_t> data) : in_(std::move(data)) {}
  void bytes(void* data, std::size_t size) {
    if (size > in_.size() - at_) throw std::runtime_error("Mixer file is truncated");
    std::memcpy(data, in_.data() + at_, size);
    at_ += size;
  }
  template <typename T> T value() {
    T v{};
    bytes(&v, sizeof(T));
    return v;
  }
  std::string text() {
    const auto size = value<std::uint32_t>();
    if (size > kMaximumText) throw std::runtime_error("Mixer file text is too long");
    std::string s(size, '\0');
    bytes(s.data(), size);
    return s;
  }
  core::Color color() {
    core::Color c;
    c.red = finite(value<double>()); c.green = finite(value<double>());
    c.blue = finite(value<double>()); c.alpha = std::clamp(finite(value<double>()), 0.0, 1.0);
    return c;
  }
  [[nodiscard]] std::size_t remaining() const noexcept { return in_.size() - at_; }

 private:
  static double finite(double v) {
    if (!std::isfinite(v)) throw std::runtime_error("Mixer file holds an invalid number");
    return v;
  }
  std::vector<std::uint8_t> in_;
  std::size_t at_{};
};

constexpr int M = kColorMixerMargin;

void write_paint(Writer& out, const core::PaintTileMap& tiles) {
  const std::array<std::uint8_t, kPixelBytes> blank{};
  for (int y = M; y < M + kColorMixerHeight; ++y)
    for (int x = M; x < M + kColorMixerWidth; ++x) {
      const auto found = tiles.find({x / kTile, y / kTile});
      if (found == tiles.end() || !found->second || found->second->format() != core::PaintPixelFormat::rgba16f) {
        out.bytes(blank.data(), blank.size());
        continue;
      }
      const auto offset = (std::size_t(y % kTile) * kTile + std::size_t(x % kTile)) * kPixelBytes;
      out.bytes(found->second->bytes().data() + offset, kPixelBytes);
    }
}

// The surface, with its edge pixels extended through the margin as generated paint is.
core::PaintTileMap read_paint(Reader& in) {
  std::vector<std::uint8_t> surface(std::size_t(kColorMixerWidth) * kColorMixerHeight * kPixelBytes);
  in.bytes(surface.data(), surface.size());
  core::PaintTileMap tiles;
  for (int tx = 0; tx * kTile < kColorMixerWidth + 2 * M; ++tx)
    for (int ty = 0; ty * kTile < kColorMixerHeight + 2 * M; ++ty) {
      std::vector<std::uint8_t> data(core::kPaintTilePixels * kPixelBytes, 0);
      for (int y = 0; y < kTile; ++y) {
        const int sy = std::clamp(ty * kTile + y - M, 0, kColorMixerHeight - 1);
        for (int x = 0; x < kTile; ++x) {
          const int sx = std::clamp(tx * kTile + x - M, 0, kColorMixerWidth - 1);
          std::memcpy(data.data() + (std::size_t(y) * kTile + std::size_t(x)) * kPixelBytes,
                      surface.data() + (std::size_t(sy) * kColorMixerWidth + std::size_t(sx)) * kPixelBytes, kPixelBytes);
        }
      }
      auto tile = core::PaintTile::from_bytes(core::PaintPixelFormat::rgba16f, std::move(data));
      if (!tile) throw std::runtime_error("Mixer file holds invalid paint");
      if (!tile->empty()) tiles[{tx, ty}] = std::make_shared<const core::PaintTile>(std::move(*tile));
    }
  return tiles;
}
}  // namespace

void write_color_mixer(const ColorMixer& mixer, const std::filesystem::path& file) {
  Writer out;
  out.bytes(kMagic, sizeof(kMagic));
  out.value(kVersion);
  out.text(mixer.name);
  out.value<std::uint8_t>(mixer.view.grid);
  out.value<std::uint8_t>(mixer.view.value);
  out.value<std::uint8_t>(mixer.view.wet);
  out.value<std::uint8_t>(static_cast<std::uint8_t>(mixer.view.rows));
  out.value(mixer.view.brush_radius);
  out.text(mixer.origin.preset);
  out.value<std::uint8_t>(mixer.origin.cel);
  out.value(mixer.origin.seed);
  if (mixer.origin.colors.size() > kMaximumColors) throw std::runtime_error("Mixer palette is too large");
  out.value(static_cast<std::uint32_t>(mixer.origin.colors.size()));
  for (const auto& swatch : mixer.origin.colors) { out.color(swatch.color); out.value(swatch.weight); }
  if (mixer.pins().size() > kMaximumPins) throw std::runtime_error("Mixer has too many pins");
  out.value(static_cast<std::uint32_t>(mixer.pins().size()));
  for (const auto& pin : mixer.pins()) {
    out.value(pin.x); out.value(pin.y); out.color(pin.color);
    out.text(pin.swatch.empty() ? std::string{} : pin.swatch.text());
  }
  write_paint(out, mixer.paint());
  std::filesystem::create_directories(file.parent_path());
  auto temporary = file;
  temporary += ".tmp";
  {
    std::ofstream stream(temporary, std::ios::binary | std::ios::trunc);
    stream.write(reinterpret_cast<const char*>(out.data().data()), std::streamsize(out.data().size()));
    if (!stream) throw std::runtime_error("Could not write the mixer file");
  }
  std::filesystem::rename(temporary, file);
}

ColorMixer read_color_mixer(const std::filesystem::path& file) {
  // Two surfaces plus bounded metadata.
  constexpr std::uintmax_t kMaximumSize =
      2 * std::uintmax_t(kColorMixerWidth) * kColorMixerHeight * kPixelBytes + (1U << 20);
  const auto size = std::filesystem::file_size(file);
  if (size > kMaximumSize) throw std::runtime_error("Mixer file is too large");
  std::vector<std::uint8_t> data(static_cast<std::size_t>(size));
  {
    std::ifstream stream(file, std::ios::binary);
    stream.read(reinterpret_cast<char*>(data.data()), std::streamsize(data.size()));
    if (!stream) throw std::runtime_error("Could not read the mixer file");
  }
  Reader in(std::move(data));
  char magic[4];
  in.bytes(magic, sizeof(magic));
  if (std::memcmp(magic, kMagic, sizeof(magic)) != 0 || in.value<std::uint32_t>() != kVersion)
    throw std::runtime_error("Not a Vecto mixer file");
  ColorMixer mixer;
  mixer.name = in.text();
  mixer.view.grid = in.value<std::uint8_t>() != 0;
  mixer.view.value = in.value<std::uint8_t>() != 0;
  mixer.view.wet = in.value<std::uint8_t>() != 0;
  mixer.view.rows = std::clamp<int>(in.value<std::uint8_t>(), kColorMixerMinimumRows, kColorMixerMaximumRows);
  mixer.view.brush_radius = std::clamp(in.value<double>(), 2.0, 48.0);
  mixer.origin.preset = in.text();
  mixer.origin.cel = in.value<std::uint8_t>() != 0;
  mixer.origin.seed = in.value<std::uint64_t>();
  const auto colors = in.value<std::uint32_t>();
  if (colors > kMaximumColors) throw std::runtime_error("Mixer file palette is too large");
  for (std::uint32_t i = 0; i < colors; ++i) {
    const auto color = in.color();
    mixer.origin.colors.push_back({color, std::max(in.value<double>(), 0.0)});
  }
  const auto pin_count = in.value<std::uint32_t>();
  if (pin_count > kMaximumPins) throw std::runtime_error("Mixer file has too many pins");
  std::vector<ColorMixerPin> pins;
  for (std::uint32_t i = 0; i < pin_count; ++i) {
    ColorMixerPin pin;
    pin.x = in.value<double>();
    pin.y = in.value<double>();
    if (!std::isfinite(pin.x) || !std::isfinite(pin.y))
      throw std::runtime_error("Mixer file holds an invalid pin position");
    pin.x = std::clamp(pin.x, 0.0, 1.0);
    pin.y = std::clamp(pin.y, 0.0, 1.0);
    pin.color = in.color();
    if (const auto swatch = in.text(); !swatch.empty()) pin.swatch = core::Uuid(swatch);
    pins.push_back(std::move(pin));
  }
  auto paint = read_paint(in);
  if (in.remaining() != 0) throw std::runtime_error("Mixer file has trailing data");
  mixer.set_paint(std::move(paint));
  mixer.set_pins(std::move(pins));
  return mixer;
}

}  // namespace vecto::application
