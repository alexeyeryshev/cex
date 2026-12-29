#include "track.hpp"

#include <algorithm>
#include <cerrno>
#include <cmath>
#include <cstring>
#include <fcntl.h>
#include <ranges>
#include <unistd.h>

namespace cex {
namespace {

constexpr int64_t kHeader     = 44;
constexpr int64_t kMaxSamples = (UINT32_MAX - 36) / 2;  // The sizes in the header have 32 bits: 37 hours.

}  // namespace

Result<TrackWriter> TrackWriter::create(const std::string & path) {
    if (const auto empty = write_wav(path, {}); !empty) return std::unexpected(empty.error());
    Fd file(::open(path.c_str(), O_RDWR | O_CLOEXEC | O_NOFOLLOW));
    return file ? Result<TrackWriter>(TrackWriter(std::move(file))) : os_error("write", path);
}

Result<TrackWriter> TrackWriter::open(const std::string & path) {
    TrackWriter   track(Fd(::open(path.c_str(), O_RDWR | O_CLOEXEC | O_NOFOLLOW)));
    const int64_t size = ::lseek(track.file_.fd, 0, SEEK_END);
    if (size < 0) return os_error("read", path);
    // The last sample can have only one of its two bytes.
    if (size < kHeader) return track;
    if (const auto ok = track.grow(std::min((size - kHeader) / 2, kMaxSamples)); !ok) return std::unexpected(ok.error());
    return track;
}

Result<> TrackWriter::grow(int64_t samples) {
    const auto data = static_cast<uint32_t>(samples * 2), all = data + 36;
    if (const auto ok = write_all(file_.fd, &all, 4, 4); !ok) return ok;
    if (const auto ok = write_all(file_.fd, &data, 4, 40); !ok) return ok;
    samples_ = samples;
    return {};
}

Result<> TrackWriter::add(std::span<const float> pcm) {
    if (std::ssize(pcm) > kMaxSamples - samples_) return fail("recording reached the RIFF size limit");
    std::vector<int16_t> out(pcm.size());
    std::ranges::transform(pcm, out.begin(), [](float v) { return static_cast<int16_t>(std::lrint(std::clamp(v, -1.f, 1.f) * 32767.f)); });
    if (const auto ok = write_all(file_.fd, out.data(), out.size() * 2, kHeader + samples_ * 2); !ok) return ok;
    return grow(samples_ + std::ssize(pcm));
}

Result<> TrackWriter::skip(int64_t samples) {
    if (samples > kMaxSamples - samples_) return fail("recording reached the RIFF size limit");
    if (::ftruncate(file_.fd, kHeader + (samples_ + samples) * 2) != 0) return fail("cannot write: {}", std::strerror(errno));
    return grow(samples_ + samples);
}

Result<std::vector<float>> TrackWriter::read(int64_t begin, int64_t end) const {
    std::vector<int16_t> pcm(static_cast<size_t>(end - begin));
    const auto           bytes = std::ssize(pcm) * 2;
    if (::pread(file_.fd, pcm.data(), static_cast<size_t>(bytes), kHeader + begin * 2) != bytes) return fail("cannot read the sound of the meeting");
    return pcm | std::views::transform([](int16_t v) { return static_cast<float>(v) * 0x1p-15f; }) | std::ranges::to<std::vector>();
}

}  // namespace cex
