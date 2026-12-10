#include "vecto/core/qr_code.hpp"
#include "vecto/core/primitive_paths.hpp"
#include "qrcodegen.hpp"

#include <algorithm>

namespace vecto::core {
QrCodeSymbol encode_qr_code(const QrCodeIntent& intent) {
  const auto payload = qr_code_payload(intent);
  if (!payload.error.empty()) return {0, {}, payload.error};
  try {
    auto segments = qrcodegen::QrSegment::makeSegments(payload.text.c_str());
    if (std::ranges::any_of(payload.text, [](unsigned char c) { return c >= 128; }))
      segments.insert(segments.begin(), qrcodegen::QrSegment::makeEci(26)); // UTF-8
    const auto code = qrcodegen::QrCode::encodeSegments(segments,
        static_cast<qrcodegen::QrCode::Ecc>(intent.correction), 1, 40, -1, false);
    QrCodeSymbol result{code.getSize(), {}, {}};
    result.dark.reserve(result.modules * result.modules);
    for (int y = 0; y < result.modules; ++y)
      for (int x = 0; x < result.modules; ++x) result.dark.push_back(code.getModule(x, y));
    return result;
  } catch (const qrcodegen::data_too_long&) {
    return {0, {}, "Content exceeds QR capacity. Shorten it or choose lower error correction."};
  }
}

CanonicalPath make_qr_code_path(const PrimitiveIntent& primitive) {
  CanonicalPath path;
  const auto& intent = primitive.qr_code;
  if (!valid_qr_code_intent(intent) || intent.size <= 0) return path;
  const auto code = encode_qr_code(intent);
  if (!code.error.empty()) return path;
  const double module = intent.size / (code.modules + 2.0 * intent.quiet_zone);
  const double origin = -intent.size / 2 + intent.quiet_zone * module;
  path.bounds = {-intent.size / 2, -intent.size / 2, intent.size, intent.size};
  // Horizontal runs keep the canonical path compact. Every module remains square;
  // the reserved quiet zone is transparent and uses the surrounding light surface.
  for (int y = 0; y < code.modules; ++y) {
    for (int x = 0; x < code.modules;) {
      if (!code.dark[y * code.modules + x]) { ++x; continue; }
      const auto first = x++;
      while (x < code.modules && code.dark[y * code.modules + x]) ++x;
      const double left = origin + first * module, right = origin + x * module;
      const double top = origin + y * module, bottom = origin + (y + 1) * module;
      path.elements.push_back({PathVerb::move, {{{left, top}}}});
      path.elements.push_back({PathVerb::line, {{{right, top}}}});
      path.elements.push_back({PathVerb::line, {{{right, bottom}}}});
      path.elements.push_back({PathVerb::line, {{{left, bottom}}}});
      path.elements.push_back({PathVerb::close, {}});
    }
  }
  return path;
}
} // namespace vecto::core
