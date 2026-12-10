#include "exr_reader.hpp"
#include "image_io_internal.hpp"
#include "vecto/core/cryptomatte.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <charconv>
#include <cmath>
#include <fstream>
#include <iterator>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <unordered_map>

// Cryptomatte layers (https://github.com/Psyop/Cryptomatte, specification 1.2): rank channel
// sets <name>00, <name>01, … hold (id, coverage) in (R, G) and (B, A); ids are float32 bit
// patterns of MurmurHash3 name hashes; the header's cryptomatte/<key>/manifest (or the
// manif_file sidecar beside the file) maps names to hexadecimal ids.
namespace vecto::image_io::detail {
namespace {

// Reads a JSON object of string values ({"name": "hex", …}); returns nullopt on malformed text.
std::optional<std::vector<std::pair<std::string, std::string>>> parse_manifest(std::string_view text) {
  std::vector<std::pair<std::string, std::string>> entries;
  std::size_t at = 0;
  const auto skip = [&] {
    while (at < text.size() && (text[at] == ' ' || text[at] == '\t' || text[at] == '\n' || text[at] == '\r')) ++at;
  };
  const auto string = [&]() -> std::optional<std::string> {
    skip();
    if (at >= text.size() || text[at] != '"') return std::nullopt;
    ++at;
    std::string value;
    while (at < text.size() && text[at] != '"') {
      char c = text[at++];
      if (c == '\\') {
        if (at >= text.size()) return std::nullopt;
        c = text[at++];
        switch (c) {
          case 'n': value += '\n'; continue;
          case 't': value += '\t'; continue;
          case 'r': value += '\r'; continue;
          case 'b': value += '\b'; continue;
          case 'f': value += '\f'; continue;
          case 'u': {
            const auto code_unit = [&]() -> std::optional<unsigned> {
              if (text.size() - at < 4) return std::nullopt;
              unsigned code{};
              const auto result = std::from_chars(text.data() + at, text.data() + at + 4, code, 16);
              if (result.ec != std::errc{} || result.ptr != text.data() + at + 4) {
                return std::nullopt;
              }
              at += 4;
              return code;
            };
            const auto first = code_unit();
            if (!first) return std::nullopt;
            unsigned code = *first;
            if (code >= 0xD800 && code <= 0xDBFF) {
              // Keep the remaining name when a surrogate has no matching partner.
              const auto following = at;
              code = 0xFFFD;
              if (text.size() - at >= 6 && text[at] == '\\' && text[at + 1] == 'u') {
                at += 2;
                const auto low = code_unit();
                if (low && *low >= 0xDC00 && *low <= 0xDFFF) {
                  code = 0x10000 + ((*first - 0xD800) << 10) + (*low - 0xDC00);
                } else {
                  at = following;
                }
              }
            } else if (code >= 0xDC00 && code <= 0xDFFF) {
              code = 0xFFFD;
            }
            if (code < 0x80) {
              value += char(code);
            } else if (code < 0x800) {
              value += char(0xC0 | (code >> 6));
              value += char(0x80 | (code & 0x3F));
            } else if (code < 0x10000) {
              value += char(0xE0 | (code >> 12));
              value += char(0x80 | ((code >> 6) & 0x3F));
              value += char(0x80 | (code & 0x3F));
            } else {
              value += char(0xF0 | (code >> 18));
              value += char(0x80 | ((code >> 12) & 0x3F));
              value += char(0x80 | ((code >> 6) & 0x3F));
              value += char(0x80 | (code & 0x3F));
            }
            continue;
          }
          default: break;  // \" \\ \/ keep the character itself.
        }
      }
      value += c;
    }
    if (at >= text.size()) return std::nullopt;
    ++at;
    return value;
  };
  skip();
  if (at >= text.size() || text[at] != '{') return std::nullopt;
  ++at;
  skip();
  if (at < text.size() && text[at] == '}') return entries;
  while (true) {
    auto name = string();
    skip();
    if (!name || at >= text.size() || text[at] != ':') return std::nullopt;
    ++at;
    auto value = string();
    if (!value) return std::nullopt;
    entries.emplace_back(std::move(*name), std::move(*value));
    skip();
    if (at < text.size() && text[at] == ',') { ++at; continue; }
    if (at < text.size() && text[at] == '}') return entries;
    return std::nullopt;
  }
}

std::optional<std::uint32_t> hex_id(std::string_view text) noexcept {
  std::uint32_t id{};
  if (text.empty() || text.size() > 8) return std::nullopt;
  const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), id, 16);
  if (error != std::errc{} || end != text.data() + text.size()) return std::nullopt;
  return id;
}

