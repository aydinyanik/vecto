#include "vecto/core/qr_code.hpp"
#include "vecto/core/document_algorithms.hpp"

#include <algorithm>
#include <cmath>
#include <type_traits>

namespace vecto::core {
namespace {
template<auto Member>
QrPropertyValue read(const QrCodeIntent& intent) {
  using T = std::remove_cvref_t<decltype(intent.*Member)>;
  if constexpr (std::is_enum_v<T> || std::is_same_v<T, std::uint32_t>)
    return static_cast<double>(intent.*Member);
  else return intent.*Member;
}
template<auto Member>
void write(QrCodeIntent& intent, const QrPropertyValue& value) {
  using T = std::remove_cvref_t<decltype(intent.*Member)>;
  if constexpr (std::is_enum_v<T> || std::is_same_v<T, std::uint32_t>)
    intent.*Member = static_cast<T>(std::get<double>(value));
  else intent.*Member = std::get<T>(value);
}
#define QR(member, label, low, high, step, discrete, choices) \
  QrCodeProperty{"primitive.qr." #member, label, low, high, step, discrete, choices, \
      read<&QrCodeIntent::member>, write<&QrCodeIntent::member>}
const QrCodeProperty properties[]{
  QR(type, "Content Type", 0, 9, 1, true,
      "Website|Text / Custom|Email|Phone|SMS|WhatsApp|Wi-Fi|Contact (vCard)|Location|Calendar Event"),
  QR(size, "Size", 0, 1000000, 1, false, ""),
  QR(correction, "Error Correction", 0, 3, 1, true, "L · 7%|M · 15%|Q · 25%|H · 30%"),
  QR(quiet_zone, "Quiet Zone", 4, 16, 1, true, ""),
  QR(url, "Website", 0, 0, 1, false, ""),
  QR(text, "Text / Message", 0, 0, 1, false, ""),
  QR(email, "Email", 0, 0, 1, false, ""),
  QR(phone, "Phone", 0, 0, 1, false, ""),
  QR(subject, "Subject", 0, 0, 1, false, ""),
  QR(ssid, "Network Name", 0, 0, 1, false, ""),
  QR(security, "Security", 0, 2, 1, true, "WPA / WPA2|WEP|Open"),
  QR(password, "Password", 0, 0, 1, false, ""),
  QR(hidden, "Hidden Network", 0, 0, 1, false, ""),
  QR(name, "Full Name", 0, 0, 1, false, ""),
  QR(organization, "Organization", 0, 0, 1, false, ""),
  QR(address, "Address", 0, 0, 1, false, ""),
  QR(latitude, "Latitude", -90, 90, 0.0001, false, ""),
  QR(longitude, "Longitude", -180, 180, 0.0001, false, ""),
  QR(summary, "Event Title", 0, 0, 1, false, ""),
  QR(location, "Event Location", 0, 0, 1, false, ""),
  QR(start, "Start (UTC)", 0, 0, 1, false, ""),
  QR(end, "End (UTC)", 0, 0, 1, false, ""),
};
#undef QR
} // namespace

std::span<const QrCodeProperty> qr_code_properties() noexcept { return properties; }
const QrCodeProperty* qr_code_property(std::string_view id) noexcept {
  const auto found = std::ranges::find(properties, id, &QrCodeProperty::id);
  return found == std::end(properties) ? nullptr : found;
}
bool valid_qr_code_value(const QrCodeProperty& property, const QrPropertyValue& value) noexcept {
  static const QrCodeIntent defaults{};  // Not one default intent per property per check.
  if (value.index() != property.read(defaults).index()) return false;
  if (const auto* number = std::get_if<double>(&value))
    return std::isfinite(*number) && *number >= property.minimum && *number <= property.maximum &&
        (!property.discrete || std::floor(*number) == *number);
  if (const auto* text = std::get_if<std::string>(&value))
    return text->size() <= 8192 && text->find('\0') == std::string::npos && valid_utf8(*text);
  return true;
}
bool valid_qr_code_intent(const QrCodeIntent& intent) noexcept {
  return std::ranges::all_of(properties, [&](const auto& p) { return valid_qr_code_value(p, p.read(intent)); });
}
bool qr_code_property_visible(std::string_view id, QrPayloadKind type) noexcept {
  using K = QrPayloadKind;
  const auto field = id.substr(std::string_view("primitive.qr.").size());
  if (field == "url") return type == K::website || type == K::contact;
  if (field == "text") return type == K::text || type == K::email || type == K::sms ||
      type == K::whatsapp || type == K::event;
  if (field == "email") return type == K::email || type == K::contact;
  if (field == "phone") return type == K::phone || type == K::sms || type == K::whatsapp || type == K::contact;
  if (field == "subject") return type == K::email;
  if (field == "ssid" || field == "security" || field == "password" || field == "hidden") return type == K::wifi;
  if (field == "name" || field == "organization" || field == "address") return type == K::contact;
  if (field == "latitude" || field == "longitude") return type == K::location;
  if (field == "summary" || field == "location" || field == "start" || field == "end") return type == K::event;
  return true;
}
} // namespace vecto::core
