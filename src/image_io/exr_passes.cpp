#include "vecto/image_io/exr_passes.hpp"
#include "image_io_internal.hpp"
#include "byte_source.hpp"
#include "exr_reader.hpp"
#include "vecto/core/half_float.hpp"
#include <OpenEXR/openexr.h>
#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cctype>
#include <cerrno>
#include <cstring>
#include <exception>
#include <map>
#include <mutex>
#include <optional>
#include <set>
#include <stdexcept>
#include <thread>

// Render passes are read with the OpenEXR Core library of the pinned OIIO SDK rather
// than through OIIO: OIIO's process-wide header limit weighs every channel of a part
// (a 4K render with 120 half channels is 1.9 GB), while a pass decode allocates only
// its own pixels, bounded below by Limits. Chunks decode only the requested channels.
namespace vecto::image_io {
namespace {
using Channel = detail::ExrChannel;
using Part = detail::ExrPart;
using Reader = detail::ExrReader;

// A Cryptomatte layer named N stores its ranks in the channel sets N00, N01, … (two ranks
// each) beside an optional preview set N: they fold into one Cryptomatte pass named N.
void fold_cryptomatte_layers(const Part& part, std::vector<ExrPass>& passes) {
  for (const auto& [key, value] : part.cryptomatte) {
    if (!key.ends_with("/name") || value.empty()) continue;
    const auto rank_set = [&](const std::string& prefix) {
      return prefix.size() == value.size() + 2 && prefix.starts_with(value) &&
          std::isdigit(static_cast<unsigned char>(prefix[value.size()])) &&
          std::isdigit(static_cast<unsigned char>(prefix[value.size() + 1]));
    };
    const auto first = std::ranges::find_if(passes, [&](const ExrPass& pass) {
      return pass.prefix == value || rank_set(pass.prefix);
    });
    if (std::ranges::none_of(passes, [&](const ExrPass& pass) { return rank_set(pass.prefix); })) continue;
    ExrPass layer;
    layer.name = value;
    layer.part = first->part;
    layer.prefix = value;
    layer.cryptomatte = true;
    layer.width = first->width;
    layer.height = first->height;
    for (const auto& pass : passes)
      if (rank_set(pass.prefix))
        for (const auto& channel : pass.channels) layer.channels.push_back(pass.prefix.substr(value.size()) + "." + channel);
    const auto at = std::size_t(first - passes.begin());
    std::erase_if(passes, [&](const ExrPass& pass) { return pass.prefix == value || rank_set(pass.prefix); });
    passes.insert(passes.begin() + std::ptrdiff_t(std::min(at, passes.size())), std::move(layer));
  }
}

std::vector<ExrPass> inventory(const std::vector<Part>& parts) {
  std::vector<ExrPass> passes;
  std::set<std::string> names;
  for (std::uint32_t index = 0; index < parts.size(); ++index) {
    const auto& part = parts[index];
    std::vector<ExrPass> part_passes;
    for (const auto& channel : part.channels) {
      if (channel.name.empty()) continue;
      const auto dot = channel.name.find_last_of('.');
      const auto prefix = dot == std::string::npos ? std::string() : channel.name.substr(0, dot);
      auto pass = std::ranges::find(part_passes, prefix, &ExrPass::prefix);
      if (pass == part_passes.end()) {
        ExrPass added;
        added.part = index;
        added.prefix = prefix;
        added.name = !prefix.empty() ? prefix : !part.name.empty() ? part.name : "RGBA";
        added.width = std::uint32_t(part.display.max.x - part.display.min.x + 1);
        added.height = std::uint32_t(part.display.max.y - part.display.min.y + 1);
        part_passes.push_back(std::move(added));
        pass = std::prev(part_passes.end());
      }
      pass->channels.push_back(dot == std::string::npos ? channel.name : channel.name.substr(dot + 1));
    }
    fold_cryptomatte_layers(part, part_passes);
    for (auto& pass : part_passes) {
      if (!names.insert(pass.name).second) {
        pass.name = (part.name.empty() ? "part" + std::to_string(index) : part.name) + "/" + pass.name;
        if (!names.insert(pass.name).second) throw std::runtime_error("OpenEXR pass names are ambiguous: " + pass.name);
      }
      passes.push_back(std::move(pass));
    }
  }
  if (passes.empty()) throw std::runtime_error("OpenEXR file has no channels");
  return passes;
}
// Channel indices within the part for R, G, B (-1: zero) and optional A.
struct ChannelMap final { std::array<int, 3> rgb{}; std::optional<int> alpha; };
ChannelMap map_channels(const Part& part, const ExrPass& pass) {
  const auto index = [&](std::size_t n) {
    const auto full = pass.prefix.empty() ? pass.channels[n] : pass.prefix + "." + pass.channels[n];
    const auto found = std::ranges::find(part.channels, full, &Channel::name);
    return found == part.channels.end() ? -1 : int(found - part.channels.begin());
  };
  const auto find = [&](char component) -> std::optional<int> {
    for (std::size_t n = 0; n < pass.channels.size(); ++n)
      if (exr_channel_component(pass.channels[n]) == component) return index(n);
    return std::nullopt;
  };
  ChannelMap map;
  const auto alpha = pass.channels.size() > 1 ? find('a') : std::nullopt;
  std::vector<int> color;
  for (const std::string_view triple : {"rgb", "xyz"}) {
    const auto x = find(triple[0]), y = find(triple[1]), z = find(triple[2]);
    if (x && y && z) { color = {*x, *y, *z}; break; }
  }
  if (color.empty())
    for (std::size_t n = 0; n < pass.channels.size() && color.size() < 3; ++n)
      if (index(n) != alpha.value_or(-1)) color.push_back(index(n));
  if (color.empty() || std::ranges::any_of(color, [](int c) { return c < 0; }) || (alpha && *alpha < 0))
    throw std::runtime_error("OpenEXR pass has no readable channels: " + pass.name);
  // One channel is gray; two fill red and green, as 2D vectors and UVs are stored.
  if (color.size() == 1) color = {color[0], color[0], color[0]};
  map.rgb = {color[0], color[1], color.size() > 2 ? color[2] : -1};
  map.alpha = alpha;
  return map;
}
}  // namespace

namespace {
std::vector<DecodedImage> decode(Reader&, std::span<const ExrPassRequest>, InputSpace, const Limits&, std::stop_token,
                                 PixelStorage, const std::filesystem::path* source = nullptr);
}  // namespace

std::uint64_t exr_pass_reader_opens() noexcept { return detail::exr_reader_open_count(); }

std::vector<ExrPass> read_exr_passes(std::span<const std::uint8_t> bytes) {
  Reader reader(bytes);
  return inventory(reader.parts());
}

std::vector<ExrPass> read_exr_passes(const std::filesystem::path& path) {
  const detail::FileSource file(path);
  Reader reader(file);
  return inventory(reader.parts());
}

std::vector<DecodedImage> decode_exr_passes(std::span<const std::uint8_t> bytes, std::span<const std::string> names,
    InputSpace input, Limits limits, std::stop_token stop, PixelStorage storage, InputAlpha alpha) {
  std::vector<ExrPassRequest> requests;
  for (const auto& name : names) requests.push_back({name, alpha});
  return decode_exr_passes(bytes, requests, input, limits, stop, storage);
}

std::vector<DecodedImage> decode_exr_passes(std::span<const std::uint8_t> bytes, std::span<const ExrPassRequest> requests,
    InputSpace input, Limits limits, std::stop_token stop, PixelStorage storage) {
  if (bytes.empty() || bytes.size() > limits.source_bytes)
    throw std::runtime_error("Image source exceeds the configured byte limit or is empty");
  Reader reader(bytes);
  return decode(reader, requests, input, limits, stop, storage);
}

std::vector<DecodedImage> decode_exr_passes(const std::filesystem::path& path, std::span<const ExrPassRequest> requests,
    InputSpace input, Limits limits, std::stop_token stop, PixelStorage storage) {
  detail::cancelled(stop);
  const detail::FileSource file(path);
  if (!file.size()) throw std::runtime_error("Image source is empty");
  Reader reader(file);
  return decode(reader, requests, input, limits, stop, storage, &path);
}

namespace {
std::vector<DecodedImage> decode(Reader& reader, std::span<const ExrPassRequest> requests,
    InputSpace input, const Limits& limits, std::stop_token stop, PixelStorage storage,
    const std::filesystem::path* source) {
  detail::cancelled(stop);
  detail::initialize_codec_runtime();
  if (input != InputSpace::automatic && input != InputSpace::assign_srgb && input != InputSpace::assign_linear_srgb)
    throw std::runtime_error("Unsupported input interpretation");
  for (const auto& request : requests)
    if (request.alpha != InputAlpha::automatic && request.alpha != InputAlpha::straight &&
        request.alpha != InputAlpha::premultiplied && request.alpha != InputAlpha::ignore)
      throw std::runtime_error("Unsupported alpha interpretation");
  const auto& parts = reader.parts();
  const auto passes = inventory(parts);
  std::vector<const ExrPass*> wanted;
  for (const auto& request : requests) {
    const auto found = std::ranges::find(passes, request.name, &ExrPass::name);
    if (found == passes.end())
      throw std::runtime_error("Pass '" + request.name + "' is no longer in the file: choose another pass or Relink");
    wanted.push_back(&*found);
  }
  std::vector<DecodedImage> results(requests.size());
  std::map<std::uint32_t, std::vector<std::size_t>> by_part;
  for (std::size_t n = 0; n < wanted.size(); ++n) {
    if (wanted[n]->cryptomatte) results[n] = detail::decode_exr_cryptomatte(reader, *wanted[n], limits, stop, source);
    else by_part[wanted[n]->part].push_back(n);
  }
  const bool half = storage == PixelStorage::half;
  const bool linear_input = input == InputSpace::assign_linear_srgb;
  std::size_t working{};
  color::Processor conversion(color::Direction::srgb_to_working);
  for (const auto& [index, members] : by_part) {
    const auto& part = parts[index];
    const int width = part.data.max.x - part.data.min.x + 1, height = part.data.max.y - part.data.min.y + 1;
    const auto count = detail::pixel_count(std::uint32_t(width), std::uint32_t(height), limits);
    struct Target final { DecodedImage* image; ChannelMap map; bool coverage{}, associated{}; std::uint8_t compact{}; };
    std::vector<Target> targets;
    std::vector<int> needed(part.channels.size(), -1);  // Part channel -> decode plane, or -1 (skipped).
    int planes{};
    for (const auto n : members) {
      auto& image = results[n];
      auto& m = image.metadata;
      m.source_width = m.width = std::uint32_t(width); m.source_height = m.height = std::uint32_t(height);
      m.orientation = 1;
      m.channels = int(wanted[n]->channels.size());
      m.format = "openexr";
      m.data_x = part.data.min.x; m.data_y = part.data.min.y;
      m.full_x = part.display.min.x; m.full_y = part.display.min.y;
      m.full_width = part.display.max.x - part.display.min.x + 1;
      m.full_height = part.display.max.y - part.display.min.y + 1;
      if (input == InputSpace::automatic) {
        m.warning = "Assign an explicit input color space";
        continue;
      }
      m.interpretation = linear_input ? Interpretation::assigned_linear_srgb : Interpretation::assigned_srgb;
      const auto map = map_channels(part, *wanted[n]);
      const auto alpha_mode = requests[n].alpha;
      const bool coverage = map.alpha && alpha_mode != InputAlpha::ignore;
      // EXR stores associated alpha; Straight overrides the file.
      const bool associated = coverage && alpha_mode != InputAlpha::straight;
      for (const int c : map.rgb) if (c >= 0 && needed[std::size_t(c)] < 0) needed[std::size_t(c)] = planes++;
      if (coverage && needed[std::size_t(*map.alpha)] < 0) needed[std::size_t(*map.alpha)] = planes++;
      // A pass without alpha keeps only its own channels (gray, x/y or rgb); its RGBA is exact.
      const std::uint8_t compact = !half || !linear_input || coverage ? 0
          : map.rgb[0] == map.rgb[1] && map.rgb[1] == map.rgb[2] ? 1 : map.rgb[2] < 0 ? 2 : 3;
      if ((working += count * (compact ? compact * sizeof(std::uint16_t)
                               : half ? sizeof(std::array<std::uint16_t, 4>) : sizeof(color::Pixel))) > limits.working_bytes)
        throw std::runtime_error("Render passes exceed the configured working-memory limit");
      if (compact) { image.compact_channels = compact; image.compact_half.resize(count * compact); }
      else if (half) image.half_pixels.resize(count); else image.pixels.resize(count);
      targets.push_back({&image, map, coverage, associated, compact});
    }
    if (targets.empty()) continue;
    detail::decode_exr_bands(reader, index, needed, planes, limits.working_bytes, stop,
        [&](const float* decoded, std::size_t plane_size, int first, int rows) {
      std::vector<color::Pixel> rgba(static_cast<std::size_t>(width));
      std::vector<std::uint8_t> light(static_cast<std::size_t>(width));
      for (int row = 0; row < rows; ++row) {
        const int y = first + row;
        for (const auto& target : targets) {
          const auto& map = target.map;
          const auto sample = [&](int channel, int x) {
            return decoded[std::size_t(needed[std::size_t(channel)]) * plane_size +
                           std::size_t(row) * std::size_t(width) + std::size_t(x)];
          };
          for (int x = 0; x < width; ++x)
            rgba[std::size_t(x)] = {sample(map.rgb[0], x), sample(map.rgb[1], x),
                                    map.rgb[2] >= 0 ? sample(map.rgb[2], x) : 0.F,
                                    target.coverage ? sample(*map.alpha, x) : 1.F};
          // As decode(): zero-alpha premultiplied RGB is light without coverage and
          // converts as an opaque color; sRGB assignment converts straight color.
          if (!linear_input) {
            if (target.associated) for (std::size_t x = 0; x < rgba.size(); ++x) {
              auto& pixel = rgba[x];
              light[x] = pixel[3] <= 0;
              if (light[x]) pixel[3] = 1;
              else for (int c = 0; c < 3; ++c) pixel[c] /= pixel[3];
            }
            conversion.apply(rgba);
            if (target.associated) for (std::size_t x = 0; x < rgba.size(); ++x) if (light[x]) rgba[x][3] = 0;
          }
          auto& image = *target.image;
          std::uint64_t nonfinite{};
          for (int x = 0; x < width; ++x) {
            auto pixel = rgba[std::size_t(x)];
            const auto at = std::size_t(y) * std::size_t(width) + std::size_t(x);
            if (detail::mark_nonfinite(pixel)) {
              ++nonfinite;
              if (target.compact) {
                for (std::size_t c = 0; c < target.compact; ++c)
                  image.compact_half[at * target.compact + c] = detail::half_nan;
              } else if (half) image.half_pixels[at].fill(detail::half_nan);
              else image.pixels[at] = pixel;
              continue;
            }
            if (pixel[3] < 0 || pixel[3] > 1) throw std::runtime_error("Image alpha is outside [0,1]");
            if (!target.associated || (!linear_input && pixel[3] > 0)) for (int c = 0; c < 3; ++c) pixel[c] *= pixel[3];
            if (pixel[3] == 0 && !target.associated) pixel = {};
            if (target.compact) {
              for (std::size_t c = 0; c < target.compact; ++c)
                image.compact_half[at * target.compact + c] = core::float_to_half(pixel[c]);
            } else if (half) image.half_pixels[at] = {core::float_to_half(pixel[0]), core::float_to_half(pixel[1]),
                                               core::float_to_half(pixel[2]), core::float_to_half(pixel[3])};
            else image.pixels[at] = pixel;
          }
          // Bands decode in parallel into one image.
          if (nonfinite) std::atomic_ref(image.nonfinite_pixels).fetch_add(nonfinite, std::memory_order_relaxed);
        }
      }
    });
    detail::cancelled(stop);
  }
  detail::cancelled(stop);
  return results;
}
}  // namespace

}  // namespace vecto::image_io
