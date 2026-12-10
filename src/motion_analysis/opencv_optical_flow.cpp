#include "opencv_optical_flow.hpp"
#include "vecto/core/image_intent.hpp"
#include "vecto/core/motion_analysis.hpp"
#include "vecto/core/optical_flow_estimation.hpp"
#include <opencv2/core.hpp>
#include <opencv2/video/tracking.hpp>
#include <cmath>
#include <stdexcept>
namespace vecto::motion_analysis {
namespace {
// Dense Inverse Search with variational refinement. Fast / Balanced / Best map to
// the ultrafast / fast / medium presets; Smoothness sets the refinement weight.
class Estimator final : public core::OpticalFlowEstimator {
 public:
  void estimate(const core::OpticalFlowLuma& from, const core::OpticalFlowLuma& to,
      const core::OpticalFlowEstimateSettings& settings, std::vector<float>& flow) override {
    if (from.width != to.width || from.height != to.height || from.width < 2 || from.height < 2)
      throw std::invalid_argument("Optical flow frames differ in size");
    const auto preset = settings.quality == core::OpticalFlowQuality::fast ? cv::DISOpticalFlow::PRESET_ULTRAFAST
        : settings.quality == core::OpticalFlowQuality::best ? cv::DISOpticalFlow::PRESET_MEDIUM : cv::DISOpticalFlow::PRESET_FAST;
    if (!dis_ || preset_ != preset) { dis_ = cv::DISOpticalFlow::create(preset); preset_ = preset; }
    // 0 -> 5, 0.5 -> 20 (OpenCV's default), 1 -> 80.
    dis_->setVariationalRefinementAlpha(float(20 * std::pow(4., 2 * settings.smoothness - 1)));
    if (dis_->getVariationalRefinementIterations() < 1) dis_->setVariationalRefinementIterations(1);
    const int width = int(from.width), height = int(from.height);
    const cv::Mat a(height, width, CV_8U, const_cast<std::uint8_t*>(from.bytes.data()));
    const cv::Mat b(height, width, CV_8U, const_cast<std::uint8_t*>(to.bytes.data()));
    const auto count = std::size_t(width) * std::size_t(height) * 2;
    // DIS uses a correctly sized CV_32FC2 input as its initial flow.
    if (flow.size() != count) flow.clear();
    cv::Mat result = flow.empty() ? cv::Mat() : cv::Mat(height, width, CV_32FC2, flow.data()).clone();
    dis_->calc(a, b, result);
    flow.resize(count);
    cv::Mat target(height, width, CV_32FC2, flow.data());
    result.copyTo(target);
  }
 private:
  cv::Ptr<cv::DISOpticalFlow> dis_;
  int preset_{-1};
};
} // namespace
void install_opencv_optical_flow() {
  core::install_optical_flow_estimator([] { return std::make_unique<Estimator>(); });
  core::install_optical_flow_luma_source([](const core::ImagePixels& pixels) {
    const auto luma = core::analysis_luma(pixels);
    return luma ? core::OpticalFlowCarriedLuma{luma->width, luma->height, luma->bytes.data(), luma} : core::OpticalFlowCarriedLuma{};
  });
}
} // namespace vecto::motion_analysis
