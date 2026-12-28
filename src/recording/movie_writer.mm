#include "movie_writer.hpp"

#include "../base/apple.h"
#include "../base/files.hpp"
#include "../base/log.hpp"

#import <AVFoundation/AVFoundation.h>
#include <atomic>
#include <cmath>
#include <mutex>
#include <sys/stat.h>

namespace cex::rec {
namespace {

using namespace std::chrono_literals;

constexpr int32_t kNanos = 1'000'000'000;

CMTime cm_time(Nanos t) { return CMTimeMake(t.count(), kNanos); }
Nanos  nanos(CMTime t) { return Nanos(CMTimeConvertScale(t, kNanos, kCMTimeRoundingMethod_RoundHalfAwayFromZero).value); }

// The editor finds the tracks by these names.
NSArray * track_name(NSString * name) {
    AVMutableMetadataItem * const item = [AVMutableMetadataItem metadataItem];
    item.keySpace = AVMetadataKeySpaceQuickTimeUserData;
    item.key      = AVMetadataQuickTimeUserDataKeyTrackName;
    item.value    = name;
    return @[ item ];
}

const AudioStreamBasicDescription * sound_format(CMSampleBufferRef sample) {
    const auto format = CMSampleBufferGetFormatDescription(sample);
    const auto pcm    = format && CMFormatDescriptionGetMediaType(format) == kCMMediaType_Audio ? CMAudioFormatDescriptionGetStreamBasicDescription(format) : nullptr;
    return pcm && pcm->mFormatID == kAudioFormatLinearPCM && pcm->mSampleRate > 0 ? pcm : nullptr;
}
// The largest value of the samples, for float and 16-bit audio.
float peak(CMSampleBufferRef sample) {
    const auto * const     format = sound_format(sample);
    const CMBlockBufferRef data   = CMSampleBufferGetDataBuffer(sample);
    if (!format || !data) return 0;
    const bool is_float = format->mFormatFlags & kAudioFormatFlagIsFloat;
    float      out      = 0;
    for (size_t at = 0, n = 0; at < CMBlockBufferGetDataLength(data); at += n) {
        char * bytes = nullptr;
        if (CMBlockBufferGetDataPointer(data, at, &n, nullptr, &bytes) != noErr || n == 0) break;
        const auto loudest = [&]<class T>(const T * v, float scale) {
            for (const T x : std::span(v, n / sizeof(T))) out = std::max(out, std::abs(static_cast<float>(x)) * scale);
        };
        if (is_float && format->mBitsPerChannel == 32) loudest(reinterpret_cast<const float *>(bytes), 1);
        else if (format->mBitsPerChannel == 16) loudest(reinterpret_cast<const int16_t *>(bytes), 1.f / 32768);
    }
    return out;
}

using Sample = Cf<CMSampleBufferRef>;

Sample at_time(CMSampleBufferRef sample, Nanos at) {
    CMSampleTimingInfo timing{ kCMTimeInvalid, cm_time(at), kCMTimeInvalid };
    if (const auto * const sound = sound_format(sample)) timing.duration = CMTimeMake(1, static_cast<int32_t>(sound->mSampleRate));
    CMSampleBufferRef copy = nullptr;
    CMSampleBufferCreateCopyWithNewTiming(nullptr, sample, 1, &timing, &copy);
    return Sample(copy);
}
// Silence in the format of another sample.
Sample silence(CMSampleBufferRef like, Nanos at, Nanos length) {
    const auto &      format = *sound_format(like);
    const auto        frames = static_cast<CMItemCount>(std::llround(std::chrono::duration<double>(length).count() * format.mSampleRate));
    const size_t      bytes  = static_cast<size_t>(frames) * format.mBytesPerFrame * (format.mFormatFlags & kAudioFormatFlagIsNonInterleaved ? format.mChannelsPerFrame : 1);
    CMBlockBufferRef  data   = nullptr;
    CMSampleBufferRef out    = nullptr;
    if (CMBlockBufferCreateWithMemoryBlock(nullptr, nullptr, bytes, nullptr, nullptr, 0, bytes, kCMBlockBufferAssureMemoryNowFlag, &data) != noErr) return {};
    const Cf<CMBlockBufferRef> owner(data);
    CMBlockBufferFillDataBytes(0, data, 0, bytes);
    CMAudioSampleBufferCreateReadyWithPacketDescriptions(nullptr, data, CMSampleBufferGetFormatDescription(like), frames, cm_time(at), nullptr, &out);
    return Sample(out);
}

}  // namespace

NSDictionary * video_settings(const MovieWriter::Options & o) {
    const bool                  hevc        = o.codec == VideoCodec::hevc;
    NSMutableDictionary * const compression = [@{
        AVVideoAverageBitRateKey : @(bit_rate(o.size, o.frame_rate, o.codec, o.quality)),
        AVVideoExpectedSourceFrameRateKey : @(o.frame_rate),
        AVVideoMaxKeyFrameIntervalKey : @(o.frame_rate * 2),
        AVVideoAllowFrameReorderingKey : @NO,
    } mutableCopy];
    if (!hevc) compression[AVVideoProfileLevelKey] = AVVideoProfileLevelH264HighAutoLevel;
    return @{
        AVVideoCodecKey : hevc ? AVVideoCodecTypeHEVC : AVVideoCodecTypeH264,
        AVVideoWidthKey : @(o.size.w),
        AVVideoHeightKey : @(o.size.h),
        AVVideoColorPropertiesKey : @{
            AVVideoColorPrimariesKey : AVVideoColorPrimaries_ITU_R_709_2,
            AVVideoTransferFunctionKey : AVVideoTransferFunction_ITU_R_709_2,
            AVVideoYCbCrMatrixKey : AVVideoYCbCrMatrix_ITU_R_709_2,
        },
        AVVideoCompressionPropertiesKey : compression,
    };
}
NSDictionary * audio_settings() {
    const AudioChannelLayout stereo{ .mChannelLayoutTag = kAudioChannelLayoutTag_Stereo };
    return @{ AVFormatIDKey : @(kAudioFormatMPEG4AAC), AVSampleRateKey : @48000, AVNumberOfChannelsKey : @2, AVEncoderBitRateKey : @128000,
              AVChannelLayoutKey : [NSData dataWithBytes:&stereo length:sizeof stereo] };
}

Nanos host_now() { return nanos(CMClockGetTime(CMClockGetHostTimeClock())); }

struct MovieWriter::Impl {
    struct Input {
        AVAssetWriterInput * writer = nil;
        Nanos                next{};  // The next sample must not start before this time.
        std::atomic<float>   level = 0;
        std::atomic<bool>    muted = false;
    };
    std::string          path, folder;
    AVAssetWriter *      writer = nil;
    Nanos                frame_time;

