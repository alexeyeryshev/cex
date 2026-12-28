#include "audio_file.hpp"

#include <AudioToolbox/AudioToolbox.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#include <cstring>
#include <memory>
#include <optional>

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

std::expected<std::vector<float>, std::string> read_with_audiotoolbox(const char * path) {
    const auto fail = [&](OSStatus s) { return std::unexpected("cannot decode " + std::string(path) + " (status " + std::to_string(s) + ")"); };
    CFURLRef   url  = CFURLCreateFromFileSystemRepresentation(nullptr, reinterpret_cast<const UInt8 *>(path), static_cast<CFIndex>(std::strlen(path)), false);
    if (!url) return fail(-1);
    ExtAudioFileRef file = nullptr;
    OSStatus        s    = ExtAudioFileOpenURL(url, &file);
    CFRelease(url);
    if (s) return fail(s);
    const std::unique_ptr<OpaqueExtAudioFile, decltype(&ExtAudioFileDispose)> guard(file, ExtAudioFileDispose);
    AudioStreamBasicDescription f{ .mSampleRate = 16000, .mFormatID = kAudioFormatLinearPCM,
        .mFormatFlags = kAudioFormatFlagsNativeFloatPacked, .mBytesPerPacket = 4, .mFramesPerPacket = 1,
        .mBytesPerFrame = 4, .mChannelsPerFrame = 1, .mBitsPerChannel = 32, .mReserved = 0 };
    if ((s = ExtAudioFileSetProperty(file, kExtAudioFileProperty_ClientDataFormat, sizeof f, &f))) return fail(s);
    std::vector<float> out;
    for (constexpr UInt32 kStep = 1 << 16;;) {
        const size_t at = out.size();
        out.resize(at + kStep);
        UInt32          n = kStep;
        AudioBufferList list{ 1, { { 1, kStep * 4, out.data() + at } } };
        if ((s = ExtAudioFileRead(file, &n, &list))) return fail(s);
        out.resize(at + n);
        if (n == 0) return out;
    }
}

}  // namespace

std::expected<std::vector<float>, std::string> read_audio(const char * path) {
    const int fd = ::open(path, O_RDONLY | O_CLOEXEC);
    struct stat st{};
    if (fd < 0 || ::fstat(fd, &st) != 0 || !S_ISREG(st.st_mode)) {
        if (fd >= 0) ::close(fd);
        return std::unexpected("cannot read " + std::string(path));
    }
    uint8_t    head[12] = {};
    const bool riff     = ::pread(fd, head, 12, 0) == 12 && !std::memcmp(head, "RIFF", 4);
    std::optional<std::vector<float>> pcm;
    if (riff) {
        const auto size  = static_cast<size_t>(st.st_size);
        const auto bytes = std::make_unique_for_overwrite<uint8_t[]>(size);
        size_t     got   = 0;
        for (ssize_t n; got < size && (n = ::pread(fd, bytes.get() + got, size - got, static_cast<off_t>(got))) > 0;) got += static_cast<size_t>(n);
        pcm = read_plain_wav(bytes.get(), got);
    }
    ::close(fd);
    if (pcm) return std::move(*pcm);
    return read_with_audiotoolbox(path);
}

}  // namespace cex
