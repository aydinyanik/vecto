#pragma once
class QString;
namespace vecto_desktop {
// Harness-only Gaussian Splat qualification (gaussian-splats.md 11, GS-001 item 13): a
// deterministic synthetic 6M SH3 capture and, with VECTO_SPLAT_STRESS_CAPTURE, a real one,
// rendered through the production tiled path. Writes splat-stress.json to `output`.
void run_splat_stress(const QString& output);
}  // namespace vecto_desktop
