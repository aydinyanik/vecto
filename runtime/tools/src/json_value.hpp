#pragma once

// Minimal JSON document model for the vchar tools (RFC 8259). Numbers keep their
// source text so that readers can convert them exactly to the field's type.

#include <cstddef>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace vecto_runtime::tools::json {

enum class Type { null, boolean, number, string, array, object };

struct Value {
  // Defined in json_value.cpp, where Value is complete: Clang with libstdc++ cannot
  // generate them here, because `members` holds pairs of the type being defined.
  Value();
  ~Value();
  Value(const Value&);
  Value(Value&&) noexcept;
  Value& operator=(const Value&);
  Value& operator=(Value&&) noexcept;

  Type type = Type::null;
  bool boolean = false;
  std::string text;  // number text or decoded string
  std::vector<Value> items;
  std::vector<std::pair<std::string, Value>> members;
  std::size_t line = 0;
  std::size_t column = 0;
};

// Parses one JSON value covering the whole text. On failure `error` names the line
// and column.
bool parse(std::string_view text, Value& out, std::string& error);

}  // namespace vecto_runtime::tools::json
