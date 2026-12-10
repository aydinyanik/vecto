#include "brush_handwriting.hpp"

namespace vecto::ui::windows {

core::CanonicalPath brush_handwriting_path() {
  core::CanonicalPath path;
  path.elements = {
      {core::PathVerb::move, {{{20,24}}}},
      {core::PathVerb::cubic, {{{22,10},{30,9},{37,30}}}},
      {core::PathVerb::cubic, {{{44,49},{48,71},{58,85}}}},
      {core::PathVerb::cubic, {{{65,76},{77,42},{91,17}}}},
      {core::PathVerb::cubic, {{{102,2},{105,8},{97,32}}}},
      {core::PathVerb::cubic, {{{88,55},{97,78},{114,75}}}},
      {core::PathVerb::cubic, {{{127,74},{153,53},{149,40}}}},
      {core::PathVerb::cubic, {{{144,24},{122,48},{123,65}}}},
      {core::PathVerb::cubic, {{{124,85},{156,89},{176,64}}}},
      {core::PathVerb::cubic, {{{188,49},{209,35},{220,47}}}},
      {core::PathVerb::cubic, {{{214,31},{190,38},{186,57}}}},
      {core::PathVerb::cubic, {{{175,89},{214,94},{235,67}}}},
      {core::PathVerb::cubic, {{{248,51},{262,17},{274,11}}}},
      {core::PathVerb::cubic, {{{287,3},{273,36},{260,55}}}},
      {core::PathVerb::cubic, {{{253,70},{251,82},{265,84}}}},
      {core::PathVerb::cubic, {{{251,82},{253,70},{260,55}}}},
      {core::PathVerb::cubic, {{{248,54},{239,54},{237,54}}}},
      {core::PathVerb::cubic, {{{260,54},{282,52},{302,47}}}},
      {core::PathVerb::cubic, {{{324,35},{350,46},{349,68}}}},
      {core::PathVerb::cubic, {{{347,94},{303,91},{303,69}}}},
      {core::PathVerb::cubic, {{{299,49},{320,36},{333,44}}}},
      {core::PathVerb::cubic, {{{347,52},{337,82},{361,75}}}},
      {core::PathVerb::cubic, {{{375,71},{382,61},{395,54}}}}};
  path.bounds = {0,0,400,100};
  return path;
}

}  // namespace vecto::ui::windows
