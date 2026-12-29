#include "file.hpp"

#include "../base/cf.hpp"
#include "pauses.hpp"

#include <Accelerate/Accelerate.h>
#include <AudioToolbox/AudioToolbox.h>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

namespace cex {
namespace {

template <class T> T load(const uint8_t * p) {
    T v;
    std::memcpy(&v, p, sizeof v);
    return v;
}

// 16-bit mono 16 kHz PCM is the format that Hex records. All other formats use AudioToolbox.
std::optional<std::vector<float>> read_plain_wav(const uint8_t * p, size_t size) {
    if (size < 12 || std::memcmp(p, "RIFF", 4) || std::memcmp(p + 8, "WAVE", 4)) return {};
    bool plain = false;
    for (size_t at = 12; size - at >= 8;) {
        const size_t len = load<uint32_t>(p + at + 4), body = at + 8;
        if (!std::memcmp(p + at, "fmt ", 4) && len >= 16 && size - body >= 16) {
            plain = load<uint16_t>(p + body) == 1 && load<uint16_t>(p + body + 2) == 1 &&
                    load<uint32_t>(p + body + 4) == 16000 && load<uint16_t>(p + body + 14) == 16;
        } else if (!std::memcmp(p + at, "data", 4)) {
            if (!plain) return {};
            const size_t       n = std::min(len, size - body) / 2;
            std::vector<float> out(n);
            for (size_t i = 0; i < n; ++i) out[i] = static_cast<float>(load<int16_t>(p + body + 2 * i)) * 0x1p-15f;
            return out;
        }
        if (len > size - body) return {};
        at = body + len + (len & 1);
        if (at > size) return {};
    }
    return {};
}
std::optional<std::vector<float>> read_plain_wav(const std::string & path) {
    const Fd    file(::open(path.c_str(), O_RDONLY | O_NONBLOCK | O_CLOEXEC));
    struct stat st{};
    char        head[4] = {};
    if (!file || ::fstat(file.fd, &st) || !S_ISREG(st.st_mode) || ::pread(file.fd, head, 4, 0) != 4 || std::memcmp(head, "RIFF", 4)) return {};
    // A read is faster than a map here, because the samples are used one time.
    const auto size  = static_cast<size_t>(std::min<off_t>(st.st_size, UINT32_MAX));
    const auto bytes = std::make_unique_for_overwrite<uint8_t[]>(size);
    size_t     got   = 0;
    for (ssize_t n; got < size && (n = ::pread(file.fd, bytes.get() + got, size - got, static_cast<off_t>(got))) > 0;) got += static_cast<size_t>(n);
    return read_plain_wav(bytes.get(), got);
}

}  // namespace

void AudioReader::Close::operator()(OpaqueExtAudioFile * file) const { ExtAudioFileDispose(file); }

Result<AudioReader> AudioReader::open(const std::string & path) {
    const auto  error = fail("could not decode audio file '{}'", path);
    struct stat st{};
    if (::stat(path.c_str(), &st) != 0 || !S_ISREG(st.st_mode)) return error;  // macOS waits for the writer of a pipe.
    const Cf<CFURLRef> url(CFURLCreateFromFileSystemRepresentation(nullptr, reinterpret_cast<const UInt8 *>(path.data()), std::ssize(path), false));
    AudioReader        reader;
    if (!url) return error;
    if (ExtAudioFileOpenURL(url.get(), std::out_ptr(reader.file_))) {
        // If a program stopped before it wrote the size of its WAV file, macOS refuses the file.
        auto pcm = read_plain_wav(path);
        if (!pcm || pcm->empty()) return error;
        reader.size_ = pcm->size(), reader.rate_ = kSampleRate, reader.channels_ = 1;
        reader.rest_ = std::move(*pcm), reader.end_ = true;
        return reader;
    }

    AudioStreamBasicDescription format{};
    SInt64                      frames = 0;
    const auto                  get    = [&](ExtAudioFilePropertyID id, auto & value) {
        UInt32 size = sizeof value;
        return ExtAudioFileGetProperty(reader.file_.get(), id, &size, &value) == noErr;
    };
    if (!get(kExtAudioFileProperty_FileDataFormat, format)) return error;
    const double rate     = format.mSampleRate;
    const UInt32 channels = format.mChannelsPerFrame, bytes = channels * 4;
    if (!(rate >= 1 && rate <= 1e7) || channels == 0 || channels > 64) return error;
    if (get(kExtAudioFileProperty_FileLengthFrames, frames) && frames > 0) reader.size_ = static_cast<size_t>(std::min(static_cast<double>(frames) * kSampleRate / rate, 1e15));
    reader.rate_     = static_cast<int>(rate);
    reader.channels_ = static_cast<int>(channels);
    // The converter of macOS keeps only the first channel, but the voice can be on another one. So `fill` mixes them.
    format = { .mSampleRate = kSampleRate, .mFormatID = kAudioFormatLinearPCM, .mFormatFlags = kAudioFormatFlagsNativeFloatPacked, .mBytesPerPacket = bytes,
               .mFramesPerPacket = 1, .mBytesPerFrame = bytes, .mChannelsPerFrame = channels, .mBitsPerChannel = 32, .mReserved = 0 };
    if (ExtAudioFileSetProperty(reader.file_.get(), kExtAudioFileProperty_ClientDataFormat, sizeof format, &format)) return error;
    return reader;
}

// Reads until more than `samples` samples wait, or until the end.
Result<> AudioReader::fill(size_t samples) {
    constexpr UInt32   kStep    = 1 << 14;
    const auto         channels = static_cast<UInt32>(channels_);
    std::vector<float> frames(size_t{ kStep } * channels);
    while (!end_ && rest_.size() <= samples) {
        UInt32          n = kStep;
        AudioBufferList list{ 1, { { channels, kStep * channels * 4, frames.data() } } };
        if (const OSStatus s = ExtAudioFileRead(file_.get(), &n, &list)) return fail("could not decode the audio (status {})", s);
        end_ = n == 0;
        rest_.resize(rest_.size() + n);
        const std::span mix   = std::span(rest_).last(n);
        const auto      count = static_cast<float>(channels);
        for (UInt32 c = 0; c < channels; ++c) vDSP_vadd(mix.data(), 1, &frames[c], channels, mix.data(), 1, n);
        vDSP_vsdiv(mix.data(), 1, &count, mix.data(), 1, n);
        std::ranges::replace_if(mix, [](float v) { return !std::isfinite(v); }, 0.f);
    }
    return {};
}

std::vector<float> AudioReader::take(size_t samples) {
    auto piece = std::exchange(rest_, std::vector(rest_.begin() + static_cast<ptrdiff_t>(samples), rest_.end()));
    piece.resize(samples);
    return piece;
}

Result<std::vector<float>> AudioReader::read(size_t samples) {
    return fill(samples).transform([&] { return take(std::min(samples, rest_.size())); });
}
Result<std::vector<float>> AudioReader::next(size_t window) {
    return fill(2 * window).transform([&] {  // Near the end, the length of the rest decides about the cut.
        const auto parts = split_audio(rest_, window);
        return take(parts.empty() ? 0 : parts[0].size());
    });
}

Result<std::vector<float>> read_audio(const std::string & path) {
    if (auto pcm = read_plain_wav(path)) return std::move(*pcm);
    return AudioReader::open(path).and_then([](AudioReader reader) { return reader.read(SIZE_MAX); });
}

Result<WavWriter> WavWriter::create(const std::string & path, int rate) {
    Fd file(::open(path.c_str(), O_RDWR | O_CREAT | O_TRUNC | O_CLOEXEC | O_NOFOLLOW, 0600));
    if (!file) return os_error("write", path);
    WavWriter w(std::move(file), rate);
    if (auto ok = w.write_header(); !ok) return remove_file(path), std::unexpected(ok.error());
    return w;
}
Result<> WavWriter::write_header() {
    struct {
        char     riff[4] = { 'R', 'I', 'F', 'F' };
        uint32_t size;
        char     wave[8] = { 'W', 'A', 'V', 'E', 'f', 'm', 't', ' ' };
        uint32_t format_size = 16;
        uint16_t format = 1, channels = 1;
        uint32_t rate, bytes_per_second;
        uint16_t frame = 2, bits = 16;
        char     data[4] = { 'd', 'a', 't', 'a' };
        uint32_t data_size;
    } h;
    static_assert(sizeof h == 44);
    const auto size    = static_cast<uint32_t>(std::min<uint64_t>(bytes_, UINT32_MAX - 36));
    h.size             = size + 36;
    h.rate             = static_cast<uint32_t>(rate_);
    h.bytes_per_second = h.rate * h.frame;
    h.data_size        = size;
    return write_all(file_.fd, &h, sizeof h, 0);
}
Result<> WavWriter::add(std::span<const float> samples) {
    buffer_.resize(samples.size());
    std::ranges::transform(samples, buffer_.begin(), [](float v) { return static_cast<int16_t>(std::lrint(std::clamp(v, -1.f, 1.f) * 32767.f)); });
    const size_t n = buffer_.size() * 2;
    if (auto ok = write_all(file_.fd, buffer_.data(), n, static_cast<off_t>(44 + bytes_)); !ok) return ok;
    bytes_ += n;
    return write_header();
}
Result<> write_wav(const std::string & path, std::span<const float> samples) {
    auto w = WavWriter::create(path);
    return w ? w->add(samples) : std::unexpected(w.error());
}

}  // namespace cex
