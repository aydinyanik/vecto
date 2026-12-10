#include "instance_override_codec.hpp"
#include "vecto/core/animation.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/document_intents.hpp"

#include <iomanip>
#include <sstream>

namespace vecto::core {
namespace {
void text(std::ostream& out, std::string_view value) {
  out << '"';
  for (unsigned char c : value) {
    if (c == '"' || c == '\\') out << '\\' << char(c);
    else if (c < 32) { const char* hex = "0123456789abcdef"; out << "\\u00" << hex[c >> 4] << hex[c & 15]; }
    else out << char(c);
  }
  out << '"';
}
AnimationValueType type_of(const AnimationValue& value) noexcept {
  switch (value.index()) {
    case 0: return AnimationValueType::number;
    case 1: return AnimationValueType::integer;
    case 2: return AnimationValueType::boolean;
    case 3: return AnimationValueType::text;
    default: return AnimationValueType::color;
  }
}
void value(std::ostream& out, const AnimationValue& v) {
  if (const auto* number = std::get_if<double>(&v)) out << *number;
  else if (const auto* integer = std::get_if<std::int64_t>(&v)) out << *integer;
  else if (const auto* flag = std::get_if<bool>(&v)) out << (*flag ? "true" : "false");
  else if (const auto* string = std::get_if<std::string>(&v)) text(out, *string);
  else if (const auto* color = std::get_if<Color>(&v)) text(out, color_serialized(*color));
}
}  // namespace

std::string encode_instance_overrides(const std::vector<InstanceOverride>& overrides) {
  std::ostringstream out;
  out << std::setprecision(17) << '[';
  for (std::size_t i = 0; i < overrides.size(); ++i) {
    const auto& entry = overrides[i];
    if (i) out << ',';
    out << "{\"id\":\"" << entry.id.text() << "\",\"path\":[";
    for (std::size_t n = 0; n < entry.path.size(); ++n) out << (n ? "," : "") << '"' << entry.path[n].text() << '"';
    out << "],\"property\":";
    text(out, entry.property);
    out << ",\"type\":\"" << animation_value_type_name(type_of(entry.value)) << "\",\"value\":";
    value(out, entry.value);
    out << '}';
  }
  out << ']';
  return out.str();
}

}  // namespace vecto::core
