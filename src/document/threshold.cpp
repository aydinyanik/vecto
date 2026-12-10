#include "vecto/core/threshold.hpp"
#include <cmath>
namespace vecto::core {
void apply_threshold_patch(ThresholdSettings& value,const ThresholdPatch& patch) {
 if(patch.input) value.input=*patch.input;
 if(patch.mode) value.mode=*patch.mode;
 if(patch.output) value.output=*patch.output;
 if(patch.rgb_output) value.rgb_output=*patch.rgb_output;
 if(patch.order) value.order=*patch.order;
 if(patch.threshold) value.threshold=*patch.threshold;
 if(patch.upper) value.upper=*patch.upper;
 if(patch.softness) value.softness=*patch.softness;
 if(patch.rgb_split) value.rgb_split=*patch.rgb_split;
 if(patch.low_color) value.low_color=*patch.low_color;
 if(patch.high_color) value.high_color=*patch.high_color;
}
bool valid_threshold(const ThresholdSettings& s) {
 const auto unit=[](double v){return std::isfinite(v)&&v>=0&&v<=1;};
 return !threshold_name(s.input).empty()&&!threshold_name(s.mode).empty()&&!threshold_name(s.output).empty()
   &&!threshold_name(s.rgb_output).empty()&&!threshold_name(s.order).empty()
   &&unit(s.threshold)&&unit(s.upper)&&unit(s.softness)&&std::isfinite(s.rgb_split)&&std::abs(s.rgb_split)<=1
   &&valid_color(s.low_color)&&valid_color(s.high_color);
}
} // namespace vecto::core
