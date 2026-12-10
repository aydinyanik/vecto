#pragma once
#include <array>
#include <cmath>
#include <cstdint>
#include <string_view>

namespace vecto::core {
enum class SoundRhythmScope : std::uint8_t { events, phrase, phrase_pattern, sections, section_pattern };
enum class SoundSectionLabel : std::uint8_t { intro, verse, chorus, breakdown, drop, outro };
struct SoundSectionIntent final {
  bool enabled{};
  SoundSectionLabel label{SoundSectionLabel::verse};
  double start{}, end{32}, gain{1}; // Beats after the shared rhythm offset and member delay.
  friend bool operator==(const SoundSectionIntent&, const SoundSectionIntent&) = default;
};
struct SoundStructureIntent final {
  SoundRhythmScope scope{SoundRhythmScope::events};
  double phrase_bars{8};
  std::array<SoundSectionIntent, 8> sections;
  friend bool operator==(const SoundStructureIntent&, const SoundStructureIntent&) = default;
};
inline constexpr std::array<std::string_view, 8> kSoundSectionPrefixes{
    "effector.sound.section1.", "effector.sound.section2.", "effector.sound.section3.", "effector.sound.section4.",
    "effector.sound.section5.", "effector.sound.section6.", "effector.sound.section7.", "effector.sound.section8."};
inline constexpr std::array<std::string_view, 2> kSoundSectionChoices{"enabled", "label"};
struct SoundSectionNumber final {
  std::string_view suffix; const char* label; double SoundSectionIntent::*member;
  double minimum, maximum;
};
inline constexpr std::array kSoundSectionNumbers{
    SoundSectionNumber{"start", "Start Beat", &SoundSectionIntent::start, -1'000'000, 1'000'000},
    SoundSectionNumber{"end", "End Beat", &SoundSectionIntent::end, -1'000'000, 1'000'000},
    SoundSectionNumber{"gain", "Section Gain", &SoundSectionIntent::gain, 0, 4}};
template<class Section, class Visitor> bool visit_sound_section(Section& section, std::string_view suffix, Visitor&& visit) {
  for (const auto& p : kSoundSectionNumbers) if (suffix == p.suffix) return visit(section.*p.member);
  if (suffix == "enabled") return visit(section.enabled);
  if (suffix == "label") return visit(section.label);
  return false;
}
template<class Structure, class Visitor> bool visit_sound_structure(Structure& structure, std::string_view id, Visitor&& visit) {
  if (id == "effector.sound.scope") return visit(structure.scope);
  if (id == "effector.sound.phrase_bars") return visit(structure.phrase_bars);
  for (std::size_t i = 0; i < kSoundSectionPrefixes.size(); ++i)
    if (id.starts_with(kSoundSectionPrefixes[i])) return visit_sound_section(structure.sections[i], id.substr(kSoundSectionPrefixes[i].size()), visit);
  return false;
}
inline bool valid_sound_structure(const SoundStructureIntent& value) noexcept {
  if (value.scope > SoundRhythmScope::section_pattern || !std::isfinite(value.phrase_bars) || value.phrase_bars < 1 || value.phrase_bars > 1024) return false;
  for (const auto& section : value.sections) {
    if (section.label > SoundSectionLabel::outro) return false;
    for (const auto& p : kSoundSectionNumbers)
      if (!std::isfinite(section.*p.member) || section.*p.member < p.minimum || section.*p.member > p.maximum) return false;
  }
  return true;
}
} // namespace vecto::core
