#define VECTO_SOUND_BAND(prefix) \
    {prefix "enabled", "Band Enabled", PropertyType::boolean}, \
    {prefix "solo", "Solo Band", PropertyType::boolean}, \
    {prefix "normalize", "Normalize Energy", PropertyType::boolean}, \
    {prefix "invert", "Invert Response", PropertyType::boolean}, \
    {prefix "pitch_class", "Pitch Class", PropertyType::string}, \
    {prefix "response", "Audio Response", PropertyType::string}, \
    {prefix "channel", "Stereo Channel", PropertyType::string}, \
    {prefix "output", "Band Output", PropertyType::string}, \
    {prefix "distribution", "Frequency Distribution", PropertyType::string}, \
    {prefix "low", "Band Low", PropertyType::number}, \
    {prefix "high", "Band High", PropertyType::number}, \
    {prefix "gain", "Gain", PropertyType::number}, \
    {prefix "floor", "Floor", PropertyType::number}, \
    {prefix "threshold", "Threshold", PropertyType::number}, \
    {prefix "attack", "Attack (s)", PropertyType::number}, \
    {prefix "release", "Release (s)", PropertyType::number}, \
    {prefix "overlap", "Overlap", PropertyType::number}, \
    {prefix "falloff", "Edge Falloff", PropertyType::number}, \
    {prefix "pitch_confidence", "Pitch Confidence", PropertyType::number}, \
    {prefix "output_low", "Output Low", PropertyType::number}, \
    {prefix "output_high", "Output High", PropertyType::number},
VECTO_SOUND_BAND("effector.sound.audio.")
VECTO_SOUND_BAND("effector.sound.band2.")
VECTO_SOUND_BAND("effector.sound.band3.")
VECTO_SOUND_BAND("effector.sound.band4.")
#undef VECTO_SOUND_BAND
