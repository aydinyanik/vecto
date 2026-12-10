// Streaming decoder for 3D Gaussian Splatting `.ply` captures (gaussian-splats.md 4.1,
// widened by section 10 item 9): binary little- or big-endian or ASCII, SH degree 0-4
// and optional spherical-beta colour lobes.
#include "vecto/core/gaussian_splat_source.hpp"

#include "ply_layout.hpp"
#include "splat_pack.hpp"
#include "splat_stream.hpp"
#include "vecto/color/icc.hpp"
#include "vecto/core/half_float.hpp"

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstring>
#include <fstream>
#include <string>
#include <string_view>

namespace vecto::core {
namespace {

using splat_ply::Format;
using splat_ply::Layout;
using splat_ply::Property;
using splat_ply::ScalarType;
using splat_stream::ChunkReader;
using splat_stream::report;

constexpr std::size_t kHeaderLimit = 64U << 10;
// The trainers' softplus sharpness for lobe amplitudes, so softplus(0) = 0.1.
constexpr float kLobeSoftplusSharpness = 6.9314718F;

[[noreturn]] void refuse(const std::string& message) {
  throw GaussianSplatRefused(message);
}

template <class T>
T load(const std::uint8_t* bytes, bool big_endian) {
  std::array<std::uint8_t, sizeof(T)> raw{};
  std::memcpy(raw.data(), bytes, sizeof(T));
  if (big_endian != (std::endian::native == std::endian::big)) std::reverse(raw.begin(), raw.end());
  return std::bit_cast<T>(raw);
}

float read_scalar(ScalarType type, const std::uint8_t* bytes, bool big_endian) {
  switch (type) {
    case ScalarType::int8: return static_cast<float>(load<std::int8_t>(bytes, big_endian));
    case ScalarType::uint8: return static_cast<float>(load<std::uint8_t>(bytes, big_endian));
    case ScalarType::int16: return static_cast<float>(load<std::int16_t>(bytes, big_endian));
    case ScalarType::uint16: return static_cast<float>(load<std::uint16_t>(bytes, big_endian));
    case ScalarType::int32: return static_cast<float>(load<std::int32_t>(bytes, big_endian));
    case ScalarType::uint32: return static_cast<float>(load<std::uint32_t>(bytes, big_endian));
    case ScalarType::float32: return load<float>(bytes, big_endian);
    case ScalarType::float64: return static_cast<float>(load<double>(bytes, big_endian));
  }
  return 0;
}

using splat_pack::from_snorm16;
using splat_pack::high_half;
using splat_pack::low_half;
using splat_pack::pack;
using splat_pack::snorm16;

float lobe_softplus(float value) {
  const float x = kLobeSoftplusSharpness * value;
  return (std::max(x, 0.0F) + std::log1p(std::exp(-std::abs(x)))) / kLobeSoftplusSharpness;
}

class Decoder final {
 public:
  Decoder(const Layout& layout, GaussianSplatSource& out) : layout_(layout), out_(out), bounds_(layout.count) {
    rest_coefficients_ = splat_rest_coefficients(layout.degree);
    rest_values_.resize(rest_coefficients_ * 3);
    if (layout.normals) normals_.resize(layout.count);
  }

