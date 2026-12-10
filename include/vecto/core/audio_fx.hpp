#pragma once

#include "vecto/core/document_value_types.hpp"
#include "vecto/core/effector_field_intent.hpp"

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <span>
#include <array>
#include <limits>
#include <vector>

namespace vecto::core {

enum class AudioEffectKind : std::uint8_t { gain, filter, stereo, eq, wah, compressor, delay, reverb, distortion, chorus, tremolo, phaser, vibrato, gate };
inline constexpr std::array<std::string_view, 14> kAudioEffectKindLabels{"Gain", "Filter", "Balance & Width", "EQ", "Wah", "Compressor", "Delay", "Reverb", "Distortion", "Chorus / Flanger", "Tremolo / Auto Pan", "Phaser", "Vibrato", "Gate"};
struct AudioGateParameters final {
  double threshold{-40.}, range{80.}, attack{1.}, hold{50.}, release{150.}, hysteresis{4.};
  friend bool operator==(const AudioGateParameters&, const AudioGateParameters&) = default;
};
inline constexpr std::array kAudioGateMembers{&AudioGateParameters::threshold, &AudioGateParameters::range,
    &AudioGateParameters::attack, &AudioGateParameters::hold, &AudioGateParameters::release, &AudioGateParameters::hysteresis};
enum class AudioChorusMode : std::uint8_t { chorus, flanger };
inline constexpr std::array<std::string_view, 2> kAudioChorusModeLabels{"Chorus", "Flanger"};
struct AudioChorusParameters final {
  AudioChorusMode mode{AudioChorusMode::chorus};
  double rate{.8}, depth{50.}, delay{15.}, feedback{}, spread{90.}, mix{50.};
  std::int64_t voices{2};
  friend bool operator==(const AudioChorusParameters&, const AudioChorusParameters&) = default;
};
inline constexpr std::array kAudioChorusMembers{&AudioChorusParameters::rate, &AudioChorusParameters::depth,
    &AudioChorusParameters::delay, &AudioChorusParameters::feedback, &AudioChorusParameters::spread, &AudioChorusParameters::mix};
inline constexpr double kAudioChorusMaxTailSeconds = 30.;
struct AudioChorusPreset final { std::string_view name; AudioChorusParameters parameters; };
inline constexpr std::array kAudioChorusPresets{
    AudioChorusPreset{"Chorus Default", {}},
    AudioChorusPreset{"Subtle", {AudioChorusMode::chorus, .6, 25., 12., 0., 60., 30., 2}},
    AudioChorusPreset{"Wide", {AudioChorusMode::chorus, .8, 65., 20., 0., 180., 50., 2}},
    AudioChorusPreset{"Ensemble", {AudioChorusMode::chorus, 1.2, 80., 22., 15., 120., 60., 4}},
    AudioChorusPreset{"Flanger Default", {AudioChorusMode::flanger, .25, 50., 2., 50., 90., 50., 2}},
    AudioChorusPreset{"Jet", {AudioChorusMode::flanger, .15, 90., 3., 75., 90., 50., 2}},
    AudioChorusPreset{"Metallic", {AudioChorusMode::flanger, .4, 35., 1., -70., 180., 50., 2}}};
enum class AudioDistortionType : std::uint8_t { soft_clip, hard_clip, foldback, bit_crush, rate_reduction };
inline constexpr std::array<std::string_view, 5> kAudioDistortionTypeLabels{"Soft Clip", "Hard Clip", "Foldback", "Bit Crush", "Rate Reduction"};
struct AudioDistortionParameters final {
  AudioDistortionType type{AudioDistortionType::soft_clip};
  double drive{12.}, bias{}, tone{12000.}, output{}, mix{100.}, bits{8.}, rate{8000.};
  friend bool operator==(const AudioDistortionParameters&, const AudioDistortionParameters&) = default;
};
inline constexpr std::array kAudioDistortionMembers{&AudioDistortionParameters::drive, &AudioDistortionParameters::bias,
    &AudioDistortionParameters::tone, &AudioDistortionParameters::output, &AudioDistortionParameters::mix,
    &AudioDistortionParameters::bits, &AudioDistortionParameters::rate};
struct AudioReverbParameters final {
  double size{50.}, decay{2.}, damping{40.}, pre_delay{20.}, width{100.}, mix{25.};
  friend bool operator==(const AudioReverbParameters&, const AudioReverbParameters&) = default;
};
inline constexpr std::array kAudioReverbMembers{&AudioReverbParameters::size, &AudioReverbParameters::decay,
    &AudioReverbParameters::damping, &AudioReverbParameters::pre_delay, &AudioReverbParameters::width, &AudioReverbParameters::mix};
inline constexpr double kAudioReverbMaxTailSeconds = 60.;
inline constexpr double kAudioReverbSlew = .125; // delay samples changed per output sample
enum class AudioDelayDivision : std::uint8_t {
  whole, whole_dotted, whole_triplet, half, half_dotted, half_triplet,
  quarter, quarter_dotted, quarter_triplet, eighth, eighth_dotted, eighth_triplet,
  sixteenth, sixteenth_dotted, sixteenth_triplet
};
inline constexpr std::array<std::string_view, 15> kAudioDelayDivisionLabels{
    "1/1", "1/1 Dotted", "1/1 Triplet", "1/2", "1/2 Dotted", "1/2 Triplet",
    "1/4", "1/4 Dotted", "1/4 Triplet", "1/8", "1/8 Dotted", "1/8 Triplet",
    "1/16", "1/16 Dotted", "1/16 Triplet"};
inline constexpr std::array<double, 15> kAudioDelayDivisionBeats{
    4., 6., 8./3., 2., 3., 4./3., 1., 1.5, 2./3., .5, .75, 1./3., .25, .375, 1./6.};
enum class AudioTremoloMode : std::uint8_t { tremolo, auto_pan };
enum class AudioTremoloShape : std::uint8_t { sine, triangle, square, saw_up, saw_down };
inline constexpr std::array<std::string_view, 2> kAudioTremoloModeLabels{"Tremolo", "Auto Pan"};
inline constexpr std::array<std::string_view, 5> kAudioTremoloShapeLabels{"Sine", "Triangle", "Square", "Saw Up", "Saw Down"};
// Vibrato uses the first two shared shapes; no dry/wet or feedback parameter.
inline constexpr auto kAudioVibratoShapeLabels = std::span(kAudioTremoloShapeLabels).first<2>();
struct AudioVibratoParameters final {
  AudioTremoloShape shape{AudioTremoloShape::sine};
  bool sync{};
  AudioDelayDivision division{AudioDelayDivision::sixteenth};
  double rate{5.}, depth{30.}, stereo_phase{};
  friend bool operator==(const AudioVibratoParameters&, const AudioVibratoParameters&) = default;
};
inline constexpr std::array kAudioVibratoMembers{&AudioVibratoParameters::rate, &AudioVibratoParameters::depth,
    &AudioVibratoParameters::stereo_phase};
// Triangle at 200 cents / .1 Hz: 2*(1-2^(-200/1200))/(4*.1) < .546 s.
// Sync below .1 Hz is excursion-limited to this same allocation bound.
inline constexpr double kAudioVibratoMaxDelaySeconds = .546;
struct AudioTremoloParameters final {
  AudioTremoloMode mode{AudioTremoloMode::tremolo};
  AudioTremoloShape shape{AudioTremoloShape::sine};
  bool sync{};
  AudioDelayDivision division{AudioDelayDivision::eighth};
  double rate{4.}, depth{50.}, phase{}, stereo_phase{};
  friend bool operator==(const AudioTremoloParameters&, const AudioTremoloParameters&) = default;
};
inline constexpr std::array kAudioTremoloMembers{&AudioTremoloParameters::rate, &AudioTremoloParameters::depth,
    &AudioTremoloParameters::phase, &AudioTremoloParameters::stereo_phase};
enum class AudioPhaserStages : std::uint8_t { two, four, six, eight, twelve };
inline constexpr std::array<std::string_view, 5> kAudioPhaserStageLabels{"2", "4", "6", "8", "12"};
inline constexpr std::array<unsigned, 5> kAudioPhaserStageCounts{2, 4, 6, 8, 12};
struct AudioPhaserParameters final {
  AudioPhaserStages stages{AudioPhaserStages::four};
  bool sync{};
  AudioDelayDivision division{AudioDelayDivision::quarter};
  double rate{.5}, depth{100.}, low_frequency{200.}, high_frequency{4000.};
  double feedback{50.}, stereo_phase{90.}, mix{50.};
  friend bool operator==(const AudioPhaserParameters&, const AudioPhaserParameters&) = default;
};
inline constexpr std::array kAudioPhaserMembers{&AudioPhaserParameters::rate, &AudioPhaserParameters::depth,
    &AudioPhaserParameters::low_frequency, &AudioPhaserParameters::high_frequency,
    &AudioPhaserParameters::feedback, &AudioPhaserParameters::stereo_phase, &AudioPhaserParameters::mix};
inline constexpr double kAudioPhaserMaxTailSeconds = 256.;
struct AudioDelayParameters final {
  double time{375.}, feedback{35.}, high_cut{8000.}, mix{30.};
  bool sync{}, ping_pong{};
  AudioDelayDivision division{AudioDelayDivision::eighth};
  friend bool operator==(const AudioDelayParameters&, const AudioDelayParameters&) = default;
};
inline constexpr std::array kAudioDelayMembers{&AudioDelayParameters::time, &AudioDelayParameters::feedback,
    &AudioDelayParameters::high_cut, &AudioDelayParameters::mix};
inline constexpr double kAudioTailFloor = 0.00003162277660168379; // -90 dB amplitude
inline constexpr double kAudioDelayMaxTailSeconds = 30.;
inline constexpr double kAudioDelaySlew = .25; // delay samples changed per output sample
enum class AudioCompressorDetection : std::uint8_t { peak, rms };
inline constexpr std::array<std::string_view, 2> kAudioCompressorDetectionLabels{"Peak", "RMS"};
struct AudioCompressorParameters final {
  double threshold{-18.}, ratio{4.}, knee{6.}, attack{10.}, release{100.}, makeup{}, mix{100.};
  bool stereo_link{true};
  AudioCompressorDetection detection{AudioCompressorDetection::peak};
  friend bool operator==(const AudioCompressorParameters&, const AudioCompressorParameters&) = default;
};
// Numeric order matches audio_fx_numbers(compressor), for codecs and controls.
inline constexpr std::array kAudioCompressorMembers{&AudioCompressorParameters::threshold,
    &AudioCompressorParameters::ratio, &AudioCompressorParameters::knee, &AudioCompressorParameters::attack,
    &AudioCompressorParameters::release, &AudioCompressorParameters::makeup, &AudioCompressorParameters::mix};
inline constexpr double kAudioCompressorRmsSeconds = .010;
enum class AudioWahMode : std::uint8_t { manual, lfo, envelope };
inline constexpr std::array<std::string_view, 3> kAudioWahModeLabels{"Manual", "LFO", "Envelope"};
struct AudioWahParameters final {
  AudioWahMode mode{AudioWahMode::lfo};
  double position{50.}, low_frequency{350.}, high_frequency{2200.}, resonance{5.};
  double rate{1.5}, depth{100.}, stereo_phase{};
  double sensitivity{}, attack{10.}, release{150.}, mix{100.};
  friend bool operator==(const AudioWahParameters&, const AudioWahParameters&) = default;
};
enum class AudioFilterMode : std::uint8_t { low_pass, high_pass };
inline constexpr std::array<std::string_view, 2> kAudioFilterModeLabels{"Low-pass", "High-pass"};
enum class AudioEqType : std::uint8_t { bell, low_shelf, high_shelf, low_pass, high_pass, band_pass, notch };
inline constexpr std::array<std::string_view, 7> kAudioEqTypeLabels{
    "Bell", "Low Shelf", "High Shelf", "Low-pass", "High-pass", "Band-pass", "Notch"};
inline constexpr std::size_t kAudioEqBandCount = 4;
inline constexpr std::array<std::string_view, kAudioEqBandCount> kAudioEqBandPrefixes{"band1.", "band2.", "band3.", "band4."};
struct AudioEqBand final {
  AudioEqType type{AudioEqType::bell};
  double frequency_hz{1000.}, gain_db{}, q{.707};
  bool enabled{true};
  friend bool operator==(const AudioEqBand&, const AudioEqBand&) = default;
};
inline constexpr std::array<AudioEqBand, kAudioEqBandCount> kAudioEqDefaultBands{{
    {AudioEqType::low_shelf, 100.}, {AudioEqType::bell, 500.},
    {AudioEqType::bell, 2000.}, {AudioEqType::high_shelf, 8000.}}};
inline constexpr std::size_t kAudioEffectLimit = 32;
inline constexpr std::size_t kAudioChainLimit = 32;
inline constexpr double kAudioGainFloor = -96.0;
inline constexpr std::uint32_t kAudioControlFrames = 32;

enum class AudioProbeDirection : std::uint8_t { forward, reverse };
inline constexpr std::array<std::string_view, 2> kAudioProbeDirectionLabels{"Forward", "Reverse"};
enum class AudioProbeTiming : std::uint8_t { clip_span, tempo };
enum class AudioProbeLapsPer : std::uint8_t { beat, bar };
enum class AudioProbeInterpolation : std::uint8_t { smooth, linear, stepped };
inline constexpr std::array<std::string_view, 2> kAudioProbeTimingLabels{"Clip Span", "Tempo"};
inline constexpr std::array<std::string_view, 2> kAudioProbeLapsPerLabels{"Beat", "Bar"};
inline constexpr std::array<std::string_view, 3> kAudioProbeInterpolationLabels{"Smooth", "Linear", "Stepped"};
inline constexpr double kAudioProbeMinLaps = std::numeric_limits<double>::denorm_min();
inline constexpr double kAudioProbeMaxLaps = 1e6;
inline constexpr std::size_t kAudioProbeLimit = 32;
// Clip-local intent. References are structural; numeric/mode controls are keyable.
struct AudioCurveProbe final {
  Uuid id{make_uuid_v7()};
  std::string name{"Probe 1"};
  std::optional<Uuid> curve;
  double start{}, end{1.}, offset{};
  AudioProbeDirection direction{AudioProbeDirection::forward};
  double laps{1.};
  AudioProbeTiming timing{AudioProbeTiming::clip_span};
  AudioProbeLapsPer laps_per{AudioProbeLapsPer::beat};
  AudioProbeInterpolation interpolation{AudioProbeInterpolation::smooth};
  // Empty selects the owning clip's prepared beat markers, when available.
  std::optional<Uuid> beat_source;
  friend bool operator==(const AudioCurveProbe&, const AudioCurveProbe&) = default;
};

struct AudioEffect final {
  Uuid id;
  AudioEffectKind kind{AudioEffectKind::gain};
  bool enabled{true};
  double gain_db{};
  AudioFilterMode filter_mode{AudioFilterMode::low_pass};
  double cutoff_hz{1000.};
  double resonance_q{.707};
  double balance_percent{};
  double width_percent{100.};
  std::vector<FieldAssignment> fields{};
  std::array<AudioEqBand, kAudioEqBandCount> eq_bands{kAudioEqDefaultBands};
  double output_gain_db{};
  AudioWahParameters wah{};
  AudioCompressorParameters compressor{};
  AudioDelayParameters delay{};
  AudioReverbParameters reverb{};
  AudioDistortionParameters distortion{};
  AudioChorusParameters chorus{};
  AudioTremoloParameters tremolo{};
  AudioPhaserParameters phaser{};
  AudioVibratoParameters vibrato{};
  AudioGateParameters gate{};
  friend bool operator==(const AudioEffect&, const AudioEffect&) = default;
};

// Numeric scrub/default metadata; mode is an integer Step property (0/1),
// Enabled a Boolean Step property defaulting to true. Members form UUID addresses.
struct AudioFxNumberSpec final {
  std::string_view member, label, units;
  double minimum{}, maximum{}, default_value{}, increment{};
  bool logarithmic{};
};
[[nodiscard]] std::span<const AudioFxNumberSpec> audio_fx_numbers(AudioEffectKind) noexcept;
// Mode-specific widget bounds/defaults. Authored Delay uses the union [.5,40] ms;
// evaluation clamps into the selected mode without modifying intent or keys.
[[nodiscard]] std::span<const AudioFxNumberSpec> audio_chorus_numbers(AudioChorusMode) noexcept;
[[nodiscard]] std::span<const AudioFxNumberSpec> audio_probe_numbers() noexcept;
[[nodiscard]] bool valid_audio_probe(const AudioCurveProbe&) noexcept;
[[nodiscard]] std::string audio_probe_address(const Uuid& probe, std::string_view member);
// Seconds of history per serial effect. Serial chains add these budgets; parallel
// voices pre-roll independently. Filter's worst pole (20 Hz, Q=10) decays >210 dB.
// EQ: Bell +24 dB, Q=18, 20 Hz has damping 1/(18*10^(24/40)),
// decay pi*20/(18*10^(24/40)) > .876/s. 32 s/band gives >240 dB;
// shelves (including overdamped Q=.1) decay faster. Add all four serial bands.
[[nodiscard]] constexpr double audio_effect_preroll(AudioEffectKind kind) noexcept {
  // Wah: at most 8 s of TPT poles plus 32 release time constants (2 s max).
  // Actual initialization uses sampled settings, not these worst-case limits.
  return kind == AudioEffectKind::filter ? 4. : kind == AudioEffectKind::eq ? 128. :
      kind == AudioEffectKind::wah ? 72. : kind == AudioEffectKind::compressor ? 64. :
      kind == AudioEffectKind::delay ? kAudioDelayMaxTailSeconds :
      kind == AudioEffectKind::reverb ? kAudioReverbMaxTailSeconds : kind == AudioEffectKind::distortion ? 4. :
      kind == AudioEffectKind::chorus ? kAudioChorusMaxTailSeconds : kind == AudioEffectKind::tremolo ? .032 :
      kind == AudioEffectKind::phaser ? kAudioPhaserMaxTailSeconds :
      kind == AudioEffectKind::vibrato ? kAudioVibratoMaxDelaySeconds + .001 :
      kind == AudioEffectKind::gate ? 130.032 : 0.; // Hold + 32 release constants + control settling.
}

// Payload of a shared Style definition; the Style tag owns identity and bypass.
struct AudioFxChain final {
  std::vector<AudioEffect> effects; // signal order, never identity by position
  friend bool operator==(const AudioFxChain&, const AudioFxChain&) = default;
};

// A tag uses an empty effect ID. Selection and commands never identify an
// effect by its mutable stack position.
struct AudioFxSelection final {
  Uuid owner;
  Uuid effect;
  Uuid chain{};
  // Written out rather than defaulted: clang-cl treats a defaulted == on this 48-byte
  // struct as bitwise, and MSVC's STL then sends std::find down a vectorized path that
  // static_asserts on that size.
  friend bool operator==(const AudioFxSelection& left, const AudioFxSelection& right) {
    return left.owner == right.owner && left.effect == right.effect && left.chain == right.chain;
  }
};

class Document;
struct AudioProbeSelection final {
  Uuid owner, probe;
  friend bool operator==(const AudioProbeSelection&, const AudioProbeSelection&) = default;
};
[[nodiscard]] std::span<const AudioCurveProbe> audio_probes(const Document&, const Uuid& owner) noexcept;
[[nodiscard]] const AudioCurveProbe* audio_probe(const Document&, const AudioProbeSelection&) noexcept;
// Structural eligibility; evaluated empty/degenerate geometry is diagnosed at sampling time.
[[nodiscard]] bool audio_probe_curve(const Document&, const Uuid&) noexcept;
// Sound objects (BPM/Beat Map) or editorial audio clips. Missing beat data is a
// sampling diagnostic, not a structural error, so sources remain editable.
[[nodiscard]] bool audio_probe_beat_source(const Document&, const Uuid&) noexcept;
[[nodiscard]] std::optional<Uuid> audio_effect_definition(const Document&, const Uuid& effect) noexcept;
struct StyleTagIntent;
struct StyleDefinitionIntent;
[[nodiscard]] bool valid_audio_fx(const AudioFxChain&) noexcept;
[[nodiscard]] std::vector<Uuid> audio_fx_chains(const Document&, const Uuid& owner);
[[nodiscard]] const StyleTagIntent* audio_fx_tag(const Document&, const AudioFxSelection&) noexcept;
[[nodiscard]] const StyleDefinitionIntent* audio_fx_definition(const Document&, const Uuid& tag) noexcept;
[[nodiscard]] std::string audio_effect_address(const Uuid&, std::string_view member);
[[nodiscard]] std::string audio_chain_address(const Uuid& tag);
// Field channels reuse effect.<effect>.field.layer.<layer>.<member>, on the definition.
[[nodiscard]] std::string audio_field_address(const Uuid& effect, const Uuid& layer, std::string_view member);

} // namespace vecto::core
