#pragma once
#include "vecto/core/document_primitives.hpp"

#include <string_view>

namespace vecto::core {

// Scanned paper drawings on a Drawing Layer (docs/features/painting-and-animation.md,
// Stage 12a). Paper Cleanup is applied live by the renderer to the layer's scan
// images (Stream from Disk Images inside its drawings), never to its paint; the scan
// files stay untouched.
struct ScanCleanup final {
  bool enabled{true};
  double paper{0.85};       // white point: brighter paper reads as white (0..1, sRGB-encoded)
  double ink{0.10};         // black point: darker ink reads as black (0..1)
  bool remove_paper{true};  // white becomes transparent; coloured lines keep their hue
  friend bool operator==(const ScanCleanup&, const ScanCleanup&) = default;
};
inline constexpr std::string_view kScanCleanup = "drawing.scan.cleanup";
inline constexpr std::string_view kScanPaper = "drawing.scan.paper";
inline constexpr std::string_view kScanInk = "drawing.scan.ink";
inline constexpr std::string_view kScanRemovePaper = "drawing.scan.remove_paper";
inline constexpr std::string_view kScanPropertyPrefix = "drawing.scan.";

// Register marks Register Scans last used: two points in the reference scan
// Image's local units, and the search radius in its pixels. Kept so registration
// can run again; the per-scan results are ordinary Image transforms.
struct ScanRegistration final {
  Uuid reference;
  Point a, b;
  double radius{80};
  friend bool operator==(const ScanRegistration&, const ScanRegistration&) = default;
};
inline constexpr double kScanSearchRadiusMaximum = 1024;

[[nodiscard]] bool valid_scan_cleanup(const ScanCleanup&) noexcept;
[[nodiscard]] bool valid_scan_registration(const ScanRegistration&) noexcept;

}  // namespace vecto::core