  // `at(property)` reads one value of the current vertex.
  template <class Read>
  void record(const Read& at, std::size_t index) {
    splat_pack::SplatValues splat;
    for (int i = 0; i < 3; ++i) splat.centre[i] = at(layout_.centre[i]);
    for (int i = 0; i < 3; ++i) splat.log_scale[i] = at(layout_.scale[i]);
    for (int i = 0; i < 4; ++i) splat.rotation[i] = at(layout_.rotation[i]);
    for (int i = 0; i < 3; ++i) splat.dc[i] = at(layout_.dc[i]);
    const float logit = at(layout_.opacity);
    splat.opacity = std::isfinite(logit) ? 1.0F / (1.0F + std::exp(-logit)) : logit;
    splat_pack::write_base(out_, index, splat);
    bounds_.add(splat.centre);

    if (!normals_.empty()) {
      std::array<float, 3> normal{};
      for (int i = 0; i < 3; ++i) normal[static_cast<std::size_t>(i)] = at(layout_.normal[static_cast<std::size_t>(i)]);
      const float length = std::sqrt(normal[0] * normal[0] + normal[1] * normal[1] + normal[2] * normal[2]);
      if (std::isfinite(length) && length > 0.5F && length < 1.5F) {
        normals_[index] = encode_splat_normal({normal[0] / length, normal[1] / length, normal[2] / length});
      } else {
        // One point without a normal (a trainer's zeros): the file carries none.
        normals_.clear();
      }
    }

    if (rest_coefficients_ > 0) {
      // File order is channel-major (all red, then green, then blue); store
      // coefficient-major so a shader reads one coefficient's colour together.
      for (std::size_t channel = 0; channel < 3; ++channel) {
        for (std::size_t k = 0; k < rest_coefficients_; ++k) {
          rest_values_[k * 3 + channel] = at(layout_.rest[channel * rest_coefficients_ + k]);
        }
      }
      splat_pack::write_rest(out_, index, rest_values_);
    }

    // Lobes are field-major in the file: sb_params_{field * lobes + lobe}, fields
    // r, g, b, theta, phi, beta. Stored decoded (amplitude, exponent, axis).
    const unsigned lobes = layout_.lobes;
    auto* lobe_words = out_.lobe_words.data() + index * lobes * kSplatLobeWords;
    for (unsigned lobe = 0; lobe < lobes; ++lobe) {
      std::array<float, 6> field{};
      for (unsigned f = 0; f < 6; ++f) {
        field[f] = at(layout_.lobe[f * lobes + lobe]);
        if (!std::isfinite(field[f])) refuse("Splat " + std::to_string(index) + " has a non-finite value");
      }
      const float theta = field[3];
      const float phi = field[4];
      const float exponent = 4.0F * std::exp(std::clamp(field[5], -20.0F, 9.0F));
      auto* words = lobe_words + lobe * kSplatLobeWords;
      words[0] = pack(float_to_half(lobe_softplus(field[0])), float_to_half(lobe_softplus(field[1])));
      words[1] = pack(float_to_half(lobe_softplus(field[2])), float_to_half(exponent));
      words[2] = pack(snorm16(std::sin(theta) * std::cos(phi)), snorm16(std::sin(theta) * std::sin(phi)));
      words[3] = pack(snorm16(std::cos(theta)), 0);
    }
  }

  void finish_bounds() { bounds_.finish(out_); }

  // Measured normals, when every point of the file had one; derive_splat_relighting keeps them.
  void finish_normals() {
    if (normals_.size() == out_.count && out_.count > 0) out_.normals = std::move(normals_);
  }

