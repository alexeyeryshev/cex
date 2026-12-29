// A library for bench/idle.py. It tells an app that it has all permissions of macOS.
//
// Without the permissions, each version of Hex opens a window or waits for the user, so its memory is not the memory of an idle app.
// Nobody gets a permission here: the keyboard, the microphone, and the screen stay closed. If the app opens a window with a
// title, the library stops that and writes "granted: a window" to the standard error, and the measurement is not valid.
#import <AppKit/AppKit.h>
#import <AudioToolbox/AudioToolbox.h>
#import <CoreAudio/CoreAudio.h>
#import <IOKit/hid/IOHIDLib.h>
#import <IOKit/hidsystem/IOHIDLib.h>
#import <objc/runtime.h>

#include <dlfcn.h>
#include <string_view>

#define REPLACE(old, now) __attribute__((used)) static const struct { const void *now_, *old_; } replace_##old __attribute__((section("__DATA,__interpose"))) = { (const void *) (uintptr_t) &now, (const void *) (uintptr_t) &old }

static bool yes() { return true; }
static Boolean trusted() { return true; }
static Boolean trusted_with(CFDictionaryRef) { return true; }
REPLACE(AXIsProcessTrusted, trusted);
REPLACE(AXIsProcessTrustedWithOptions, trusted_with);
REPLACE(CGPreflightListenEventAccess, yes);
REPLACE(CGRequestListenEventAccess, yes);
REPLACE(CGPreflightPostEventAccess, yes);
REPLACE(CGRequestPostEventAccess, yes);
REPLACE(CGPreflightScreenCaptureAccess, yes);
REPLACE(CGRequestScreenCaptureAccess, yes);

// The keyboard is quiet.
static IOHIDAccessType granted(IOHIDRequestType) { return kIOHIDAccessTypeGranted; }
static bool request(IOHIDRequestType) { return true; }
static IOReturn open_nothing(IOHIDManagerRef, IOOptionBits) { return kIOReturnSuccess; }
static CFMachPortRef quiet_tap(CGEventTapLocation, CGEventTapPlacement, CGEventTapOptions, CGEventMask, CGEventTapCallBack, void *) { return CFMachPortCreate(nullptr, nullptr, nullptr, nullptr); }
static void enable_nothing(CFMachPortRef, bool) {}
static bool enabled(CFMachPortRef) { return true; }
REPLACE(IOHIDCheckAccess, granted);
REPLACE(IOHIDRequestAccess, request);
REPLACE(IOHIDManagerOpen, open_nothing);
REPLACE(CGEventTapCreate, quiet_tap);
REPLACE(CGEventTapEnable, enable_nothing);
REPLACE(CGEventTapIsEnabled, enabled);

// The microphone stays closed.
static OSStatus no_device(AudioObjectID, AudioDeviceIOProcID) { return kAudioHardwareNotRunningError; }
static OSStatus no_unit(AudioUnit) { return kAudioUnitErr_CannotDoInCurrentContext; }
REPLACE(AudioDeviceStart, no_device);
REPLACE(AudioOutputUnitStart, no_unit);

static int preflight(CFStringRef, CFDictionaryRef) { return 0; }
static void * find(void * handle, const char * name) {
    if (name && std::string_view(name) == "TCCAccessPreflight") return (void *) preflight;
    __attribute__((musttail)) return dlsym(handle, name);
}
REPLACE(dlsym, find);

static void watch_windows() {
    for (const SEL s : { @selector(orderFront:), @selector(makeKeyAndOrderFront:), @selector(orderFrontRegardless) }) {
        const Method m   = class_getInstanceMethod(NSWindow.class, s);
        const auto   old = (void (*)(id, SEL, void *)) method_getImplementation(m);
        method_setImplementation(m, imp_implementationWithBlock(^(NSWindow * w, void * sender) { w.styleMask & NSWindowStyleMaskTitled ? (void) fputs("granted: a window\n", stderr) : old(w, s, sender); }));
    }
}
__attribute__((constructor)) static void begin() {
    // The apps link AVFoundation, so the class exists here.
    if (const Class devices = objc_getClass("AVCaptureDevice"))
        class_replaceMethod(object_getClass(devices), @selector(authorizationStatusForMediaType:), imp_implementationWithBlock(^NSInteger(id, NSString *) { return 3; }), "q@:@");
    watch_windows();
}
