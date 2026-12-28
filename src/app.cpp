// The menu-bar app: hold Left Option, speak, release, and the text goes into the focused app.
#include "engine_loader.hpp"
#include "history.hpp"
#include "objc.hpp"
#include "paths.hpp"

#include <ApplicationServices/ApplicationServices.h>
#include <AudioToolbox/AudioToolbox.h>
#include <Carbon/Carbon.h>
#include <dispatch/dispatch.h>
#include <unistd.h>

#include <atomic>
#include <chrono>
#include <cstdio>
#include <mutex>

namespace cex {
namespace {

constexpr double  kRate            = 16000;
constexpr int64_t kMinHoldMs       = 250;   // A shorter press is a normal Option key press.
constexpr int64_t kModelIdleSec    = 300;   // Then the app releases the model memory.
constexpr int64_t kPasteRestoreMs  = 300;
constexpr int64_t kActivationPolicyAccessory = 1;
constexpr uint64_t kLeftOptionBit  = 0x20;  // NX_DEVICELALTKEYMASK

int64_t now_ms() {
    return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch()).count();
}

template <class F> void on(dispatch_queue_t q, F && f) {
    auto * job = new std::decay_t<F>(std::forward<F>(f));
    dispatch_async_f(q, job, [](void * p) {
        const std::unique_ptr<std::decay_t<F>> j(static_cast<std::decay_t<F> *>(p));
        const Pool pool;
        (*j)();
    });
}
template <class F> void after(int64_t ms, dispatch_queue_t q, F && f) {
    auto * job = new std::decay_t<F>(std::forward<F>(f));
    dispatch_after_f(dispatch_time(DISPATCH_TIME_NOW, ms * NSEC_PER_MSEC), q, job, [](void * p) {
        const std::unique_ptr<std::decay_t<F>> j(static_cast<std::decay_t<F> *>(p));
        const Pool pool;
        (*j)();
    });
}

// Records 16 kHz mono float audio. The queue exists only while the key is down, so the microphone is off at rest.
class Recorder {
  public:
    bool start() {
        AudioStreamBasicDescription f{ .mSampleRate = kRate, .mFormatID = kAudioFormatLinearPCM,
            .mFormatFlags = kAudioFormatFlagsNativeFloatPacked, .mBytesPerPacket = 4, .mFramesPerPacket = 1,
            .mBytesPerFrame = 4, .mChannelsPerFrame = 1, .mBitsPerChannel = 32, .mReserved = 0 };
        {
            const std::scoped_lock lock(mutex_);
            pcm_.clear();
        }
        if (AudioQueueNewInput(&f, on_buffer, this, nullptr, nullptr, 0, &queue_)) return queue_ = nullptr, false;
        for (int i = 0; i < 4; ++i) {
            AudioQueueBufferRef b = nullptr;
            if (AudioQueueAllocateBuffer(queue_, static_cast<UInt32>(kRate * 0.02) * 4, &b) || AudioQueueEnqueueBuffer(queue_, b, 0, nullptr)) return stop(), false;
        }
        return AudioQueueStart(queue_, nullptr) == 0 || (stop(), false);
    }
    std::vector<float> stop() {
        if (AudioQueueRef q = std::exchange(queue_, nullptr)) {
            AudioQueueStop(q, true);
            AudioQueueDispose(q, true);
        }
        const std::scoped_lock lock(mutex_);
        return std::move(pcm_);
    }

  private:
    static void on_buffer(void * self, AudioQueueRef q, AudioQueueBufferRef b, const AudioTimeStamp *, UInt32, const AudioStreamPacketDescription *) {
        auto & r = *static_cast<Recorder *>(self);
        {
            const std::scoped_lock lock(r.mutex_);
            const auto *           p = static_cast<const float *>(b->mAudioData);
            r.pcm_.insert(r.pcm_.end(), p, p + b->mAudioDataByteSize / 4);
        }
        AudioQueueEnqueueBuffer(q, b, 0, nullptr);
    }
    AudioQueueRef      queue_ = nullptr;
    std::mutex         mutex_;
    std::vector<float> pcm_;
};

class App {
  public:
    int run(bool hotkey) {
        const Pool pool;
        app_ = send("NSApplication", "sharedApplication");
        if (!app_) return std::fputs("cex-app: AppKit is not available\n", stderr), 1;
        send<void>(app_, "setActivationPolicy:", kActivationPolicyAccessory);
        build_menu();
        if (hotkey && !install_tap()) set_status("Allow Input Monitoring and Accessibility, then open Cex again");
        send<void>(app_, "run");
        return 0;
    }