 private:
  const Layout& layout_;
  GaussianSplatSource& out_;
  splat_pack::Bounds bounds_;
  std::size_t rest_coefficients_{};
  std::vector<float> rest_values_;
  std::vector<std::uint32_t> normals_;
};

void decode_binary(ChunkReader& reader, std::size_t filled, std::size_t offset, const Layout& layout,
                   Decoder& decoder, const std::function<void(float)>& progress) {
  const bool big_endian = layout.format == Format::binary_big_endian;
  // Records may straddle chunk boundaries; `carry` holds a partial record.
  std::vector<std::uint8_t> carry(layout.stride);
  std::size_t carried = 0;
  std::size_t skip = layout.skip_bytes;
  std::size_t decoded = 0;
  std::size_t next_report = 0;
  const std::uint8_t* record = nullptr;
  const auto at = [&](const Property& property) { return read_scalar(property.type, record + property.offset, big_endian); };
  while (decoded < layout.count) {
    if (offset >= filled) {
      filled = reader.next();
      offset = 0;
      if (filled == 0) {
        refuse("The .ply file ends after " + std::to_string(decoded) + " of " + std::to_string(layout.count) +
               " splats");
      }
    }
    if (skip > 0) {
      const std::size_t take = std::min(skip, filled - offset);
      skip -= take;
      offset += take;
      continue;
    }
    if (carried > 0) {
      const std::size_t take = std::min(layout.stride - carried, filled - offset);
      std::memcpy(carry.data() + carried, reader.data() + offset, take);
      carried += take;
      offset += take;
      if (carried == layout.stride) {
        record = carry.data();
        decoder.record(at, decoded++);
        carried = 0;
      }
      continue;
    }
    while (decoded < layout.count && filled - offset >= layout.stride) {
      record = reader.data() + offset;
      decoder.record(at, decoded++);
      offset += layout.stride;
    }
    if (decoded < layout.count && offset < filled) {
      carried = filled - offset;  // Less than one stride: the loop above took every whole record.
      std::memcpy(carry.data(), reader.data() + offset, carried);
      offset = filled;
    }
    report(progress, decoded, layout.count, next_report);
  }
}

// ASCII files are rare and small: the identity hash reads the file once, then a text
// stream parses the vertex lines after the header and any preceding elements.
void decode_ascii(const std::filesystem::path& path, std::size_t body, const Layout& layout, Decoder& decoder,
                  std::stop_token stop, const std::function<void(float)>& progress) {
  std::ifstream text(path, std::ios::binary);
  text.seekg(static_cast<std::streamoff>(body));
  std::string line;
  for (std::size_t i = 0; i < layout.skip_lines; ++i) {
    if (!std::getline(text, line)) refuse("The .ply file ends before its vertices");
  }
  std::vector<float> values(layout.stride);
  const auto at = [&](const Property& property) { return values[property.offset]; };
  std::size_t next_report = 0;
  for (std::size_t index = 0; index < layout.count; ++index) {
    if ((index & 0xffffU) == 0 && stop.stop_requested()) throw GaussianSplatCancelled();
    for (auto& value : values) {
      double parsed = 0;
      if (!(text >> parsed)) {
        refuse("The .ply file ends after " + std::to_string(index) + " of " + std::to_string(layout.count) +
               " splats");
      }
      value = static_cast<float>(parsed);
    }
    decoder.record(at, index);
    report(progress, index + 1, layout.count, next_report);
  }
}

}  // namespace

std::shared_ptr<const GaussianSplatSource> load_gaussian_splat_ply(
    const std::filesystem::path& path, const ResourceBudget& budget, std::stop_token stop,
    GaussianSplatLimits limits, const std::function<void(float)>& progress) {
  std::ifstream file(path, std::ios::binary);
  if (!file) refuse("Cannot open the .ply file");
  color::icc::Sha256 hash;
  ChunkReader reader(file, hash, stop);

  // The header is text ending in "end_header\n" within the first chunk.
  const std::size_t filled = reader.next();
  const std::string_view head(reinterpret_cast<const char*>(reader.data()), std::min(filled, kHeaderLimit));
  if (head.substr(0, 3) != "ply") refuse("Not a .ply file");
  const auto marker = head.find("end_header");
  if (marker == std::string_view::npos) refuse("The .ply header is missing or too long");
  auto body = head.find('\n', marker);
  if (body == std::string_view::npos) refuse("The .ply header is missing or too long");
  ++body;
  const auto layout = splat_ply::parse_header(head.substr(0, body), limits);

  auto result = std::make_shared<GaussianSplatSource>();
  result->antialiased = layout.antialiased;
  result->reservation = splat_pack::allocate(*result, layout.count, layout.degree, layout.lobes, budget);
  if (layout.compressed) {
    splat_stream::ByteStream stream(reader, filled, body, ".ply");
    splat_ply::decode_compressed(stream, layout, *result, progress);
    stream.drain();
    result->fingerprint = hash.hex();
    if (progress) progress(1.0F);
    return result;
  }
  Decoder decoder(layout, *result);
  if (layout.format == Format::ascii) {
    decode_ascii(path, body, layout, decoder, stop, progress);
  } else {
    decode_binary(reader, filled, body, layout, decoder, progress);
  }
  // Hash the remainder so the identity covers every byte of the file.
  while (reader.next() > 0) {
  }
  decoder.finish_bounds();
  decoder.finish_normals();
  result->fingerprint = hash.hex();
  if (progress) progress(1.0F);
  return result;
}

GaussianSplat splat_at(const GaussianSplatSource& source, std::size_t index) {
  const auto* base = source.base.data() + index * kSplatBaseWords;
  GaussianSplat splat;
  splat.centre = {std::bit_cast<float>(base[0]), std::bit_cast<float>(base[1]), std::bit_cast<float>(base[2])};
  splat.rotation = {from_snorm16(low_half(base[3])), from_snorm16(high_half(base[3])),
                    from_snorm16(low_half(base[4])), from_snorm16(high_half(base[4]))};
  splat.scale = {std::exp(half_to_float(low_half(base[5]))), std::exp(half_to_float(high_half(base[5]))),
                 std::exp(half_to_float(low_half(base[6])))};
  splat.opacity = static_cast<float>(high_half(base[6])) / 65535.0F;
  splat.sh0 = {half_to_float(low_half(base[7])), half_to_float(high_half(base[7])), half_to_float(low_half(base[8]))};
  return splat;
}

std::array<float, 3> splat_rest_at(const GaussianSplatSource& source, std::size_t index, std::size_t coefficient) {
  const std::size_t words = splat_rest_words(source.sh_degree);
  const auto* rest = source.rest.data() + index * words;
  const auto half = [&](std::size_t h) {
    const std::uint32_t word = rest[h / 2];
    return half_to_float((h % 2) ? high_half(word) : low_half(word));
  };
  return {half(coefficient * 3), half(coefficient * 3 + 1), half(coefficient * 3 + 2)};
}

GaussianSplatLobe splat_lobe_at(const GaussianSplatSource& source, std::size_t index, unsigned lobe) {
  const auto* words = source.lobe_words.data() + (index * source.lobes + lobe) * kSplatLobeWords;
  GaussianSplatLobe result;
  result.amplitude = {half_to_float(low_half(words[0])), half_to_float(high_half(words[0])),
                      half_to_float(low_half(words[1]))};
  result.exponent = half_to_float(high_half(words[1]));
  result.axis = {from_snorm16(low_half(words[2])), from_snorm16(high_half(words[2])), from_snorm16(low_half(words[3]))};
  return result;
}

}  // namespace vecto::core
