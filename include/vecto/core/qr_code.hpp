#pragma once

#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

namespace vecto::core {

enum class QrPayloadKind : std::uint8_t {
  website, text, email, phone, sms, whatsapp, wifi, contact, location, event
};
enum class QrErrorCorrection : std::uint8_t { low, medium, quartile, high };
enum class QrWifiSecurity : std::uint8_t { wpa, wep, open };

// Only source data is authored. Symbols, module counts and paths are disposable.
struct QrCodeIntent final {
  QrPayloadKind type{QrPayloadKind::website};
  QrErrorCorrection correction{QrErrorCorrection::medium};
  double size{240.0};
  std::uint32_t quiet_zone{4};
  std::string url{"https://example.com"}, text, email, phone, subject;
  std::string ssid, password;
  QrWifiSecurity security{QrWifiSecurity::wpa};
  bool hidden{};
  std::string name, organization, address;
  double latitude{}, longitude{};
  std::string summary, location, start, end;
  friend bool operator==(const QrCodeIntent&, const QrCodeIntent&) = default;
};

using QrPropertyValue = std::variant<double, bool, std::string>;
struct QrCodeProperty final {
  std::string_view id, label;
  double minimum{}, maximum{}, step{1};
  bool discrete{};
  std::string_view choices;
  QrPropertyValue (*read)(const QrCodeIntent&);
  void (*write)(QrCodeIntent&, const QrPropertyValue&);
};
[[nodiscard]] std::span<const QrCodeProperty> qr_code_properties() noexcept;
[[nodiscard]] const QrCodeProperty* qr_code_property(std::string_view id) noexcept;
[[nodiscard]] bool valid_qr_code_value(const QrCodeProperty&, const QrPropertyValue&) noexcept;
[[nodiscard]] bool valid_qr_code_intent(const QrCodeIntent&) noexcept;
[[nodiscard]] bool qr_code_property_visible(std::string_view id, QrPayloadKind) noexcept;

struct QrPayload final { std::string text, error; };
[[nodiscard]] QrPayload qr_code_payload(const QrCodeIntent&);
struct QrCodeSymbol final {
  int modules{};
  std::vector<std::uint8_t> dark;
  std::string error;
};
[[nodiscard]] QrCodeSymbol encode_qr_code(const QrCodeIntent&);
struct PrimitiveIntent;
struct CanonicalPath;
[[nodiscard]] CanonicalPath make_qr_code_path(const PrimitiveIntent&);

} // namespace vecto::core
