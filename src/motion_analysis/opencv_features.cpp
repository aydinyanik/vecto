#include "opencv_features.hpp"
#include <opencv2/imgproc.hpp>
#include <algorithm>
#include <cmath>

namespace vecto::motion_analysis {
namespace {
constexpr int kBlock = 7;
} // namespace

double corner_strength(const cv::Mat& gray) {
  if (gray.empty()) return 0;
  cv::Mat eigen;
  cv::cornerMinEigenVal(gray, eigen, kBlock, 3);
  double strongest{};
  cv::minMaxLoc(eigen, nullptr, &strongest);
  return strongest;
}

std::vector<core::Point> detect_corner_features(const cv::Mat& gray, const core::AnalysisMask* mask,
                                                const core::AnalysisFeatureRequest& request, double strongest) {
  std::vector<core::Point> found;
  if (gray.empty() || !request.count || !request.columns || !request.rows || !(strongest > 0)) return found;
  const double floor = .01 * strongest;
  const int width = gray.cols, height = gray.rows;
  const int margin = int(std::ceil(std::max(request.margin, double(kBlock))));
  const int cells = int(request.columns * request.rows);
  // Even share per bucket of everything the frame should hold, minus what a bucket already has.
  const auto quota = int(std::ceil(double(request.count + request.existing.size()) / cells));
  std::vector<int> held(std::size_t(cells), 0);
  const auto cell_of = [&](double x, double y) {
    const int cx = std::clamp(int(x * request.columns / width), 0, int(request.columns) - 1);
    const int cy = std::clamp(int(y * request.rows / height), 0, int(request.rows) - 1);
    return cy * int(request.columns) + cx;
  };
  for (const auto& p : request.existing) ++held[std::size_t(cell_of(p.x, p.y))];
  const double spacing = std::max(1., request.spacing);
  const int pad = kBlock / 2 + 2;
  struct Candidate final { float strength; int x, y; };
  std::vector<Candidate> candidates;
  for (int cell = 0; cell < cells && found.size() < request.count; ++cell) {
    const int want = std::min(quota - held[std::size_t(cell)], int(request.count - found.size()));
    if (want <= 0) continue;
    const int cx = cell % int(request.columns), cy = cell / int(request.columns);
    const int x0 = std::max(margin, cx * width / int(request.columns)), x1 = std::min(width - margin, (cx + 1) * width / int(request.columns));
    const int y0 = std::max(margin, cy * height / int(request.rows)), y1 = std::min(height - margin, (cy + 1) * height / int(request.rows));
    if (x1 - x0 < 2 * kBlock || y1 - y0 < 2 * kBlock) continue;
    // Corner strength of this bucket only (padded so its border pixels see their whole block).
    const cv::Rect roi(x0, y0, x1 - x0, y1 - y0);
    const cv::Rect padded = cv::Rect(x0 - pad, y0 - pad, roi.width + 2 * pad, roi.height + 2 * pad) & cv::Rect(0, 0, width, height);
    cv::Mat eigen;
    cv::cornerMinEigenVal(gray(padded), eigen, kBlock, 3);
    const cv::Mat inner = eigen(cv::Rect(roi.x - padded.x, roi.y - padded.y, roi.width, roi.height));
    cv::Mat peaks;
    cv::dilate(inner, peaks, cv::Mat());
    candidates.clear();
    for (int y = 0; y < roi.height; ++y) {
      const auto* e = inner.ptr<float>(y);
      const auto* d = peaks.ptr<float>(y);
      for (int x = 0; x < roi.width; ++x)
        if (e[x] >= floor && e[x] >= d[x] && !(mask && mask->any() && mask->masked(roi.x + x, roi.y + y)))
          candidates.push_back({e[x], roi.x + x, roi.y + y});
    }
    // A textureless bucket gets no feature; otherwise the strongest local maxima, spaced from the
    // existing features and from each other.
    std::ranges::sort(candidates, std::greater{}, &Candidate::strength);
    int taken{};
    for (const auto& c : candidates) {
      if (taken >= want) break;
      const core::Point p{c.x + .5, c.y + .5}; // pixel centres at +0.5 (the tracker's convention)
      const auto near = [&](const core::Point& q) { return std::hypot(q.x - p.x, q.y - p.y) < spacing; };
      if (std::ranges::any_of(request.existing, near) || std::ranges::any_of(found, near)) continue;
      found.push_back(p); ++taken;
    }
  }
  return found;
}
} // namespace vecto::motion_analysis
