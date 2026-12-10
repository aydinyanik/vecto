#pragma once
#include <QtCore/QObject>
#include <memory>
namespace vecto::application { class PortalRecordingInput; }
namespace vecto::ui::windows {
// Observes delivered input in this process only; never grabs or injects input.
class RecordingClickFilter final : public QObject {
 public:
  explicit RecordingClickFilter(std::shared_ptr<application::PortalRecordingInput>);
  ~RecordingClickFilter() override;
 protected:
  bool eventFilter(QObject*, QEvent*) override;
 private:
  std::shared_ptr<application::PortalRecordingInput> input_;
  unsigned buttons_{};
};
}
