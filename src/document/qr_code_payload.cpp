#include "vecto/core/qr_code.hpp"

#include <algorithm>
#include <charconv>
#include <chrono>

namespace vecto::core {
namespace {
std::string percent_encode(std::string_view text) {
  constexpr char hex[] = "0123456789ABCDEF";
  std::string result;
  for (const unsigned char c : text) {
    if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
        c == '-' || c == '_' || c == '.' || c == '~') result += static_cast<char>(c);
    else { result += '%'; result += hex[c >> 4]; result += hex[c & 15]; }
  }
  return result;
}
bool single_line(std::string_view text) {
  return std::ranges::none_of(text, [](unsigned char c) { return c < 32 || c == 127; });
}
std::string escaped(std::string_view text, bool wifi = false) {
  std::string result;
  for (std::size_t i = 0; i < text.size(); ++i) {
    const auto c = text[i];
    if (c == '\r' || c == '\n') {
      if (c == '\r' && i + 1 < text.size() && text[i + 1] == '\n') ++i;
      result += "\\n";
    } else {
      if (c == '\\' || c == ';' || c == ',' || (wifi && (c == ':' || c == '"'))) result += '\\';
      result += c;
    }
  }
  return result;
}
// RFC 6350 / RFC 5545 folding, without splitting UTF-8 code units.
void line(std::string& output, const std::string& text) {
  std::size_t start = 0, width = 75;
  while (text.size() - start > width) {
    auto end = start + width;
    while ((static_cast<unsigned char>(text[end]) & 0xc0) == 0x80) --end;
    output.append(text, start, end - start); output += "\r\n ";
    start = end; width = 74;
  }
  output.append(text, start); output += "\r\n";
}
std::string phone_number(std::string_view text) {
  std::string result;
  for (const char c : text) {
    if (c >= '0' && c <= '9') result += c;
    else if (c == '+' && result.empty()) result += c;
    else if (c != ' ' && c != '-' && c != '(' && c != ')' && c != '.') return {};
  }
  const auto digits = result.size() - (result.starts_with('+') ? 1 : 0);
  return digits >= 3 && digits <= 15 ? result : std::string{};
}
bool utc_date(std::string_view value) {
  if (value.size() != 16 || value[8] != 'T' || value[15] != 'Z') return false;
  for (std::size_t i = 0; i < value.size(); ++i)
    if (i != 8 && i != 15 && (value[i] < '0' || value[i] > '9')) return false;
  const auto number = [&](std::size_t from, std::size_t count) {
    int result{}; std::from_chars(value.data() + from, value.data() + from + count, result); return result;
  };
  const std::chrono::year_month_day date{std::chrono::year{number(0, 4)},
      std::chrono::month{static_cast<unsigned>(number(4, 2))},
      std::chrono::day{static_cast<unsigned>(number(6, 2))}};
  return number(0, 4) > 0 && date.ok() && number(9, 2) < 24 && number(11, 2) < 60 && number(13, 2) < 60;
}
std::string coordinate(double value) {
  char buffer[64];
  const auto result = std::to_chars(buffer, buffer + sizeof(buffer), value, std::chars_format::fixed, 6);
  return {buffer, result.ptr};
}
} // namespace

