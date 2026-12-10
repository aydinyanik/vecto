#pragma once
#include <functional>
#include <stop_token>
namespace vecto::core {
// One dedicated process lane. Submission/cancellation never joins on the UI thread.
// The service joins only at process shutdown, before its playback/pool dependencies.
void submit_tracking_analysis(std::stop_source, std::function<void()>);
}
