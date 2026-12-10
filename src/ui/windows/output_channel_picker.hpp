#pragma once
// The Channels picker of a render configuration (docs/features/procedural-materials.md,
// section 11): All, or a chosen list of the artboard's Material channels. One render writes one
// file per chosen channel and frame.

#include "vecto/application/output_channels.hpp"

#include <QtWidgets/QToolButton>

#include <functional>
#include <string>
#include <vector>

class QMenu;

namespace vecto::ui::windows {

class OutputChannelPicker final : public QToolButton {
 public:
  explicit OutputChannelPicker(QWidget* parent = nullptr);
  // Lists `channels` (the Material's, in order) with `chosen` checked; empty `chosen` is All.
  void set_channels(const std::vector<application::OutputChannel>& channels, const std::vector<std::string>& chosen);
  // Called after the user changes the choice: the chosen names, empty for All.
  std::function<void(std::vector<std::string>)> changed;

 private:
  void toggled(int index);
  void update_text();

  QMenu* menu_{};
  std::vector<application::OutputChannel> channels_;
  std::vector<std::string> chosen_;
};

}  // namespace vecto::ui::windows