QrPayload qr_code_payload(const QrCodeIntent& q) {
  if (!valid_qr_code_intent(q)) return {{}, "Invalid QR Code property."};
  const auto error = [](std::string message) { return QrPayload{{}, std::move(message)}; };
  const auto website = [](const std::string& value) {
    return value.find("://") == std::string::npos ? "https://" + value : value;
  };
  switch (q.type) {
    case QrPayloadKind::website: {
      const auto url = website(q.url);
      if (q.url.empty() || !single_line(q.url) || q.url.find(' ') != std::string::npos ||
          !(url.starts_with("https://") || url.starts_with("http://")) || url.ends_with("://"))
        return error("Enter an HTTP or HTTPS website address.");
      return {url, {}};
    }
    case QrPayloadKind::text:
      return q.text.empty() ? error("Enter text or a custom QR payload.") : QrPayload{q.text, {}};
    case QrPayloadKind::email: {
      const auto at = q.email.find('@');
      if (at == std::string::npos || at == 0 || at + 1 == q.email.size() ||
          !single_line(q.email) || q.email.find(' ') != std::string::npos)
        return error("Enter an email address.");
      std::string result = "mailto:" + percent_encode(q.email.substr(0, at)) + '@' +
          percent_encode(q.email.substr(at + 1));
      if (!q.subject.empty()) result += "?subject=" + percent_encode(q.subject);
      if (!q.text.empty()) result += std::string(q.subject.empty() ? "?body=" : "&body=") + percent_encode(q.text);
      return {result, {}};
    }
    case QrPayloadKind::phone:
    case QrPayloadKind::sms:
    case QrPayloadKind::whatsapp: {
      auto phone = phone_number(q.phone);
      if (phone.empty()) return error("Enter a phone number; use a country code for international calls.");
      if (q.type == QrPayloadKind::phone) return {"tel:" + phone, {}};
      if (q.type == QrPayloadKind::sms) return {"SMSTO:" + phone + ':' + q.text, {}};
      if (phone.starts_with('+')) phone.erase(0, 1);
      if (phone.size() < 6 || phone.front() == '0')
        return error("WhatsApp needs a country code and number, without a leading 0.");
      return {"https://wa.me/" + phone + (q.text.empty() ? "" : "?text=" + percent_encode(q.text)), {}};
    }
    case QrPayloadKind::wifi:
      if (q.ssid.empty() || !single_line(q.ssid) || !single_line(q.password))
        return error("Enter a network name and single-line Wi-Fi credentials.");
      if (q.security != QrWifiSecurity::open && q.password.empty()) return error("Enter the network password.");
      return {"WIFI:T:" + std::string(q.security == QrWifiSecurity::wpa ? "WPA" :
          q.security == QrWifiSecurity::wep ? "WEP" : "nopass") + ";S:" + escaped(q.ssid, true) +
          (q.security == QrWifiSecurity::open ? "" : ";P:" + escaped(q.password, true)) +
          ";H:" + (q.hidden ? "true" : "false") + ";;", {}};
    case QrPayloadKind::contact: {
      if (q.name.empty()) return error("Enter the contact's full name.");
      std::string result;
      for (const auto& entry : {"BEGIN:VCARD", "VERSION:3.0"}) line(result, entry);
      line(result, "N:;" + escaped(q.name) + ";;;"); line(result, "FN:" + escaped(q.name));
      if (!q.organization.empty()) line(result, "ORG:" + escaped(q.organization));
      if (!q.phone.empty()) line(result, "TEL:" + escaped(q.phone));
      if (!q.email.empty()) line(result, "EMAIL:" + escaped(q.email));
      if (!q.url.empty()) line(result, "URL:" + escaped(website(q.url)));
      if (!q.address.empty()) line(result, "ADR:;;" + escaped(q.address) + ";;;;");
      line(result, "END:VCARD"); return {result, {}};
    }
    case QrPayloadKind::location:
      return {"geo:" + coordinate(q.latitude) + ',' + coordinate(q.longitude), {}};
    case QrPayloadKind::event: {
      if (q.summary.empty()) return error("Enter an event title.");
      if (!utc_date(q.start) || !utc_date(q.end) || q.end <= q.start)
        return error("Use UTC times YYYYMMDDTHHMMSSZ; End must be after Start.");
      std::string result;
      for (const auto& entry : {"BEGIN:VCALENDAR", "VERSION:2.0", "PRODID:-//Vecto//QR Code//EN", "BEGIN:VEVENT"})
        line(result, entry);
      // Stable deterministic UID derived from content, never a generated document identity.
      std::uint64_t hash = 14695981039346656037ull;
      for (const auto& field : {q.summary, q.start, q.end, q.location}) {
        for (const unsigned char c : field) { hash ^= c; hash *= 1099511628211ull; }
        hash ^= 0; hash *= 1099511628211ull;
      }
      line(result, "UID:" + std::to_string(hash) + "@vecto");
      line(result, "DTSTAMP:" + q.start); line(result, "DTSTART:" + q.start); line(result, "DTEND:" + q.end);
      line(result, "SUMMARY:" + escaped(q.summary));
      if (!q.location.empty()) line(result, "LOCATION:" + escaped(q.location));
      if (!q.text.empty()) line(result, "DESCRIPTION:" + escaped(q.text));
      line(result, "END:VEVENT"); line(result, "END:VCALENDAR"); return {result, {}};
    }
  }
  return error("Unsupported QR content type.");
}
} // namespace vecto::core
