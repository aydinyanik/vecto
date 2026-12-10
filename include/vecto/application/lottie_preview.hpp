#pragma once
#include "vecto/application/lottie_export.hpp"
#include <memory>

namespace vecto::application {
// Interface chrome colors (#RRGGBB) of the viewer page, resolved by the UI from the
// active interface theme. Never applied to the exported artwork.
struct LottieViewerTheme final {
  std::string name{"dark"};
  bool light{};
  std::string window{"#20211F"}, panel{"#232420"}, control{"#242522"}, border{"#4A4C47"};
  std::string text{"#EBEBE8"}, muted{"#AFB1AD"}, accent{"#FFB34D"}, status{"#FFB34D"};
};
// Worker-only, on the preview host's thread: the analyzed capture's native Final frame
// at a source frame, as an sRGB PNG of the candidate's composition. The callable owns
// its production renderer, which is created and destroyed on that same thread.
using LottieReferenceRenderer=std::function<std::vector<std::uint8_t>(std::int64_t source_frame,std::stop_token)>;
// Built from the capture the whole-artboard candidate was analyzed from; nothing renders
// until it is called. Scoped (object) candidates have no reference.
[[nodiscard]] LottieReferenceRenderer lottie_reference_renderer(std::shared_ptr<const OutputSnapshot> capture,
    const LottieCandidate&, LottieRasterizer, core::AppearanceProbeRenderer = {});
// A loopback-only, read-only session host. Serves bundled resources and at most
// two immutable candidates; never maps URLs onto the filesystem.
class LottiePreviewHost final {
 public:
  LottiePreviewHost(std::string html,std::string viewer,std::string player,std::string license);
  ~LottiePreviewHost();
  LottiePreviewHost(const LottiePreviewHost&)=delete;
  LottiePreviewHost& operator=(const LottiePreviewHost&)=delete;
  [[nodiscard]] std::string url() const;
  // `reference` serves on-demand Final comparison frames of this candidate (bounded).
  void publish(std::shared_ptr<const LottieCandidate>,std::string focus_source = {},LottieReferenceRenderer reference = {});
  void stale(bool);
  // The viewer polls the manifest, so a theme change reaches an open page live.
  void theme(LottieViewerTheme);
 private:
  struct State;
  std::unique_ptr<State> state_;
};
} // namespace vecto::application