    mutable std::mutex   mutex;  // For everything below.
    std::array<Input, 3> inputs;
    Pauses               pauses;
    std::optional<Nanos> first, start;  // The first frame: its time stamp, and its time without the pauses.
    std::optional<Nanos> microphone_shift;
    bool                 ended = false;

    ~Impl() {
        if (writer.status == AVAssetWriterStatusWriting) [writer cancelWriting];
        if (!folder.empty()) (void) remove_tree(folder);
    }
    Input & operator[](Track t) { return inputs[static_cast<size_t>(t)]; }
    Result<> move_into_place() {
        const std::string file = folder + "/recording.mp4";
        if (::chmod(file.c_str(), 0600) == 0 && ::renamex_np(file.c_str(), path.c_str(), RENAME_EXCL) == 0) return {};
        // Some file systems do not know this flag.
        if (errno == ENOTSUP && file_exists(path)) return fail("Destination file already exists");
        if (errno == ENOTSUP && ::rename(file.c_str(), path.c_str()) == 0) return {};
        return fail("Failed to save recording: {}", ::strerror(errno));
    }
};

MovieWriter::MovieWriter(std::unique_ptr<Impl> impl) : impl_(std::move(impl)) {}
MovieWriter::~MovieWriter() = default;

Result<std::unique_ptr<MovieWriter>> MovieWriter::create(const std::string & path, const Options & options) {
    if (const auto old = file_info(path); old && (old->folder || old->link)) return fail("Recording output path is a directory or symlink");
    const std::string parent = folder_of(path);
    if (const auto made = make_folders(parent); !made) return fail("Failed to create output directory: {}", made.error().message);
    auto m        = std::make_unique<Impl>();
    m->path       = path;
    m->frame_time = Nanos(1s) / options.frame_rate;
    m->folder     = parent + "/.cex-rec-XXXXXX";
    if (!::mkdtemp(m->folder.data())) return fail("Failed to create temporary directory: {}", ::strerror(errno));

    NSError * error = nil;
    m->writer       = [[AVAssetWriter alloc] initWithURL:ns_url(m->folder + "/recording.mp4") fileType:AVFileTypeMPEG4 error:&error];
    if (!m->writer) return fail("Failed to create asset writer: {}", str(error));
    m->writer.shouldOptimizeForNetworkUse = YES;
    NSDictionary * const video = video_settings(options);
    if (![m->writer canApplyOutputSettings:video forMediaType:AVMediaTypeVideo])
        return fail("Unsupported video output settings ({}x{} {})", options.size.w, options.size.h, options.codec == VideoCodec::hevc ? "HEVC" : "H.264");
    const auto add = [&](Track track, AVMediaType type, NSDictionary * settings, NSString * name) {
        AVAssetWriterInput * const input = [AVAssetWriterInput assetWriterInputWithMediaType:type outputSettings:settings];
        input.expectsMediaDataInRealTime = YES;
        if (name) input.metadata = track_name(name);
        [m->writer addInput:input];
        (*m)[track].writer = input;
    };
    add(Track::video, AVMediaTypeVideo, video, nil);
    if (options.system_audio) add(Track::system, AVMediaTypeAudio, audio_settings(), @"System audio");
    if (options.microphone) add(Track::microphone, AVMediaTypeAudio, audio_settings(), @"Microphone");
    if (![m->writer startWriting]) return fail("Failed to start asset writer: {}", str(m->writer.error));
    return std::unique_ptr<MovieWriter>(new MovieWriter(std::move(m)));
}

Result<bool> MovieWriter::add(Track track, CMSampleBufferRef sample) {
    constexpr Nanos kTolerance = 10ms;
    Impl &          m          = *impl_;
    Impl::Input &   input      = m[track];
    const CMTime    stamp      = CMSampleBufferGetPresentationTimeStamp(sample);
    const auto *    sound      = track == Track::video ? nullptr : sound_format(sample);
    if (!CMSampleBufferDataIsReady(sample) || CMSampleBufferGetNumSamples(sample) == 0 || !CMTIME_IS_NUMERIC(stamp) || (track != Track::video && !sound)) return false;
    const std::scoped_lock lock(m.mutex);
    if (!input.writer || m.ended || m.pauses.active()) return false;
    Nanos at = nanos(stamp);
    if (track == Track::microphone) {
        // Some microphones have a clock of their own.
        const Nanos ahead = at - host_now();
        if (!m.microphone_shift) m.microphone_shift = std::chrono::abs(ahead) > 500ms ? ahead : 0ns;
        at -= *m.microphone_shift;
    }
    if (sound) input.level = input.muted ? 0 : 0.55f * input.level + 0.45f * std::min(peak(sample) * 2.5f, 1.f);
    const Nanos time = m.pauses.movie_time(at);
    if (!m.start && !sound) {
        [m.writer startSessionAtSourceTime:cm_time(time)];
        m.first = at, m.start = time;
        for (Impl::Input & i : m.inputs) i.next = time;
    }
    if (!m.start || m.pauses.contains(at) || time + (sound ? kTolerance : 0ns) < input.next) return false;
    // The encoder ignores the time of a sound, so silence fills each gap.
    while (sound && time - input.next > kTolerance) {
        const Nanos part = std::min(time - input.next, Nanos(1s));
        if (!input.writer.readyForMoreMediaData || ![input.writer appendSampleBuffer:silence(sample, input.next, part).get()]) return false;
        input.next += part;
    }
    if (!input.writer.readyForMoreMediaData) return false;
    const Nanos  length = sound ? Nanos(std::llround(static_cast<double>(CMSampleBufferGetNumSamples(sample)) / sound->mSampleRate * 1e9)) : 1ns;
    const Sample ready  = input.muted ? silence(sample, time, length) : at_time(sample, time);
    if (ready && [input.writer appendSampleBuffer:ready.get()]) return input.next = time + length, true;
    if (!sound || m.writer.status == AVAssetWriterStatusFailed) return fail("Failed to append video frame: {}", str(m.writer.error));
    log("recording: the {} stops, the movie continues", track == Track::system ? "system audio" : "microphone");
    input.level  = 0;
    input.writer = nil;
    return false;
}

void MovieWriter::pause(Nanos at) {
    const std::scoped_lock lock(impl_->mutex);
    impl_->pauses.begin(at);
    for (auto & input : impl_->inputs) input.level = 0;
}
void MovieWriter::resume(Nanos at) {
    const std::scoped_lock lock(impl_->mutex);
    impl_->pauses.end(at);
}
void MovieWriter::mute(Track track, bool on) {
    (*impl_)[track].muted = on;
    if (on) (*impl_)[track].level = 0;
}
float                MovieWriter::level(Track track) const { return (*impl_)[track].level; }
std::optional<Nanos> MovieWriter::first_frame() const {
    const std::scoped_lock lock(impl_->mutex);
    return impl_->first;
}

Nanos MovieWriter::time(Nanos at) const {
    const std::scoped_lock lock(impl_->mutex);
    return impl_->start ? std::max(impl_->pauses.movie_time(at) - *impl_->start, Nanos{}) : Nanos{};
}

Result<> MovieWriter::finish(std::chrono::seconds limit) {
    Impl & m = *impl_;
    {
        const std::scoped_lock lock(m.mutex);
        m.ended = true;  // No other thread uses the writer from now on, so the slow part needs no lock.
        if (!m.start) return fail("No video frames were captured");
        for (auto & input : m.inputs) [input.writer markAsFinished];
        [m.writer endSessionAtSourceTime:cm_time(std::max(m.pauses.movie_time(host_now()), m[Track::video].next + m.frame_time))];
    }
    const dispatch_semaphore_t done = dispatch_semaphore_create(0);
    [m.writer finishWritingWithCompletionHandler:^{ dispatch_semaphore_signal(done); }];
    if (dispatch_semaphore_wait(done, dispatch_time(DISPATCH_TIME_NOW, Nanos(limit).count()))) return fail("Timed out finalizing recording");
    if (m.writer.status != AVAssetWriterStatusCompleted) return fail("Failed to finalize recording: {}", str(m.writer.error));
    return m.move_into_place();
}

}  // namespace cex::rec
