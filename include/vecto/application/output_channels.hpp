#pragma once
// Rendering a Material's channels (docs/features/procedural-materials.md, section 11): one file
// per chosen channel and frame. Color channels use the configuration's output color profile;
// Data channels are written as their stored numbers, with no color transform.

#include "vecto/application/output.hpp"
#include "vecto/core/render_settings.hpp"

#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace vecto::application {

struct OutputChannel final {
  std::string name;
  bool data{};  // Data or Data RGB: written with no color transform
  bool rgb{};   // Data RGB
  friend bool operator==(const OutputChannel&, const OutputChannel&) = default;
};

// The channels of the Material on `artboard` (its graph's Image Outputs, Main first); empty when
// the artboard holds no Material.
[[nodiscard]] std::vector<OutputChannel> artboard_output_channels(const core::Document& document,
                                                                  const core::Uuid& artboard);

// The channels a render of `artboard` with `request` writes: those `request.channels` names, in
// the Material's order, or all of them when it names none. Empty for an artboard without a
// Material (an ordinary render). Throws when the chosen list names none of the Material's
// channels.
[[nodiscard]] std::vector<OutputChannel> output_channels(const core::Document& document, const core::Uuid& artboard,
                                                         const core::RenderRequestSettings& request);

// A CLI or bridge channel list: "all" (or nothing) chooses every channel, otherwise names
// separated by commas. None for an empty name or more than 64 names.
[[nodiscard]] std::optional<std::vector<std::string>> parse_output_channel_list(std::string_view text);

// Makes `snapshot` render `channel` of its artboard's Material: the Material draws that output,
// and a Data channel's numbers are written with no color transform. Throws when the captured
// artboard holds no Material.
void set_output_channel(OutputSnapshot& snapshot, const OutputChannel& channel);

}  // namespace vecto::application
