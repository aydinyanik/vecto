// GAME-035: the "slot_order" pose member of a conformance reference (conformance_draw_order.hpp).

#include "conformance_draw_order.hpp"

#include <charconv>
#include <system_error>

namespace vecto_runtime::tools::draw_order_reference {

bool read_slot_order(const json::Value* value, ReferencePose& pose, std::string& error) {
  if (value == nullptr) {
    return true;
  }
  if (value->type != json::Type::array) {
    error = "line " + std::to_string(value->line) + ": \"slot_order\" is an array of slot rows";
    return false;
  }
  for (const auto& item : value->items) {
    std::uint32_t row = 0;
    const char* begin = item.text.data();
    const char* end = begin + item.text.size();
    if (item.type != json::Type::number || std::from_chars(begin, end, row).ptr != end) {
      error = "line " + std::to_string(item.line) + ": a \"slot_order\" entry is a slot row";
      return false;
    }
    pose.slot_order.push_back(row);
  }
  return true;
}

std::string slot_order_text(const ReferencePose& pose) {
  if (pose.slot_order.empty()) {
    return {};
  }
  std::string out = ", \"slot_order\": [";
  for (std::size_t index = 0; index < pose.slot_order.size(); ++index) {
    out += index > 0 ? ", " : "";
    out += std::to_string(pose.slot_order[index]);
  }
  return out + "]";
}

void compare_slot_order(const Instance& instance, std::span<const std::uint32_t> slots, const ReferencePose& expected,
                        const std::string& pose, ConformResult& result) {
  if (expected.slot_order.empty()) {
    return;
  }
  const auto actual = instance.slot_order();
  bool same = actual.size() == expected.slot_order.size();
  for (std::size_t place = 0; same && place < actual.size(); ++place) {
    const std::uint32_t row = expected.slot_order[place];
    same = row < slots.size() && slots[row] == actual[place];
  }
  ++result.values;
  if (!same && result.failures++ == 0) {
    result.first_failure = pose + ": the slots are drawn in another order than Vecto draws the parts";
  }
}

}  // namespace vecto_runtime::tools::draw_order_reference