  private:
    void build_menu() {
        const Class cls = objc_allocateClassPair(objc_getClass("NSObject"), "CexMenuTarget", 0);
        class_addMethod(cls, sel_registerName("pasteLast:"), reinterpret_cast<IMP>(+[](id, SEL, id) { shared().paste(shared().last_text()); }), "v@:@");
        class_addMethod(cls, sel_registerName("copyLast:"), reinterpret_cast<IMP>(+[](id, SEL, id) { shared().set_clipboard(shared().last_text()); }), "v@:@");
        class_addMethod(cls, sel_registerName("applicationWillTerminate:"), reinterpret_cast<IMP>(+[](id, SEL, id) { shared().quit(); }), "v@:@");
        objc_registerClassPair(cls);
        const id target = send(send(reinterpret_cast<id>(cls), "alloc"), "init");
        send<void>(app_, "setDelegate:", target);

        item_ = send(send(send("NSStatusBar", "systemStatusBar"), "statusItemWithLength:", -1.0), "retain");
        set_title("⬡");
        const id menu = send(send("NSMenu", "alloc"), "init");
        const auto add = [&](const char * title, const char * action, const char * key, id to) {
            const id i = send(menu, "addItemWithTitle:action:keyEquivalent:", ns(title), action ? sel_registerName(action) : nullptr, ns(key));
            if (to) send<void>(i, "setTarget:", to);
            return i;
        };
        status_ = add("Hold Left Option to dictate", nullptr, "", nullptr);
        add("Paste last dictation", "pasteLast:", "", target);
        add("Copy last dictation", "copyLast:", "", target);
        send<void>(menu, "addItem:", send("NSMenuItem", "separatorItem"));
        add("Quit Cex", "terminate:", "q", app_);
        send<void>(item_, "setMenu:", menu);
    }
    // Waits for the current dictation, and then skips the destructors. The engine aborts at a normal exit
    // while a model is loaded.
    [[noreturn]] void quit() {
        dispatch_sync_f(worker_, nullptr, [](void *) {});
        ::_exit(0);
    }
    void set_title(const char * s) { send<void>(send(item_, "button"), "setTitle:", ns(s)); }
    void set_status(const std::string & s) { send<void>(status_, "setTitle:", ns(s.c_str())); }

    bool install_tap() {
        const CGEventMask mask = CGEventMaskBit(kCGEventFlagsChanged) | CGEventMaskBit(kCGEventKeyDown);
        tap_ = CGEventTapCreate(kCGSessionEventTap, kCGHeadInsertEventTap, kCGEventTapOptionListenOnly, mask,
            [](CGEventTapProxy, CGEventType type, CGEventRef e, void * self) {
                static_cast<App *>(self)->on_event(type, e);
                return e;
            }, this);
        if (!tap_) return false;
        const CFRunLoopSourceRef source = CFMachPortCreateRunLoopSource(nullptr, tap_, 0);
        CFRunLoopAddSource(CFRunLoopGetMain(), source, kCFRunLoopCommonModes);
        CFRelease(source);
        return true;
    }

    void on_event(CGEventType type, CGEventRef e) {
        if (type == kCGEventTapDisabledByTimeout || type == kCGEventTapDisabledByUserInput) return CGEventTapEnable(tap_, true);
        if (type == kCGEventKeyDown) {
            if (recording_) finish(false);  // Option plus a letter types a symbol; it is not a dictation.
            return;
        }
        const uint64_t flags = CGEventGetFlags(e);
        const uint64_t other = kCGEventFlagMaskCommand | kCGEventFlagMaskControl | kCGEventFlagMaskShift;
        const bool     down  = (flags & kLeftOptionBit) != 0 && (flags & other) == 0;
        if (down && !recording_) begin();
        else if (!down && recording_) finish((flags & other) == 0);
    }

    void begin() {
        if (!recorder_.start()) return set_status("Cex cannot open the microphone");
        recording_ = true;
        pressed_   = now_ms();
        set_title("⬢");
        on(worker_, [this] { load_engine(); });  // The model loads while you speak.
    }

    void finish(bool keep) {
        recording_ = false;
        auto pcm   = recorder_.stop();
        set_title("⬡");
        if (!keep || now_ms() - pressed_ < kMinHoldMs || pcm.empty()) return;
        std::string  app;
        if (const id front = send(send("NSWorkspace", "sharedWorkspace"), "frontmostApplication"))
            if (const id name = send(front, "localizedName")) app = send<const char *>(name, "UTF8String");
        on(worker_, [this, pcm = std::move(pcm), app = std::move(app)] { transcribe(pcm, app); });
    }

