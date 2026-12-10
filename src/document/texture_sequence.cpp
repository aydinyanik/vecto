#include "vecto/core/texture_sequence.hpp"

#include <algorithm>
#include <cmath>
#include <fstream>
#include <list>
#include <mutex>
#include <system_error>

namespace vecto::core {
namespace {

// Encoded frames kept between requests; a playing sequence reads each file once.
constexpr std::size_t kCacheBytes = std::size_t{512} * 1024 * 1024;
constexpr std::size_t kCacheEntries = 4096;
// Texture files above this are refused like oversized single textures.
constexpr std::uintmax_t kMaxFileBytes = std::uintmax_t{256} * 1024 * 1024;

struct CachedFrame final {
    std::filesystem::path path;
    std::uintmax_t size{};
    std::filesystem::file_time_type modified{};
    std::shared_ptr<const ImageOriginal> original;
};

std::mutex cache_mutex;
std::list<CachedFrame> cache;  // Most recently used first.
std::size_t cache_bytes{};

std::string utf8(const std::filesystem::path& path) {
    const auto text = path.u8string();
    return std::string(text.begin(), text.end());
}

std::filesystem::path from_utf8(std::string_view text) {
    return std::filesystem::path(std::u8string(text.begin(), text.end()));
}

bool all_digits(std::string_view text) {
    return !text.empty() && std::ranges::all_of(text, [](char c) { return c >= '0' && c <= '9'; });
}

std::optional<std::int64_t> parse_number(std::string_view digits) {
    if (digits.empty() || digits.size() > 15) {
        return std::nullopt;
    }
    std::int64_t value = 0;
    for (const char c : digits) {
        value = value * 10 + (c - '0');
    }
    return value;
}

// The file holding `number`: the name's own digit width first, then the plain number.
std::filesystem::path frame_path(const std::filesystem::path& file, const TextureSequenceName& name,
                                 std::int64_t number) {
    const auto directory = file.parent_path();
    auto plain = std::to_string(std::abs(number));
    auto padded = plain;
    if (padded.size() < name.digits.size()) {
        padded.insert(0, name.digits.size() - padded.size(), '0');
    }
    const auto sign = number < 0 ? std::string("-") : std::string();
    auto candidate = directory / from_utf8(name.prefix + sign + padded + name.suffix);
    std::error_code error;
    if (padded == plain || std::filesystem::is_regular_file(candidate, error)) {
        return candidate;
    }
    return directory / from_utf8(name.prefix + sign + plain + name.suffix);
}

void evict_locked() {
    while (!cache.empty() && (cache_bytes > kCacheBytes || cache.size() > kCacheEntries)) {
        cache_bytes -= cache.back().original->bytes.size();
        cache.pop_back();
    }
}

}  // namespace

std::int64_t texture_sequence_number(const TextureSequenceSettings& settings, double frame, double fps) noexcept {
    const auto first = settings.frame_start;
    const auto length = std::max<std::int64_t>(1, settings.frame_end - settings.frame_start + 1);
    const auto plays = std::clamp<std::int64_t>(settings.loops, 0, 1000000) + 1;
    const double total = double(length) * double(plays);
    const double elapsed = frame - double(settings.range_start);
    double position = 0;
    switch (settings.timing) {
        case TextureSequenceTiming::frame: position = elapsed; break;
        case TextureSequenceTiming::time:
            position = fps > 0 ? elapsed / fps * double(std::max<std::int64_t>(1, settings.frame_rate)) : elapsed;
            break;
        case TextureSequenceTiming::range: {
            const double span = double(std::max<std::int64_t>(1, settings.range_end - settings.range_start + 1));
            position = elapsed / span * total;
            break;
        }
    }
    if (!std::isfinite(position)) {
        position = 0;
    }
    // A hair of tolerance keeps exact frame boundaries on their own file.
    const double step = std::clamp(std::floor(position + 1e-6), 0.0, total - 1.0);
    const auto index = std::int64_t(step) % length;
    const auto shifted = ((index + settings.start_offset % length) % length + length) % length;
    return first + shifted;
}

std::optional<TextureSequenceName> texture_sequence_name(std::string_view file_name) {
    const auto dot = file_name.rfind('.');
    const auto stem_end = dot == std::string_view::npos ? file_name.size() : dot;
    auto end = stem_end;
    while (end > 0 && (file_name[end - 1] < '0' || file_name[end - 1] > '9')) {
        --end;
    }
    if (end == 0) {
        return std::nullopt;
    }
    auto begin = end;
    while (begin > 0 && file_name[begin - 1] >= '0' && file_name[begin - 1] <= '9') {
        --begin;
    }
    TextureSequenceName name;
    name.prefix = std::string(file_name.substr(0, begin));
    name.digits = std::string(file_name.substr(begin, end - begin));
    name.suffix = std::string(file_name.substr(end));
    const auto number = parse_number(name.digits);
    if (!number) {
        return std::nullopt;
    }
    name.number = *number;
    return name;
}

std::optional<std::pair<std::int64_t, std::int64_t>> texture_sequence_range(const std::filesystem::path& file) {
    const auto name = texture_sequence_name(utf8(file.filename()));
    if (!name) {
        return std::nullopt;
    }
    std::error_code error;
    std::filesystem::directory_iterator entries(file.parent_path(), error);
    if (error) {
        return std::nullopt;
    }
    std::optional<std::pair<std::int64_t, std::int64_t>> range;
    for (const auto& entry : entries) {
        if (!entry.is_regular_file(error)) {
            continue;
        }
        const auto text = utf8(entry.path().filename());
        if (text.size() <= name->prefix.size() + name->suffix.size() || !text.starts_with(name->prefix) ||
            !text.ends_with(name->suffix)) {
            continue;
        }
        const auto middle = std::string_view(text).substr(name->prefix.size(),
                                                          text.size() - name->prefix.size() - name->suffix.size());
        const auto number = all_digits(middle) ? parse_number(middle) : std::nullopt;
        if (!number) {
            continue;
        }
        range = range ? std::pair{std::min(range->first, *number), std::max(range->second, *number)}
                      : std::pair{*number, *number};
    }
    return range;
}

std::shared_ptr<const ImageOriginal> texture_sequence_frame(const std::filesystem::path& file, std::int64_t number,
                                                            std::string& revision) {
    revision.clear();
    const auto name = texture_sequence_name(utf8(file.filename()));
    if (!name) {
        return nullptr;
    }
    const auto path = frame_path(file, *name, number);
    std::error_code error;
    const auto size = std::filesystem::file_size(path, error);
    if (error || size == 0 || size > kMaxFileBytes) {
        return nullptr;
    }
    const auto modified = std::filesystem::last_write_time(path, error);
    if (error) {
        return nullptr;
    }
    revision = "sequence:" + utf8(path) + ":" + std::to_string(size) + ":" +
               std::to_string(modified.time_since_epoch().count());
    {
        const std::lock_guard lock(cache_mutex);
        const auto found = std::ranges::find(cache, path, &CachedFrame::path);
        if (found != cache.end()) {
            if (found->size == size && found->modified == modified) {
                cache.splice(cache.begin(), cache, found);
                return cache.front().original;
            }
            cache_bytes -= found->original->bytes.size();
            cache.erase(found);
        }
    }
    std::ifstream stream(path, std::ios::binary);
    auto original = std::make_shared<ImageOriginal>();
    original->bytes.resize(std::size_t(size));
    if (!stream.read(reinterpret_cast<char*>(original->bytes.data()), std::streamsize(size))) {
        revision.clear();
        return nullptr;
    }
    original->file_size = size;
    original->file_time = std::int64_t(modified.time_since_epoch().count());
    const std::lock_guard lock(cache_mutex);
    cache.push_front({path, size, modified, original});
    cache_bytes += original->bytes.size();
    evict_locked();
    return original;
}

void forget_texture_sequence(const std::filesystem::path& file) {
    const auto name = texture_sequence_name(utf8(file.filename()));
    if (!name) {
        return;
    }
    const auto directory = file.parent_path();
    const std::lock_guard lock(cache_mutex);
    for (auto at = cache.begin(); at != cache.end();) {
        const auto text = utf8(at->path.filename());
        if (at->path.parent_path() == directory && text.starts_with(name->prefix) && text.ends_with(name->suffix)) {
            cache_bytes -= at->original->bytes.size();
            at = cache.erase(at);
        } else {
            ++at;
        }
    }
}

}  // namespace vecto::core
