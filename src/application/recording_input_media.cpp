#include "recording_input_io.hpp"
extern "C" {
#include <libavutil/mem.h>
#include <libavutil/sha.h>
}
#include "../document/serialization_json_value.hpp"
#include "vecto/core/document_algorithms.hpp"
#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <cstring>
#include <fstream>
#include <map>
#include <mutex>
#include <limits>
#include <sstream>

namespace vecto::application {
namespace {
using core::is_finite;
#include "../document/serialization_json.hpp"

class InputSource final : public core::RecordingInputSource {
 public:
  InputSource(const std::filesystem::path& path, const std::string& take)
      : input_(path, std::ios::binary), size_(std::filesystem::file_size(path)) {
    if (size_ < input_header_size || (size_-input_header_size) % input_record_size)
      throw std::runtime_error("Truncated recording input metadata");
    std::array<char, input_header_size> header{}; input_.read(header.data(), header.size());
    if (!input_ || std::string_view(header.data(), 8) != "VECTOIN2" ||
        std::string_view(header.data()+8, 36) != take) throw std::runtime_error("Recording input identity mismatch");
    count_ = (size_-input_header_size)/input_record_size;
    std::uint64_t last{};
    for (std::uint64_t i = 0; i < count_; ++i) {
      const auto record = read_input(input_);
      if (record.id != i+1 || record.microseconds < last || std::uint32_t(record.kind) > 3 ||
          std::uint32_t(record.status) > 3 || !record.width || !record.height ||
          record.width > 4096 || record.height > 2160 || !record.mapping_revision)
        throw std::runtime_error("Invalid recording input stream");
      last = record.microseconds;
    }
  }
  core::RecordingInputFrame sample(double seconds, double duration) const override {
    std::lock_guard lock(mutex_);
    core::RecordingInputFrame result;
    if (!std::isfinite(seconds) || seconds < 0 || !std::isfinite(duration) || duration < 0 || duration > 5) return result;
    if (seconds == cached_time_ && duration == cached_duration_) return cached_;
    try {
      const auto time = std::uint64_t(seconds*1000000.);
      const auto end = upper_bound(time);
      if (end) {
        const auto latest = at(end-1);
        if (latest.status == core::RecordingInputStatus::captured) result.pointer = latest;
      }
      const auto begin = seconds <= duration ? 0 : upper_bound(std::uint64_t((seconds-duration)*1000000.));
      // Fixed record addressing is the time index: binary search then stream the
      // requested window. Neither retained memory nor seeking grows with a take.
      if (end-begin > 65536) throw std::runtime_error("Recording input preview window exceeds its event budget");
      for (auto i = begin; i < end; ++i) {
        auto event = at(i);
        if (event.kind == core::RecordingInputKind::press && event.status == core::RecordingInputStatus::captured)
          result.presses.push_back(event);
      }
    } catch (const std::exception& error) { result = {}; result.error = error.what(); }
    cached_time_ = seconds; cached_duration_ = duration; cached_ = result; return result;
  }
  core::RecordingInputWindow window(double first, double last) const override {
    std::lock_guard lock(mutex_);
    core::RecordingInputWindow result;
    try {
      if (!std::isfinite(first) || !std::isfinite(last) || first < 0 || last < first || last-first > 4)
        throw std::runtime_error("Invalid recording input neighborhood");
      auto begin=upper_bound(std::uint64_t(first*1000000.));
      if (begin) --begin;
      const auto end=std::min(count_,upper_bound(std::uint64_t(last*1000000.))+1);
      if (end-begin>65536) throw std::runtime_error("Recording input neighborhood exceeds its event budget");
      result.samples.reserve(end-begin);
      if (begin<end) {
        input_.clear(); input_.seekg(input_header_size+begin*input_record_size);
        for (auto i=begin;i<end;++i) result.samples.push_back(read_input(input_));
      }
    } catch (const std::exception& e) { result={}; result.error=e.what(); }
    return result;
  }
 private:
  core::RecordingInput at(std::uint64_t index) const {
    input_.clear(); input_.seekg(input_header_size + index*input_record_size); return read_input(input_);
  }
  std::uint64_t upper_bound(std::uint64_t time) const {
    std::uint64_t lo{}, hi = count_;
    while (lo < hi) { const auto mid = lo+(hi-lo)/2; if (at(mid).microseconds <= time) lo = mid+1; else hi = mid; }
    return lo;
  }
  mutable std::mutex mutex_; mutable std::ifstream input_; std::uint64_t size_{}, count_{};
  mutable double cached_time_{-1}, cached_duration_{}; mutable core::RecordingInputFrame cached_;
};
} // namespace

void load_recording_input(core::ImageIntent& image, const std::filesystem::path& video, std::stop_token stop) {
  const auto manifest_path = video.parent_path()/"take.json";
  if (!std::filesystem::exists(manifest_path)) return; // A standalone video has no input stream.
  if (std::filesystem::file_size(manifest_path) > 16384) throw std::runtime_error("Invalid take manifest size");
  std::ifstream file(manifest_path); std::ostringstream text; text << file.rdbuf();
  Json manifest; std::string error;
  if (!file || !JsonParser(text.str()).parse(manifest, error)) throw std::runtime_error("Invalid take manifest: " + error);
  const auto string = [&](std::string_view key) -> std::string {
    const auto* value = manifest.member(key);
    if (!value || value->kind != Json::Kind::string) throw std::runtime_error("Missing take field: " + std::string(key));
    return value->string;
  };
  const auto* version = manifest.member("version");
  if (string("format") != "vecto-recording" || !version || version->number != 2 ||
      string("video") != video.filename().string())
    throw std::runtime_error("Unsupported recording take");
  auto& intent = *image.video;
  intent.take_id = string("take_id"); intent.input_digest = string("input_sha256");
  if (!core::is_uuid_v7(intent.take_id) || string("video_sha256") != image.digest)
    throw std::runtime_error("Recording video identity/integrity mismatch — relink a complete take");
  const auto* cursor = manifest.member("cursor_baked");
  if (!cursor || cursor->kind != Json::Kind::boolean) throw std::runtime_error("Missing cursor capability");
  intent.cursor_baked = cursor->boolean;
  if (string("input").empty()) {
    const auto* pointer = manifest.member("pointer_samples");
    const auto* buttons = manifest.member("button_events");
    if (!pointer || pointer->kind != Json::Kind::boolean || pointer->boolean ||
        !buttons || buttons->kind != Json::Kind::boolean || buttons->boolean || !intent.input_digest.empty())
      throw std::runtime_error("Invalid video-only recording capabilities");
    // VideoIntent's take identity denotes an editable raw-input recording.
    // Keep video-only provenance in the verified manifest, and import ordinary video.
    intent.take_id.clear();
    return;
  }
  if (string("input") != "video.input") throw std::runtime_error("Unsupported recording input path");
  if (recording_digest(input_path(video), stop) != intent.input_digest)
    throw std::runtime_error("Recording input integrity mismatch — relink a complete take");
  if (const auto* shapes = manifest.member("cursor_shapes"); shapes && shapes->kind == Json::Kind::string &&
      !string("cursor_shapes").empty()) {
    if (string("cursor_shapes") != "video.cursor" ||
        recording_digest(video.parent_path() / "video.cursor", stop) != string("cursor_shapes_sha256"))
      throw std::runtime_error("Recording cursor shape integrity mismatch — relink a complete take");
  }
  image.recording_source = std::make_shared<InputSource>(input_path(video), intent.take_id);
}
std::string recording_digest(const std::filesystem::path& path, std::stop_token stop) {
  std::unique_ptr<AVSHA, void(*)(AVSHA*)> hash(av_sha_alloc(), [](auto* p) { av_free(p); });
  if (!hash) throw std::bad_alloc();
  av_sha_init(hash.get(), 256);
  std::ifstream input(path, std::ios::binary);
  if (!input) throw std::runtime_error("Missing video — use Relink to repair");
  std::array<std::uint8_t, 65536> buffer{};
  while (input) {
    if (stop.stop_requested()) throw std::runtime_error("Cancelled");
    input.read(reinterpret_cast<char*>(buffer.data()), buffer.size());
    av_sha_update(hash.get(), buffer.data(), input.gcount());
  }
  if (!input.eof()) throw std::runtime_error("Cannot read video source");
  std::array<std::uint8_t, 32> digest{}; av_sha_final(hash.get(), digest.data());
  std::string result;
  for (const auto byte : digest) { result += "0123456789abcdef"[byte >> 4]; result += "0123456789abcdef"[byte & 15]; }
  return result;
}
} // namespace vecto::application
