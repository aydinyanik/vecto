#include "vecto/application/output_channels.hpp"

#include "vecto/core/document.hpp"
#include "vecto/core/graph_image_outputs.hpp"
#include "vecto/core/material_object.hpp"

#include <algorithm>
#include <stdexcept>

namespace vecto::application {

std::vector<OutputChannel> artboard_output_channels(const core::Document& document, const core::Uuid& artboard) {
  std::vector<OutputChannel> channels;
  const auto material = core::artboard_material(document, artboard);
  if (!material) return channels;
  for (const auto& output : core::object_image_outputs(document, *material))
    channels.push_back({output.name, output.interpretation == core::ImageOutputInterpretation::data, output.rgb});
  return channels;
}

std::vector<OutputChannel> output_channels(const core::Document& document, const core::Uuid& artboard,
                                           const core::RenderRequestSettings& request) {
  auto channels = artboard_output_channels(document, artboard);
  if (channels.empty() || request.channels.empty()) return channels;
  std::erase_if(channels, [&](const OutputChannel& channel) {
    return std::ranges::find(request.channels, channel.name) == request.channels.end();
  });
  if (channels.empty())
    throw std::runtime_error("None of the chosen channels belongs to this artboard's Material; choose Channels again");
  return channels;
}

std::optional<std::vector<std::string>> parse_output_channel_list(std::string_view text) {
  std::vector<std::string> names;
  if (text.empty() || text == "all") return names;
  std::size_t start = 0;
  while (start <= text.size()) {
    const auto end = std::min(text.find(',', start), text.size());
    auto name = text.substr(start, end - start);
    while (!name.empty() && name.front() == ' ') name.remove_prefix(1);
    while (!name.empty() && name.back() == ' ') name.remove_suffix(1);
    if (name.empty() || name.size() > 256 || names.size() == 64) return std::nullopt;
    if (std::ranges::find(names, name) == names.end()) names.emplace_back(name);
    start = end + 1;
  }
  return names;
}

void set_output_channel(OutputSnapshot& snapshot, const OutputChannel& channel) {
  const auto material = core::artboard_material(snapshot.document, snapshot.artboard);
  if (!material) throw std::runtime_error("Channel renders need a Material on the artboard");
  snapshot.channel = channel.name;
  snapshot.channel_data = channel.data;
  snapshot.graph_channel_views = {{*material, core::GraphChannelView{channel.name, {}, true}}};
  // Cached playback frames show the Main output.
  snapshot.playback_frames.reset();
}

}  // namespace vecto::application
