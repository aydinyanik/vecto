#include "lens_calibration_session.hpp"
#include <algorithm>

namespace vecto::ui::windows {
namespace {
std::string work_key(const std::string& clip, const core::CalibrationTarget& target) {
  return clip + '\n' + std::to_string(int(target.kind)) + ':' + std::to_string(target.columns) + 'x' + std::to_string(target.rows);
}
} // namespace

std::size_t CalibrationWork::bytes() const noexcept {
  std::size_t total = sizeof *this + uses.capacity() + result_inputs.roles.capacity();
  if (scan) total += scan->bytes();
  if (result)
    total += sizeof *result + result->residuals.capacity() * sizeof(core::CalibrationResidual) +
             result->frames.capacity() * sizeof(core::CalibrationFrameFit) + result->message.capacity();
  return total;
}

LensCalibrationSession& LensCalibrationSession::instance() {
  static LensCalibrationSession session;
  return session;
}
CalibrationWork* LensCalibrationSession::find(const std::string& clip, const core::CalibrationTarget& target) {
  const auto key = work_key(clip, target);
  const auto it = std::ranges::find(work_, key, &Entry::key);
  if (it == work_.end()) return nullptr;
  work_.splice(work_.begin(), work_, it);
  return &work_.front().work;
}
void LensCalibrationSession::put(const std::string& clip, const core::CalibrationTarget& target, CalibrationWork work) {
  const auto key = work_key(clip, target);
  std::erase_if(work_, [&](const Entry& entry) { return entry.key == key; });
  work_.push_front({key, std::move(work)});
  while (work_.size() > 1 && (work_.size() > kWork || bytes() > kWorkBytes)) work_.pop_back();
}
void LensCalibrationSession::erase(const std::string& clip, const core::CalibrationTarget& target) {
  const auto key = work_key(clip, target);
  std::erase_if(work_, [&](const Entry& entry) { return entry.key == key; });
}
std::size_t LensCalibrationSession::bytes() const noexcept {
  std::size_t total = 0;
  for (const auto& entry : work_) total += entry.work.bytes();
  return total;
}
const CalibrationSettings* LensCalibrationSession::settings(const core::Uuid& tracker) const {
  const auto it = std::ranges::find(settings_, tracker, &std::pair<core::Uuid, CalibrationSettings>::first);
  return it == settings_.end() ? nullptr : &it->second;
}
void LensCalibrationSession::put_settings(const core::Uuid& tracker, CalibrationSettings value) {
  std::erase_if(settings_, [&](const auto& entry) { return entry.first == tracker; });
  settings_.emplace_front(tracker, std::move(value));
  while (settings_.size() > kSettings) settings_.pop_back();
}
void LensCalibrationSession::clear() { work_.clear(); settings_.clear(); }
} // namespace vecto::ui::windows
