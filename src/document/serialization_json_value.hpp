#pragma once
#include <map>
#include <string>
#include <string_view>
#include <vector>
namespace vecto::core {
struct Json final {
  enum class Kind { null, boolean, number, string, array, object } kind{Kind::null};
  bool boolean{};
  double number{};
  std::string string;
  std::vector<Json> array;
  std::map<std::string, Json, std::less<>> object;

  [[nodiscard]] const Json* member(std::string_view key) const noexcept {
    const auto found = object.find(key);
    return found == object.end() ? nullptr : &found->second;
  }
};
}
