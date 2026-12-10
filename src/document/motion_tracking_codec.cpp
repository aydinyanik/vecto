#include "motion_tracking_codec.hpp"
#include "vecto/core/motion_tracking.hpp"
#include "vecto/core/playback_cache.hpp"
#define ZSTD_STATIC_LINKING_ONLY
#include <zstd.h>
#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstring>
#include <limits>
#include <stdexcept>

namespace vecto::core {
namespace {
constexpr std::string_view alphabet = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
std::string base64(std::string_view bytes) {
  std::string out((bytes.size() + 2) / 3 * 4, '=');
  std::size_t o{};
  for (std::size_t i = 0; i < bytes.size(); i += 3) {
    const auto n = (std::uint32_t(std::uint8_t(bytes[i])) << 16) |
        (i + 1 < bytes.size() ? std::uint32_t(std::uint8_t(bytes[i + 1])) << 8 : 0u) |
        (i + 2 < bytes.size() ? std::uint32_t(std::uint8_t(bytes[i + 2])) : 0u);
    out[o] = alphabet[(n >> 18) & 63]; out[o + 1] = alphabet[(n >> 12) & 63];
    if (i + 1 < bytes.size()) out[o + 2] = alphabet[(n >> 6) & 63];
    if (i + 2 < bytes.size()) out[o + 3] = alphabet[n & 63];
    o += 4;
  }
  return out;
}
constexpr auto decoding_table = [] {
  std::array<std::uint8_t, 256> table{};
  table.fill(255);
  for (std::size_t i = 0; i < alphabet.size(); ++i) table[static_cast<unsigned char>(alphabet[i])] = static_cast<std::uint8_t>(i);
  return table;
}();
std::string unbase64(std::string_view text) {
  if (text.size() % 4 || text.size() > kTrackingResourceBudget * 2) throw std::runtime_error("Invalid tracking payload size");
  std::string out(text.size() / 4 * 3, '\0');
  std::size_t o{};
  for (std::size_t i = 0; i < text.size(); i += 4) {
    std::uint32_t n{}; unsigned padding{};
    for (unsigned j = 0; j < 4; ++j) {
      const auto c = static_cast<unsigned char>(text[i + j]);
      if (c == '=') { ++padding; n <<= 6; continue; }
      const auto at = decoding_table[c];
      if (at == 255 || padding) throw std::runtime_error("Invalid tracking base64");
      n = (n << 6) | at;
    }
    if (padding > 2 || (padding && i + 4 != text.size()) ||
        (padding == 1 && (n & 255)) || (padding == 2 && (n & 65535)))
      throw std::runtime_error("Invalid tracking base64 padding");
    out[o++] = char((n >> 16) & 255);
    if (padding < 2) out[o++] = char((n >> 8) & 255);
    if (!padding) out[o++] = char(n & 255);
  }
  out.resize(o);
  return out;
}
struct Writer {
  std::string bytes;
  template<class T> void raw(T n) { char b[sizeof(T)]; std::memcpy(b, &n, sizeof(T)); if constexpr (std::endian::native == std::endian::big) std::reverse(b, b + sizeof(T)); bytes.append(b, sizeof(T)); }
  void integer(std::uint64_t n) { raw(n); }
  void small(std::uint32_t n) { raw(n); }
};
struct Reader {
  std::string_view bytes; std::size_t at{};
  template<class T> T raw() {
    if (bytes.size() - at < sizeof(T)) throw std::runtime_error("Truncated tracking record");
    char b[sizeof(T)]; std::memcpy(b, bytes.data() + at, sizeof(T)); at += sizeof(T);
    if constexpr (std::endian::native == std::endian::big) std::reverse(b, b + sizeof(T));
    T n; std::memcpy(&n, b, sizeof(T)); return n;
  }
  std::uint64_t integer() { return raw<std::uint64_t>(); }
  std::uint32_t small() { return raw<std::uint32_t>(); }
  std::size_t count(std::size_t limit) {
    const auto n = integer();
    if (n > limit) throw std::runtime_error("Tracking allocation limit exceeded");
    return static_cast<std::size_t>(n);
  }
  void end() const { if (at != bytes.size()) throw std::runtime_error("Trailing tracking data"); }
};
std::shared_ptr<void> account(std::size_t bytes, bool scratch = true, bool required_source = false) {
  auto allocation = PlaybackCache::instance().reserve(bytes, scratch, false, required_source);
  if (!allocation) throw std::runtime_error("Tracking memory budget exhausted; previous result retained");
  return allocation;
}
std::string compress(std::string&& raw) {
  if (raw.size() > kTrackingResourceBudget) throw std::runtime_error("Tracking resource is too large");
  auto raw_memory = account(raw.size());
  const auto bound = ZSTD_compressBound(raw.size());
  auto compressed_memory = account(bound);
  std::string compressed(bound, '\0');
  auto compressor_memory = account(ZSTD_estimateCCtxSize(3));
  // One context per thread (an analysis lane encodes every track of its run with it).
  thread_local const std::unique_ptr<ZSTD_CCtx, decltype(&ZSTD_freeCCtx)> context(ZSTD_createCCtx(), &ZSTD_freeCCtx);
  if (!context) throw std::bad_alloc();
  ZSTD_CCtx_reset(context.get(), ZSTD_reset_session_and_parameters);
  ZSTD_CCtx_setParameter(context.get(), ZSTD_c_compressionLevel, 3);
  ZSTD_CCtx_setParameter(context.get(), ZSTD_c_checksumFlag, 1);
  const auto size = ZSTD_compress2(context.get(), compressed.data(), compressed.size(), raw.data(), raw.size());
  if (ZSTD_isError(size)) throw std::runtime_error(ZSTD_getErrorName(size));
  compressed.resize(size); compressed.shrink_to_fit();
  return compressed;
}
// Returns the raw bytes; `compressed` receives the binary payload the text carried.
std::string decompress(std::string_view text, std::string& compressed) {
  auto encoded_workspace = account(text.size() / 4 * 3, true, true);
  compressed = unbase64(text);
  const auto size = ZSTD_getFrameContentSize(compressed.data(), compressed.size());
  if (size == ZSTD_CONTENTSIZE_ERROR || size == ZSTD_CONTENTSIZE_UNKNOWN || size > kTrackingResourceBudget)
    throw std::runtime_error("Invalid compressed tracking resource size");
  auto decoded_workspace = account(static_cast<std::size_t>(size), true, true);
  std::string bytes(static_cast<std::size_t>(size), '\0');
  thread_local const std::unique_ptr<ZSTD_DCtx, decltype(&ZSTD_freeDCtx)> context(ZSTD_createDCtx(), &ZSTD_freeDCtx);
  if (!context) throw std::bad_alloc();
  const auto actual = ZSTD_decompressDCtx(context.get(), bytes.data(), bytes.size(), compressed.data(), compressed.size());
  if (ZSTD_isError(actual) || actual != size) throw std::runtime_error("Invalid compressed tracking resource");
  return bytes;
}
// Lossless plane coding for zstd: each value XORed with its predecessor (smooth tracks
// share sign, exponent and high mantissa bits), then its bytes split into planes.
template<class Bits> void write_plane(Writer& w, const std::vector<Bits>& values) {
  const auto offset = w.bytes.size();
  w.bytes.resize(offset + values.size() * sizeof(Bits));
  Bits previous{};
  for (std::size_t i = 0; i < values.size(); ++i) {
    const auto delta = values[i] ^ previous; previous = values[i];
    for (std::size_t b = 0; b < sizeof(Bits); ++b) w.bytes[offset + b * values.size() + i] = char((delta >> (8 * b)) & 0xFF);
  }
}
template<class Bits> std::vector<Bits> read_plane(Reader& r, std::size_t count) {
  if ((r.bytes.size() - r.at) / sizeof(Bits) < count) throw std::runtime_error("Truncated tracking samples");
  std::vector<Bits> values(count);
  Bits previous{};
  for (std::size_t i = 0; i < count; ++i) {
    Bits delta{};
    for (std::size_t b = 0; b < sizeof(Bits); ++b) delta |= Bits(std::uint8_t(r.bytes[r.at + b * count + i])) << (8 * b);
    values[i] = previous = previous ^ delta;
  }
  r.at += count * sizeof(Bits);
  return values;
}
// Sample payload v3 (point tracks): runs, then XOR-delta byte planes of x, y, signed quality,
// signed error. v4 (surface tracks): the same, then eight float planes of the corner offsets
// (TL x, TL y .. BL y) of every sample.
constexpr std::uint64_t kSamplesVersion = 3, kSurfaceSamplesVersion = 4, kFramesVersion = 1;
constexpr std::size_t kPackedSampleBytes = 24, kPackedCornerBytes = 32;
} // namespace
std::string tracking_payload_text(std::string_view compressed) { return base64(compressed); }
std::string encode_tracking_blob(std::string raw) { return base64(compress(std::move(raw))); }
std::string decode_tracking_blob(std::string_view text) { std::string compressed; return decompress(text, compressed); }
std::string encode_tracking_samples(const TrackSamples& samples) {
  Writer w;
  std::vector<std::uint64_t> x, y; std::vector<std::uint32_t> quality, error;
  for (const auto& run : samples.runs) for (const auto& s : run.samples) {
    x.push_back(std::bit_cast<std::uint64_t>(s.x)); y.push_back(std::bit_cast<std::uint64_t>(s.y));
    quality.push_back(std::bit_cast<std::uint32_t>(s.signed_quality)); error.push_back(std::bit_cast<std::uint32_t>(s.signed_error));
  }
  w.bytes.reserve(32 + samples.runs.size() * 16 + x.size() * kPackedSampleBytes);
  const bool surface = !samples.runs.empty() && !samples.runs.front().corners.empty();
  for (const auto& run : samples.runs)
    if (run.corners.size() != (surface ? run.samples.size() : 0))
      throw std::runtime_error("Surface sample corners are incomplete");
  w.integer(surface ? kSurfaceSamplesVersion : kSamplesVersion); w.integer(samples.runs.size());
  for (const auto& run : samples.runs) { w.small(run.segment); w.small(std::bit_cast<std::uint32_t>(run.first)); w.integer(run.samples.size()); }
  write_plane(w, x); write_plane(w, y); write_plane(w, quality); write_plane(w, error);
  if (surface) {
    std::vector<std::uint32_t> plane; plane.reserve(x.size());
    for (std::size_t c = 0; c < 8; ++c) {
      plane.clear();
      for (const auto& run : samples.runs) for (const auto& offsets : run.corners) plane.push_back(std::bit_cast<std::uint32_t>(offsets[c]));
      write_plane(w, plane);
    }
  }
  return compress(std::move(w.bytes));
}
std::shared_ptr<const TrackSamples> finish_tracking_samples(TrackSamples samples) {
  if (samples.summary.samples > kTrackingObservationLimit) throw std::runtime_error("Too many tracking observations");
  auto samples_memory = samples.accounting ? std::move(samples.accounting) : account(tracking_samples_bytes(samples), false);
  samples.encoded = encode_tracking_samples(samples);
  samples_memory.reset();
  samples.accounting = account(tracking_samples_bytes(samples), false);
  return std::make_shared<const TrackSamples>(std::move(samples));
}
std::shared_ptr<const TrackSamples> decode_tracking_samples(std::string_view text, const TrackingFrameTable& table) {
  TrackSamples result;
  const auto bytes = decompress(text, result.encoded);
  Reader r{bytes};
  const auto version = r.integer();
  if (version != kSamplesVersion && version != kSurfaceSamplesVersion) throw std::runtime_error("Unknown tracking samples version");
  const bool surface = version == kSurfaceSamplesVersion;
  const auto runs = r.count(kTrackingObservationLimit);
  if (runs > (bytes.size() - r.at) / 16) throw std::runtime_error("Truncated tracking runs");
  std::vector<TrackRun> parsed(runs);
  std::size_t total{};
  std::int64_t previous_end = std::numeric_limits<std::int64_t>::min();
  for (auto& run : parsed) {
    run.segment = r.small(); run.first = std::bit_cast<std::int32_t>(r.small());
    const auto count = r.count(kTrackingObservationLimit);
    const auto* segment = table.segment(run.segment);
    if (!count || !segment || run.first < segment->first || std::int64_t(run.first) + std::int64_t(count) > segment->end())
      throw std::runtime_error("Tracking run outside its frame segment");
    const auto offset = static_cast<std::size_t>(run.first - segment->first);
    run.begin_pts = segment->frames[offset].pts; run.end_pts = segment->frames[offset + count - 1].end_pts;
    if (run.begin_pts < previous_end) throw std::runtime_error("Tracking runs overlap or are unordered");
    previous_end = run.end_pts;
    total += count;
    if (total > kTrackingObservationLimit) throw std::runtime_error("Too many tracking observations");
    run.samples.resize(count);
  }
  if (total > (bytes.size() - r.at) / (kPackedSampleBytes + (surface ? kPackedCornerBytes : 0))) throw std::runtime_error("Truncated tracking samples");
  // The packed authored payload must survive opening/saving even under pressure.
  // Expanded samples are optional and admitted through the same shared ledger.
  auto packed_memory = account(sizeof(TrackSamples) + result.encoded.capacity(), false, true);
  const auto x = read_plane<std::uint64_t>(r, total), y = read_plane<std::uint64_t>(r, total);
  const auto quality = read_plane<std::uint32_t>(r, total), error = read_plane<std::uint32_t>(r, total);
  std::array<std::vector<std::uint32_t>, 8> corners;
  if (surface) for (auto& plane : corners) plane = read_plane<std::uint32_t>(r, total);
  r.end();
  std::size_t i{};
  for (auto& run : parsed) {
    if (surface) run.corners.resize(run.samples.size());
    for (std::size_t k = 0; k < run.samples.size(); ++k) {
      auto& s = run.samples[k];
      s = {std::bit_cast<double>(x[i]), std::bit_cast<double>(y[i]), std::bit_cast<float>(quality[i]), std::bit_cast<float>(error[i])};
      if (!std::isfinite(s.x) || !std::isfinite(s.y) || !std::isfinite(s.signed_quality) || s.quality() > 1 || !std::isfinite(s.signed_error))
        throw std::runtime_error("Invalid tracking sample values");
      if (surface) for (std::size_t c = 0; c < 8; ++c) {
        const auto value = std::bit_cast<float>(corners[c][i]);
        if (!std::isfinite(value)) throw std::runtime_error("Invalid surface sample corners");
        run.corners[k][c] = value;
      }
      ++i;
    }
  }
  result.summary = tracking_summary(table, parsed);
  std::size_t expanded = parsed.capacity() * sizeof(TrackRun);
  for (const auto& run : parsed) expanded += run.samples.capacity() * sizeof(TrackSample) + run.corners.capacity() * sizeof(TrackCornerOffsets);
  auto samples_memory = PlaybackCache::instance().reserve(expanded, false);
  if (samples_memory) result.runs = std::move(parsed);
  else result.diagnostic = "Tracking result not loaded: memory budget exhausted; reopen when memory is available";
  struct Accounting { std::shared_ptr<void> packed, samples; };
  result.accounting = std::make_shared<Accounting>(Accounting{std::move(packed_memory), std::move(samples_memory)});
  return std::make_shared<const TrackSamples>(std::move(result));
}
std::string encode_tracking_frames(const TrackingFrameTable& table) {
  Writer w;
  w.integer(kFramesVersion); w.small(std::bit_cast<std::uint32_t>(table.stream));
  w.small(std::bit_cast<std::uint32_t>(table.time_base_num)); w.small(std::bit_cast<std::uint32_t>(table.time_base_den));
  w.integer(std::bit_cast<std::uint64_t>(table.origin_pts)); w.small(table.next_segment); w.integer(table.segments.size());
  for (const auto& segment : table.segments) {
    w.small(segment->id); w.small(std::bit_cast<std::uint32_t>(segment->first)); w.integer(segment->frames.size());
    for (const auto& span : segment->frames) { w.integer(std::bit_cast<std::uint64_t>(span.pts)); w.integer(std::bit_cast<std::uint64_t>(span.end_pts)); }
  }
  return compress(std::move(w.bytes));
}
std::shared_ptr<const TrackingFrameTable> finish_tracking_frames(TrackingFrameTable table) {
  if (table.size() > kTrackingObservationLimit) throw std::runtime_error("Too many tracked source frames");
  table.encoded = encode_tracking_frames(table);
  table.accounting = account(tracking_frames_bytes(table), false);
  return std::make_shared<const TrackingFrameTable>(std::move(table));
}
std::shared_ptr<const TrackingFrameTable> decode_tracking_frames(std::string_view text) {
  std::string compressed;
  const auto bytes = decompress(text, compressed);
  Reader r{bytes};
  if (r.integer() != kFramesVersion) throw std::runtime_error("Unknown tracking frame table version");
  TrackingFrameTable table;
  table.stream = std::bit_cast<std::int32_t>(r.small()); table.time_base_num = std::bit_cast<std::int32_t>(r.small());
  table.time_base_den = std::bit_cast<std::int32_t>(r.small()); table.origin_pts = std::bit_cast<std::int64_t>(r.integer());
  table.next_segment = r.small();
  if (table.stream < 0 || table.time_base_num <= 0 || table.time_base_den <= 0) throw std::runtime_error("Invalid tracking frame table identity");
  const auto segments = r.count(kTrackingObservationLimit);
  std::size_t total{};
  std::int64_t previous_end = std::numeric_limits<std::int64_t>::min();
  std::vector<std::uint32_t> ids;
  for (std::size_t i = 0; i < segments; ++i) {
    auto segment = std::make_shared<TrackingSegment>();
    segment->id = r.small(); segment->first = std::bit_cast<std::int32_t>(r.small());
    const auto count = r.count(kTrackingObservationLimit);
    total += count;
    if (!count || total > kTrackingObservationLimit || count > (bytes.size() - r.at) / 16 || segment->id == 0 ||
        segment->id >= table.next_segment || std::int64_t(segment->first) + std::int64_t(count) > std::numeric_limits<std::int32_t>::max())
      throw std::runtime_error("Invalid tracking frame segment");
    segment->frames.resize(count);
    for (auto& span : segment->frames) {
      span.pts = std::bit_cast<std::int64_t>(r.integer()); span.end_pts = std::bit_cast<std::int64_t>(r.integer());
      if (span.end_pts <= span.pts || span.pts < previous_end) throw std::runtime_error("Invalid tracking frame order");
      previous_end = span.end_pts;
    }
    ids.push_back(segment->id);
    table.segments.push_back(std::move(segment));
  }
  r.end();
  std::ranges::sort(ids);
  if (std::ranges::adjacent_find(ids) != ids.end()) throw std::runtime_error("Duplicate tracking frame segment");
  table.encoded = std::move(compressed);
  table.accounting = account(tracking_frames_bytes(table), false, true);
  return std::make_shared<const TrackingFrameTable>(std::move(table));
}
} // namespace vecto::core