    // Worker queue only.
    bool load_engine() {
        used_ = now_ms();
        if (engine_) return true;
        std::string error;
        api_ = EngineApi::load(error);
        char message[512] = "";
        if (api_) engine_ = api_->open(model_path().c_str(), message, sizeof message);
        if (!engine_) report(api_ ? message : error);
        return engine_ != nullptr;
    }

    void transcribe(const std::vector<float> & pcm, const std::string & app) {
        if (!load_engine()) return;
        const char * text = nullptr;
        CexTimings   t{};
        char         message[512] = "";
        if (api_->run(engine_, pcm.data(), pcm.size(), &text, &t, message, sizeof message)) return report(message);
        used_ = now_ms();
        after(kModelIdleSec * 1000 + 1000, worker_, [this] {
            if (engine_ && now_ms() - used_ >= kModelIdleSec * 1000) api_->close(std::exchange(engine_, nullptr));
        });
        if (!*text) return;
        const std::string result = text;
        on(dispatch_get_main_queue(), [this, result] { paste(result); });
        const auto saved = History::append(history_path(), { Entry{ .created_ms = now_ms(), .audio_ms = static_cast<uint32_t>(t.audio_ms),
            .asr_ms = static_cast<uint32_t>(t.run_ms), .words = count_words(result), .raw = result, .text = result, .app = app, .model = "Parakeet" } });
        if (!saved) report(saved.error());
    }
    void report(const std::string & s) {
        std::fprintf(stderr, "cex: %s\n", s.c_str());
        on(dispatch_get_main_queue(), [this, s] { set_status(s); });
    }

    static std::string last_text() {
        std::string s;
        if (const auto h = History::open(history_path())) h->search("", 1, [&](const EntryView & e) { s = e.text; });
        return s;
    }
    int64_t set_clipboard(const std::string & s) {
        const id board = send("NSPasteboard", "generalPasteboard");
        send<int64_t>(board, "clearContents");
        send<bool>(board, "setString:forType:", ns(s.c_str()), ns("public.utf8-plain-text"));
        return send<int64_t>(board, "changeCount");
    }
    // Puts the text on the clipboard, sends Command-V, and then restores the previous clipboard text.
    void paste(const std::string & s) {
        if (s.empty()) return;
        const id    old_id = send(send("NSPasteboard", "generalPasteboard"), "stringForType:", ns("public.utf8-plain-text"));
        std::string old    = old_id ? send<const char *>(old_id, "UTF8String") : "";
        const int64_t mine = set_clipboard(s);
        if (!AXIsProcessTrusted()) return set_status("Copied. Allow Accessibility so that Cex can paste");
        for (const bool down : { true, false }) {
            const CGEventRef e = CGEventCreateKeyboardEvent(nullptr, kVK_ANSI_V, down);
            CGEventSetFlags(e, kCGEventFlagMaskCommand);
            CGEventPost(kCGHIDEventTap, e);
            CFRelease(e);
        }
        if (old.empty()) return;
        after(kPasteRestoreMs, dispatch_get_main_queue(), [this, old, mine] {
            if (send<int64_t>(send("NSPasteboard", "generalPasteboard"), "changeCount") == mine) set_clipboard(old);
        });
    }

  public:
    static App & shared() {
        static App app;
        return app;
    }

  private:
    id                app_ = nullptr, item_ = nullptr, status_ = nullptr;
    CFMachPortRef     tap_ = nullptr;
    Recorder          recorder_;
    bool              recording_ = false;
    int64_t           pressed_   = 0;
    dispatch_queue_t  worker_    = dispatch_queue_create_with_target("cex.worker", nullptr, dispatch_get_global_queue(QOS_CLASS_USER_INTERACTIVE, 0));
    const EngineApi * api_       = nullptr;  // Worker queue only, as is all that follows.
    CexEngine *       engine_    = nullptr;
    int64_t           used_      = 0;
};

}  // namespace
}  // namespace cex

int main(int argc, char ** argv) {
    bool hotkey = true;
    for (int i = 1; i < argc; ++i) {
        if (std::string_view(argv[i]) == "--no-hotkey") hotkey = false;
        else return std::fprintf(stderr, "cex-app: unexpected argument %s\n", argv[i]), 2;
    }
    return cex::App::shared().run(hotkey);
}
