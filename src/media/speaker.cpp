#include "synth.hpp"

#include "../base/log.hpp"

#include <AudioToolbox/AudioToolbox.h>
#include <algorithm>
#include <atomic>

namespace cex {
namespace {

// The default output device. macOS moves the unit to another device when the user changes the default.
class SystemSpeaker final : public Speaker {
  public:
    ~SystemSpeaker() override { close(); }

    void open() override {
        if (unit_) return;
        const AudioComponentDescription what{ kAudioUnitType_Output, kAudioUnitSubType_DefaultOutput, kAudioUnitManufacturer_Apple, 0, 0 };
        const AudioComponent            component = AudioComponentFindNext(nullptr, &what);
        if (!component || AudioComponentInstanceNew(component, &unit_)) return;
        const AudioStreamBasicDescription format{ .mSampleRate = kClipRate, .mFormatID = kAudioFormatLinearPCM, .mFormatFlags = kAudioFormatFlagsNativeFloatPacked, .mBytesPerPacket = 4,
                                                  .mFramesPerPacket = 1, .mBytesPerFrame = 4, .mChannelsPerFrame = 1, .mBitsPerChannel = 32, .mReserved = 0 };
        const AURenderCallbackStruct      render{ on_audio, this };
        if (AudioUnitSetProperty(unit_, kAudioUnitProperty_StreamFormat, kAudioUnitScope_Input, 0, &format, sizeof format) ||
            AudioUnitSetProperty(unit_, kAudioUnitProperty_SetRenderCallback, kAudioUnitScope_Input, 0, &render, sizeof render) || AudioUnitInitialize(unit_) || AudioOutputUnitStart(unit_)) {
            log("no output device for the sounds");
            close();
        }
    }
    void play(std::shared_ptr<const Clip> clip, float volume) override {
        open();
        voices_.push_back(std::make_unique<Voice>(std::move(clip), volume));
        next_.store(voices_.back().get(), std::memory_order_release);
    }
    void close() override {
        if (unit_) AudioOutputUnitStop(unit_), AudioComponentInstanceDispose(unit_);
        unit_ = nullptr;
        next_ = now_ = nullptr;
        voices_.clear();
    }

  private:
    struct Voice {
        std::shared_ptr<const Clip> clip;
        float                       volume;
        size_t                      at = 0;
    };
    static OSStatus on_audio(void * self, AudioUnitRenderActionFlags *, const AudioTimeStamp *, UInt32, UInt32 frames, AudioBufferList * list) {
        auto & s = *static_cast<SystemSpeaker *>(self);
        if (Voice * v = s.next_.exchange(nullptr, std::memory_order_acquire)) s.now_ = v;
        float *      out = static_cast<float *>(list->mBuffers[0].mData);
        const size_t n   = s.now_ ? std::min<size_t>(frames, s.now_->clip->size() - s.now_->at) : 0;
        for (size_t i = 0; i < n; ++i) out[i] = (*s.now_->clip)[s.now_->at++] * s.now_->volume;
        std::fill(out + n, out + frames, 0.f);
        return noErr;
    }

    AudioUnit                           unit_ = nullptr;
    std::vector<std::unique_ptr<Voice>> voices_;  // They live until the device stops, because its thread can still read them.
    std::atomic<Voice *>                next_ = nullptr;
    Voice *                             now_  = nullptr;  // For the audio thread.
};

}  // namespace

std::unique_ptr<Speaker> system_speaker() { return std::make_unique<SystemSpeaker>(); }

}  // namespace cex
