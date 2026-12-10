#include "recording_portal_input.hpp"
#include <algorithm>

namespace vecto::application {
void PortalRecordingInput::begin(const std::filesystem::path& video, const core::Uuid& take,
                                  Clock::time_point origin) {
  std::lock_guard lock(mutex_);
  origin_ = origin;
  output_.open(input_path(video), std::ios::binary);
  auto shape_path = video;
  shapes_.open(shape_path.replace_extension(".cursor"), std::ios::binary);
  std::array<char, input_header_size> header{};
  std::copy_n("VECTOIN2", 8, header.data());
  std::copy(take.text().begin(), take.text().end(), header.data() + 8);
  output_.write(header.data(), header.size());
  std::copy_n("VECTOCU1", 8, header.data());
  shapes_.write(header.data(), header.size());
  if (!output_ || !shapes_) throw std::runtime_error("Cannot create portal input metadata");
  pending_.clear();
  active_ = true;
  shape_pending_ = true;
}

void PortalRecordingInput::enqueue(Event event) {
  // Caller holds mutex_. Stop explicitly instead of losing button transitions.
  if (!active_) return;
  if (pending_.size() == 65536 || event.shape.size() > 16 * 1024 * 1024 - queued_bytes_) {
    overflow_ = true;
    return;
  }
  queued_bytes_ += event.shape.size();
  pending_.push_back(std::move(event));
}

void PortalRecordingInput::pointer(Clock::time_point time, int x, int y, CaptureArea crop,
                                   bool visible, std::vector<std::uint8_t> shape) {
  core::RecordingInput input;
  // Invalid cursor positions use INT_MIN in SPA metadata; do not subtract a
  // positive crop origin from that sentinel (signed overflow).
  input.x = visible ? x - crop.x : -1;
  input.y = visible ? y - crop.y : -1;
  input.width = static_cast<unsigned>(crop.width);
  input.height = static_cast<unsigned>(crop.height);
  input.mapping_revision = 1;
  input.kind = core::RecordingInputKind::pointer;
  input.status = visible && input.x >= 0 && input.y >= 0 &&
      input.x < crop.width && input.y < crop.height ? core::RecordingInputStatus::captured :
      core::RecordingInputStatus::outside;
  std::lock_guard lock(mutex_);
  if (!shape.empty()) {
    shape_ = shape;
    shape_pending_ = false;
  } else if (shape_pending_ && visible && !shape_.empty()) {
    shape = shape_;
    shape_pending_ = false;
  }
  enqueue({time, input, std::move(shape)});
}

void PortalRecordingInput::mapping(CaptureArea crop) {
  std::lock_guard lock(mutex_);
  crop_ = crop;
}

void PortalRecordingInput::button(unsigned button, bool pressed, std::uint32_t native) {
  core::RecordingInput input;
  input.kind = pressed ? core::RecordingInputKind::press : core::RecordingInputKind::release;
  input.button = button;
  input.native_milliseconds = native;
  std::lock_guard lock(mutex_);
  input.width = static_cast<unsigned>(crop_.width);
  input.height = static_cast<unsigned>(crop_.height);
  input.mapping_revision = 1;
  enqueue({Clock::now(), input, {}});
}

void PortalRecordingInput::drain(bool finish) {
  std::deque<Event> ready;
  {
    std::lock_guard lock(mutex_);
    if (overflow_) throw std::runtime_error("Portal input exceeded its bounded queue; take is incomplete");
    if (finish) active_ = false;
    std::stable_sort(pending_.begin(), pending_.end(), [](const auto& a, const auto& b) { return a.time < b.time; });
    const auto before = finish ? Clock::time_point::max() : Clock::now() - std::chrono::milliseconds(250);
    while (!pending_.empty() && pending_.front().time <= before) {
      queued_bytes_ -= pending_.front().shape.size();
      ready.push_back(std::move(pending_.front()));
      pending_.pop_front();
    }
  }
  for (auto& event : ready) {
    if (event.time < origin_) continue;
    auto& input = event.input;
    const auto time = static_cast<std::uint64_t>(
        std::chrono::duration_cast<std::chrono::microseconds>(event.time - origin_).count());
    if (time < last_time_) throw std::runtime_error("Late portal input timestamp; take is incomplete");
    last_time_ = time;
    if (input.kind == core::RecordingInputKind::pointer) {
      pointer_ = input;
    } else {
      const auto kind = input.kind;
      const auto button = input.button;
      const auto native = input.native_milliseconds;
      if (pointer_.width) input = pointer_;
      input.kind = kind;
      input.button = button;
      input.native_milliseconds = native;
      // Until an actual cursor sample exists there is no valid click position.
      if (!input.width) continue;
      const auto mask = button < 32 ? 1u << button : 0u;
      if (kind == core::RecordingInputKind::press) buttons_ |= mask;
      else buttons_ &= ~mask;
    }
    input.microseconds = time;
    input.id = ++count_;
    input.buttons = buttons_;
    write_input(output_, input);
    if (!event.shape.empty()) {
      std::array<char, 16> header{};
      put_input_word(header.data(), input.id, 8);
      put_input_word(header.data() + 8, event.shape.size(), 8);
      shapes_.write(header.data(), header.size());
      shapes_.write(reinterpret_cast<const char*>(event.shape.data()), event.shape.size());
    }
  }
  if (!output_ || !shapes_) throw std::runtime_error("Cannot write portal input metadata");
}

std::uint64_t PortalRecordingInput::finish() {
  drain(true);
  output_.flush();
  shapes_.flush();
  if (!output_ || !shapes_) throw std::runtime_error("Cannot finalize portal input metadata");
  output_.close();
  shapes_.close();
  return count_;
}
}