// The manifest of layer `key`: inline, or the sidecar JSON file it names (beside `source`).
std::vector<std::pair<std::string, std::uint32_t>> read_manifest(const ExrPart& part, const std::string& key,
                                                                  const std::filesystem::path* source) {
  std::string text;
  for (const auto& [name, value] : part.cryptomatte)
    if (name == key + "/manifest") text = value;
  if (text.empty() && source)
    for (const auto& [name, value] : part.cryptomatte)
      if (name == key + "/manif_file" && !value.empty()) {
        std::ifstream file(source->parent_path() / std::filesystem::path(value), std::ios::binary);
        if (file) text.assign(std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>());
      }
  std::vector<std::pair<std::string, std::uint32_t>> manifest;
  if (const auto entries = parse_manifest(text))
    for (const auto& [name, value] : *entries)
      if (const auto id = hex_id(value)) manifest.emplace_back(name, *id);
  std::ranges::sort(manifest);
  manifest.erase(std::unique(manifest.begin(), manifest.end(),
                             [](const auto& a, const auto& b) { return a.first == b.first; }),
                 manifest.end());
  return manifest;
}

}  // namespace

DecodedImage decode_exr_cryptomatte(ExrReader& reader, const ExrPass& pass, const Limits& limits,
                                    std::stop_token stop, const std::filesystem::path* source) {
  const auto& part = reader.parts()[pass.part];
  std::string key;
  for (const auto& [name, value] : part.cryptomatte)
    if (name.ends_with("/name") && value == pass.prefix) key = name.substr(0, name.size() - 5);
  if (key.empty()) throw std::runtime_error("Cryptomatte layer '" + pass.name + "' has no description");
  for (const auto& [name, value] : part.cryptomatte) {
    if (name == key + "/hash" && value != "MurmurHash3_32")
      throw std::runtime_error("Cryptomatte layer '" + pass.name + "' uses an unsupported hash: " + value);
    if (name == key + "/conversion" && value != "uint32_to_float32")
      throw std::runtime_error("Cryptomatte layer '" + pass.name + "' uses an unsupported id conversion: " + value);
  }
  const int width = part.data.max.x - part.data.min.x + 1, height = part.data.max.y - part.data.min.y + 1;
  const auto count = pixel_count(std::uint32_t(width), std::uint32_t(height), limits);
  // Rank channel indices: (id, coverage) per rank, in rank order.
  std::vector<std::pair<int, int>> rank_channels;
  for (int set = 0; set < 100; ++set) {
    const auto prefix = pass.prefix + (set < 10 ? "0" : "") + std::to_string(set) + ".";
    std::array<int, 4> components{-1, -1, -1, -1};
    bool any = false;
    for (std::size_t c = 0; c < part.channels.size(); ++c) {
      const auto& name = part.channels[c].name;
      if (name.size() <= prefix.size() || !name.starts_with(prefix)) continue;
      const auto component = exr_channel_component(std::string_view(name).substr(prefix.size()));
      const auto slot = std::string_view("rgba").find(component);
      if (component && slot != std::string_view::npos) { components[slot] = int(c); any = true; }
    }
    if (!any) break;
    if (components[0] >= 0 && components[1] >= 0) rank_channels.emplace_back(components[0], components[1]);
    if (components[2] >= 0 && components[3] >= 0) rank_channels.emplace_back(components[2], components[3]);
  }
  if (rank_channels.empty()) throw std::runtime_error("Cryptomatte layer '" + pass.name + "' has no ranks");
  const auto ranks = rank_channels.size();
  if (std::uint64_t(count) * ranks * sizeof(std::uint32_t) > limits.working_bytes)
    throw std::runtime_error("Cryptomatte layer exceeds the configured working-memory limit");

  auto data = std::make_shared<core::CryptomatteData>();
  data->layer = pass.name;
  data->width = std::uint32_t(width);
  data->height = std::uint32_t(height);
  data->manifest = read_manifest(part, key, source);
  // Known ids index from the manifest; others found while decoding are appended under a lock
  // and sorted in afterwards.
  for (const auto& entry : data->manifest) data->ids.push_back(entry.second);
  std::sort(data->ids.begin() + 1, data->ids.end());
  data->ids.erase(std::unique(data->ids.begin() + 1, data->ids.end()), data->ids.end());
  if (data->ids.size() > core::CryptomatteData::kMaximumIds) {
    data->ids.resize(core::CryptomatteData::kMaximumIds);
  }
  const auto known = data->ids.size();
  std::mutex extra_mutex;
  std::unordered_map<std::uint32_t, std::uint16_t> extra;
  std::vector<std::uint32_t> extra_ids;
  data->ranks.assign(ranks, std::vector<std::uint32_t>(count));
  std::vector<std::atomic<bool>> used(ranks);

  std::vector<int> needed(part.channels.size(), -1);
  int planes = 0;
  for (const auto& [id, coverage] : rank_channels) {
    if (needed[std::size_t(id)] < 0) needed[std::size_t(id)] = planes++;
    if (needed[std::size_t(coverage)] < 0) needed[std::size_t(coverage)] = planes++;
  }
  const auto index_of = [&](std::uint32_t id, std::uint32_t& last_id, std::uint16_t& last_index) -> std::uint16_t {
    if (id == last_id) return last_index;
    std::uint16_t index{};
    const auto found = std::lower_bound(data->ids.begin() + 1, data->ids.begin() + std::ptrdiff_t(known), id);
    if (found != data->ids.begin() + std::ptrdiff_t(known) && *found == id) {
      index = std::uint16_t(found - data->ids.begin());
    } else {
      std::lock_guard lock(extra_mutex);
      if (const auto entry = extra.find(id); entry != extra.end()) index = entry->second;
      else if (known + extra_ids.size() < core::CryptomatteData::kMaximumIds) {
        index = std::uint16_t(known + extra_ids.size());
        extra.emplace(id, index);
        extra_ids.push_back(id);
      }
    }
    last_id = id;
    last_index = index;
    return index;
  };
  decode_exr_bands(reader, pass.part, needed, planes, limits.working_bytes, stop,
      [&](const float* decoded, std::size_t plane_size, int first, int rows) {
        std::uint32_t last_id = 0;
        std::uint16_t last_index = 0;
        for (std::size_t r = 0; r < ranks; ++r) {
          const float* ids = decoded + std::size_t(needed[std::size_t(rank_channels[r].first)]) * plane_size;
          const float* coverages = decoded + std::size_t(needed[std::size_t(rank_channels[r].second)]) * plane_size;
          auto& rank = data->ranks[r];
          bool any = false;
          for (int row = 0; row < rows; ++row)
            for (int x = 0; x < width; ++x) {
              const auto at = std::size_t(row) * std::size_t(width) + std::size_t(x);
              const float coverage = coverages[at];
              std::uint32_t entry = 0;
              if (coverage > 0 && std::isfinite(coverage)) {
                const auto index = index_of(std::bit_cast<std::uint32_t>(ids[at]), last_id, last_index);
                const auto level = std::uint32_t(std::lround(std::min(coverage, 1.0F) * 65535.0F));
                if (index && level) { entry = std::uint32_t(index) | level << 16; any = true; }
              }
              rank[(std::size_t(first) + std::size_t(row)) * std::size_t(width) + std::size_t(x)] = entry;
            }
          if (any) used[r] = true;
        }
      });
  cancelled(stop);
  // Ids missing from the manifest: sort them in and renumber every entry.
  if (!extra_ids.empty()) {
    std::vector<std::uint32_t> all(data->ids.begin() + 1, data->ids.end());
    all.insert(all.end(), extra_ids.begin(), extra_ids.end());
    std::ranges::sort(all);
    std::vector<std::uint16_t> renumber(known + extra_ids.size());
    const auto position = [&](std::uint32_t id) { return std::uint16_t(std::ranges::lower_bound(all, id) - all.begin() + 1); };
    for (std::size_t n = 1; n < known; ++n) renumber[n] = position(data->ids[n]);
    for (std::size_t n = 0; n < extra_ids.size(); ++n) renumber[known + n] = position(extra_ids[n]);
    data->ids.resize(1);
    data->ids.insert(data->ids.end(), all.begin(), all.end());
    for (auto& rank : data->ranks)
      for (auto& entry : rank)
        if (entry) entry = (entry & 0xFFFF0000U) | renumber[entry & 0xFFFFU];
  }
  // Ranks with no coverage anywhere add nothing to a matte.
  std::vector<std::vector<std::uint32_t>> kept;
  for (std::size_t r = 0; r < ranks; ++r)
    if (used[r]) kept.push_back(std::move(data->ranks[r]));
  data->ranks = std::move(kept);

  DecodedImage image;
  auto& m = image.metadata;
  m.source_width = m.width = std::uint32_t(width);
  m.source_height = m.height = std::uint32_t(height);
  m.orientation = 1;
  m.channels = int(rank_channels.size() * 2);
  m.format = "openexr";
  m.data_x = part.data.min.x; m.data_y = part.data.min.y;
  m.full_x = part.display.min.x; m.full_y = part.display.min.y;
  m.full_width = part.display.max.x - part.display.min.x + 1;
  m.full_height = part.display.max.y - part.display.min.y + 1;
  // IDs carry no color: the layer displays its own ID colors in linear light.
  m.interpretation = Interpretation::assigned_linear_srgb;
  image.cryptomatte = std::move(data);
  return image;
}

}  // namespace vecto::image_io::detail
