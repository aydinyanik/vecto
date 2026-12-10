#pragma once
#include "solid_frame_input.hpp"
#include "primary_composition.hpp"

#include <deque>
#include <unordered_map>

namespace vecto::solid {
struct LayerRenderStatus final {
  RenderSceneKey scene;
  bool suspended{}, retired{}, pending{};
  unsigned samples{};
  std::string error, message;
};
// Metadata only, protected by Scheduler's handoff lock. One newest request per
// regional film, and one newest layer submission per session/layer key.
class SchedulerQueue final {
 public:
  std::optional<SolidFrameInput> pending;
  bool submit(SolidFrameInput, bool render = true);
  bool update_region(const LayerRenderKey&, PrimaryRegionInput);
  void advance();
  void resume(const SolidFrameInput&);
  void suspend(const LayerRenderKey&, bool);
  void retire(const LayerRenderKey&, std::uint64_t retirement);
  [[nodiscard]] bool accepts(const SolidFrameInput&) const;
  [[nodiscard]] std::optional<LayerRenderStatus> status(const LayerRenderKey&) const;
  void completed(const SolidFrameInput&, unsigned samples, std::string error = {});
  std::vector<RenderFilmKey> take_retired_films();
 private:
  struct Entry final {
    SolidFrameInput latest;
    LayerRenderStatus status;
    std::unordered_map<core::Layer3DRegionKey, SolidFrameInput, core::Layer3DRegionKeyHash> regions;
  };
  std::unordered_map<LayerRenderKey, Entry, LayerRenderKeyHash> layers_;
  // A queued request; `edit`: a new submission, not yet traced.
  struct Waiting final {
    SolidFrameInput request;
    bool edit{};
  };
  std::deque<Waiting> waiting_;
  bool pending_edit_{};
  std::uint64_t unkeyed_generation_{};  // newest generation of a request without layer identity
  std::vector<RenderFilmKey> retired_films_;
  // An `edit` goes before every film's refinement, after edits already queued.
  void enqueue(SolidFrameInput, bool edit = false);
  void remove(const LayerRenderKey&);
};
}  // namespace vecto::solid
