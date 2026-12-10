#pragma once
#include "vecto/core/document_primitives.hpp"
#include "vecto/core/physics_constraint.hpp"
#include <array>
#include <vector>
namespace vecto::core {
inline constexpr auto kRopeStretchiness="rope.stretchiness";
enum class RopeAttachmentSide : std::uint8_t { both, before, after };
struct RopeAttachmentMember final {
  Uuid anchor;
  std::optional<Uuid> segment; // null = both; otherwise the captured incident source segment
  Point target_offset; // additional target-local offset, captured only by Each member
  friend bool operator==(const RopeAttachmentMember&,const RopeAttachmentMember&)=default;
};
struct RopeAttachment final {
  Uuid id, source_tag;
  AttachmentReference target;
  bool each_member{};
  std::vector<RopeAttachmentMember> members;
  friend bool operator==(const RopeAttachment&,const RopeAttachment&)=default;
};
struct RopeIntent final {
  Uuid id, owner;
  std::uint32_t version{1};
  bool enabled{true};
  double diameter{4}, segment_length{10}, chord_error{.25};
  double mass_per_length{.1}, linear_damping{.05}, angular_damping{.1};
  double friction{.3}, restitution{}, smoothing{.25};
  double stretchiness{}; // percentage: firm to soft; independent of sampling length
  std::vector<Uuid> pin_tags; // source-owned PointSelectionTag IDs; each member is a World pin
  std::vector<std::string> pin_outputs; // owner-local generated selections, sampled at simulation start
  bool self_collision{};
  double bend_frequency{}, bend_damping{.7};
  std::vector<RopeAttachment> attachments;
  std::optional<Uuid> settings_link; // numeric settings only; pins/attachments remain local
  friend bool operator==(const RopeIntent&,const RopeIntent&)=default;
};
struct RopeNumber {const char* id;const char* label;double RopeIntent::*member;double low,high,step;};
inline constexpr std::array kRopeNumbers{
  RopeNumber{"rope.diameter","Physical diameter",&RopeIntent::diameter,.01,10000,1},
  RopeNumber{"rope.segment_length","Max segment length",&RopeIntent::segment_length,.1,10000,1},
  RopeNumber{"rope.chord_error","Sampling error",&RopeIntent::chord_error,.001,10,.01},
  RopeNumber{kRopeStretchiness,"Stretchiness",&RopeIntent::stretchiness,0,100,1},
  RopeNumber{"rope.mass_per_length","Mass per length",&RopeIntent::mass_per_length,.001,1000,.01},
  RopeNumber{"rope.linear_damping","Linear drag",&RopeIntent::linear_damping,0,100,.01},
  RopeNumber{"rope.angular_damping","Angular drag",&RopeIntent::angular_damping,0,100,.01},
  RopeNumber{"rope.friction","Friction",&RopeIntent::friction,0,1,.01},
  RopeNumber{"rope.restitution","Restitution",&RopeIntent::restitution,0,1,.01},
  RopeNumber{"rope.smoothing","Smoothing tolerance",&RopeIntent::smoothing,0,10,.01},
  RopeNumber{"rope.bend_frequency","Bend frequency",&RopeIntent::bend_frequency,0,30,.1},
  RopeNumber{"rope.bend_damping","Bend damping",&RopeIntent::bend_damping,0,2,.1}};
[[nodiscard]] bool valid_rope(const RopeIntent&) noexcept;
class Document;
[[nodiscard]] bool compatible_rope_owner(const Document&,const RopeIntent&) noexcept;
}
